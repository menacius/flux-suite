#include "title-frame-renderer.h"

#include "title-render-session.h"
#include "title-snapshot.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <set>

namespace fxm::frame_export {
namespace {

/* Revisions outside the range the shared readback sessions count through, so
 * a session can never mistake an export model for an earlier one. */
std::uint64_t next_export_revision()
{
    static std::atomic<std::uint64_t> counter{(std::uint64_t(1) << 62)};
    return ++counter;
}

int clamped_dimension(int value)
{
    return std::clamp(value, 1, 16384);
}

/* Non-raster rows: they never contribute pixels of their own. Lights still
 * shade 3D layers, so isolated variants keep them enabled. */
bool layer_is_non_raster(LayerType type)
{
    return type == LayerType::Audio || type == LayerType::Light ||
           type == LayerType::Empty || type == LayerType::Adjustment;
}

} // namespace

TitleFrameRenderer::TitleFrameRenderer(const Title &title)
    : title_(std::make_shared<Title>(clone_title_snapshot(title)))
{
    std::set<std::string> ids;
    for (const auto &layer : title_->layers)
        if (layer)
            ids.insert(layer->id);
    for (const auto &layer : title_->layers) {
        /* Transition inputs are editor placeholders for the OBS scenes and
         * scene masks only shape the transition: neither is in the graphic. */
        if (!layer || !layer->visible || layer_is_non_raster(layer->type) ||
            layer->type == LayerType::TransitionInput || layer->use_as_scene_mask)
            continue;
        const bool top_level = layer->parent_id.empty() || !ids.count(layer->parent_id);
        if (!top_level)
            continue;
        StackLayer entry;
        entry.id = layer->id;
        entry.name = QString::fromStdString(layer->name).trimmed();
        if (entry.name.isEmpty())
            entry.name = QStringLiteral("Layer %1").arg(stack_.size() + 1);
        entry.type = layer->type;
        stack_.push_back(std::move(entry));
    }
}

TitleFrameRenderer::~TitleFrameRenderer()
{
    release(full_);
    for (Slot &slot : layer_slots_)
        release(slot);
}

int TitleFrameRenderer::width() const { return clamped_dimension(title_->width); }
int TitleFrameRenderer::height() const { return clamped_dimension(title_->height); }

double TitleFrameRenderer::frame_rate() const
{
    return title_->frame_rate > 0.0 ? title_->frame_rate : 30.0;
}

void TitleFrameRenderer::release(Slot &slot)
{
    if (slot.session)
        title_gpu_render_session_destroy(slot.session);
    slot.session = nullptr;
}

TitleFrameRenderer::Slot TitleFrameRenderer::make_slot(std::shared_ptr<Title> title) const
{
    Slot slot;
    slot.title = std::move(title);
    slot.session = title_gpu_render_session_create();
    slot.revision = next_export_revision();
    if (slot.session) {
        title_gpu_render_session_set_render_request(
            slot.session, TitleGpuRenderRequest{
                static_cast<std::uint32_t>(clamped_dimension(slot.title->width)),
                static_cast<std::uint32_t>(clamped_dimension(slot.title->height)),
                1.0 / std::max(1.0, frame_rate())});
        title_gpu_render_session_set_preview_quality(slot.session, 1.0, false);
        title_gpu_render_session_set_editor_video_decode_client(slot.session, true);
    }
    return slot;
}

std::shared_ptr<Title> TitleFrameRenderer::isolated_layer_title(const std::string &layer_id) const
{
    auto isolated = std::make_shared<Title>(clone_title_snapshot(*title_));
    std::map<std::string, Layer *> by_id;
    std::multimap<std::string, Layer *> children;
    for (const auto &layer : isolated->layers) {
        if (!layer)
            continue;
        by_id[layer->id] = layer.get();
        if (!layer->parent_id.empty())
            children.emplace(layer->parent_id, layer.get());
    }

    /* The layer, its members, the mattes they reference (with their own
     * members) and the non-drawing transform parents they follow. */
    std::set<std::string> keep;
    std::vector<std::string> pending{layer_id};
    while (!pending.empty()) {
        const std::string id = pending.back();
        pending.pop_back();
        if (!keep.insert(id).second)
            continue;
        const auto found = by_id.find(id);
        if (found == by_id.end())
            continue;
        const Layer &layer = *found->second;
        const auto range = children.equal_range(id);
        for (auto it = range.first; it != range.second; ++it)
            pending.push_back(it->second->id);
        if (!layer.mask_source_id.empty() && layer.mask_mode != MaskMode::None)
            pending.push_back(layer.mask_source_id);
        std::string parent = layer.transform_parent_id;
        while (!parent.empty()) {
            const auto parent_layer = by_id.find(parent);
            if (parent_layer == by_id.end() || keep.count(parent))
                break;
            if (parent_layer->second->type == LayerType::Empty)
                keep.insert(parent);
            parent = parent_layer->second->transform_parent_id;
        }
    }
    for (const auto &layer : isolated->layers) {
        if (!layer || keep.count(layer->id) || layer->type == LayerType::Light || layer->use_as_scene_mask)
            continue;
        layer->visible = false;
    }
    return isolated;
}

QImage TitleFrameRenderer::render_slot(Slot &slot, double time, const KeepGoing &keep_going)
{
    last_error_.clear();
    if (!slot.session) {
        last_error_ = QStringLiteral("The GPU renderer is not available.");
        return QImage();
    }
    time = std::clamp(time, 0.0, std::max(0.0, slot.title->duration));

    /* A frame is published only after every layer raster of the model has been
     * prepared, which can take several passes (text atlases, decoded media,
     * first-use shaders). Keep advancing the same session until it is complete;
     * shader compilation may legitimately take much longer than the rest. */
    /* The readback target exists before its first complete draw, and while a
     * first-use shader compiles it can still hold the cleared surface. Accept
     * an image only when the session reports that exactly this revision and
     * time were published with nothing deferred, as the offline renderer does. */
    const double tolerance = std::max(1.0e-6, 0.5 / std::max(1.0, frame_rate()));
    auto compiling = [&slot]() {
        TitleGpuShaderCompileStatus compile;
        return title_gpu_render_session_shader_compile_status(slot.session, compile) &&
               (compile.active || compile.queued);
    };
    QElapsedTimer idle;
    idle.start();
    int attempt = 0;
    for (;;) {
        if (!compiling()) {
            title_gpu_render_session_update(slot.session, *slot.title, time, slot.revision);
            QImage image = title_gpu_render_session_readback(slot.session);
            TitleGpuRenderDiagnostics diagnostics;
            const bool published =
                title_gpu_render_session_get_diagnostics(slot.session, diagnostics) &&
                diagnostics.valid && diagnostics.has_published_frame &&
                !diagnostics.last_draw_deferred && !diagnostics.frame_dirty &&
                !diagnostics.state_transaction_pending && !compiling() &&
                diagnostics.published_model_revision == slot.revision &&
                std::abs(diagnostics.last_published_time - time) <= tolerance;
            if (!image.isNull() && published) {
                if (image.size() != QSize(width(), height()))
                    image = image.scaled(width(), height(), Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
                return image.format() == QImage::Format_ARGB32_Premultiplied
                    ? image : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            }
        }
        if (keep_going && !keep_going()) {
            last_error_ = QStringLiteral("Cancelled.");
            return QImage();
        }
        if (compiling())
            idle.restart();
        if (idle.elapsed() > 30000) {
            const std::string error = title_gpu_render_session_last_error(slot.session);
            last_error_ = error.empty()
                ? QStringLiteral("The frame at %1 s did not finish rendering.").arg(time, 0, 'f', 3)
                : QString::fromStdString(error);
            return QImage();
        }
        QThread::msleep(++attempt < 8 ? 1 : 8);
    }
}

QImage TitleFrameRenderer::render(double time, const KeepGoing &keep_going)
{
    if (!full_.title)
        full_ = make_slot(title_);
    return render_slot(full_, time, keep_going);
}

QImage TitleFrameRenderer::render_layer(std::size_t stack_index, double time,
                                        const KeepGoing &keep_going)
{
    if (stack_index >= stack_.size())
        return QImage();
    if (layer_slots_.size() < stack_.size())
        layer_slots_.resize(stack_.size());
    Slot &slot = layer_slots_[stack_index];
    if (!slot.title)
        slot = make_slot(isolated_layer_title(stack_[stack_index].id));
    return render_slot(slot, time, keep_going);
}

QImage to_straight_alpha(const QImage &image)
{
    if (image.isNull())
        return image;
    return image.format() == QImage::Format_ARGB32
        ? image : image.convertToFormat(QImage::Format_ARGB32);
}

QImage flatten_over(const QImage &image, const QColor &background)
{
    if (image.isNull())
        return image;
    QImage flat(image.size(), QImage::Format_RGB32);
    QColor opaque = background;
    opaque.setAlpha(255);
    flat.fill(opaque);
    QPainter painter(&flat);
    painter.drawImage(0, 0, image);
    painter.end();
    return flat;
}

QRect opaque_bounds(const QImage &source)
{
    if (source.isNull())
        return QRect();
    const QImage image = source.format() == QImage::Format_ARGB32 ||
            source.format() == QImage::Format_ARGB32_Premultiplied
        ? source : source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int left = image.width(), right = -1, top = image.height(), bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        int first = -1;
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(row[x]) != 0) {
                first = x;
                break;
            }
        }
        if (first < 0)
            continue;
        int last = first;
        for (int x = image.width() - 1; x > first; --x) {
            if (qAlpha(row[x]) != 0) {
                last = x;
                break;
            }
        }
        left = std::min(left, first);
        right = std::max(right, last);
        top = std::min(top, y);
        bottom = y;
    }
    if (right < left || bottom < top)
        return QRect();
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

std::vector<double> sample_times(double start, double end, double fps)
{
    std::vector<double> times;
    fps = fps > 0.0 ? fps : 30.0;
    if (end < start)
        std::swap(start, end);
    /* Frames are sampled at their start; the end time itself belongs to the
     * next frame, exactly as the timeline counts duration. */
    const long long count = std::max<long long>(
        1, static_cast<long long>(std::floor((end - start) * fps + 1e-6)));
    times.reserve(static_cast<std::size_t>(count));
    for (long long i = 0; i < count; ++i)
        times.push_back(start + static_cast<double>(i) / fps);
    return times;
}

} // namespace fxm::frame_export
