#include "renderer.h"

#include "../model/multicam.h"
#include "frame-source.h"
#include "text-picture.h"

#include "engine/nvidia-vfx.h"
#include "engine/plugins/video-filters.h"
#include "engine/sources/camera-play.h"
#include "engine/sources/generator-sources.h"
#include "engine/sources/scene-source.h"
#include "engine/sources/virtual-set-source.h"

#include <QFileInfo>
#include <QImageReader>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using namespace flux::broadcaster::engine;

namespace flux::vision {

namespace {

constexpr int kMaxDepth = 8;           /* sequences in sequences */
constexpr std::size_t kMaxReaders = 14;
constexpr int kSetWarmDraws = 24;      /* until a set's picture is clean after a jump */
constexpr double kAheadSeconds = 1.2;
/* A setting dragged along makes textures of another size for every value. */
constexpr std::uint64_t kPoolKeep = 24;

DrawConstants whole_target()
{
    DrawConstants k{};
    k.row0[0] = 2.0f;
    k.row0[2] = -1.0f;
    k.row1[1] = -2.0f;
    k.row1[2] = 1.0f;
    k.uvRect[2] = k.uvRect[3] = 1.0f;
    k.params[0] = 1.0f;
    return k;
}

QString track_of(const QString &setting)
{
    return setting.startsWith(QLatin1String("track:")) ? setting.mid(6) : QString();
}

FramePtr frame_of(QImage image)
{
    if (image.isNull())
        return nullptr;
    const auto frame = std::make_shared<VideoFrame>();
    frame->opaque = !image.hasAlphaChannel();
    const bool deep = image.depth() > 32;
    image = image.convertToFormat(deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    frame->width = std::uint32_t(image.width());
    frame->height = std::uint32_t(image.height());
    frame->format = deep ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    frame->serial = next_frame_serial();
    const std::size_t row = std::size_t(image.width()) * (deep ? 8 : 4);
    frame->data.resize(row * std::size_t(image.height()));
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(frame->data.data() + std::size_t(y) * row, image.constScanLine(y), row);
    return frame;
}

} // namespace

/* One picture being put together. */
struct Renderer::Build {
    const Shot &shot;
    RenderState state;
    SceneId scene = 0;
    QStringList problems;
    std::vector<QString> sets; /* their keys: to be waited for when exact */
    bool late = false;         /* effects that answer some frames later */
    qint64 frame = 0;
    std::set<std::pair<QString, qint64>> inside; /* tracks being drawn as a mask or a place: no loops */
};

Renderer::Renderer(std::shared_ptr<D3D12Context> context)
    : m_context(std::move(context)), m_pool(std::make_unique<TexturePool>(*m_context)),
      m_pipelines(std::make_unique<CompositorPipelines>(m_context->device())),
      m_compositor(std::make_unique<Compositor>()),
      m_transitions(std::make_shared<TransitionPipelines>(m_context->device()))
{
}

Renderer::~Renderer()
{
    m_context->waitForGpu();
    PluginVideoFilters::instance().clear();
    NvidiaVideoEffects::instance().clear();
    m_compositor.reset();
    m_sources.clear();
    m_graveyard.clear();
}

std::uint32_t Renderer::idOf(const QString &key)
{
    const auto [at, fresh] = m_ids.try_emplace(key, m_nextId);
    if (fresh)
        ++m_nextId;
    return at->second;
}

template <class T, class Make>
std::pair<SourceId, T *> Renderer::source(const QString &key, const Make &make)
{
    Entry &entry = m_sources[key];
    if (!entry.source) {
        entry.id = SourceId(idOf(QStringLiteral("source ") + key));
        entry.source = make();
        m_byId[entry.id] = entry.source.get();
    }
    entry.used = m_draw;
    return {entry.id, static_cast<T *>(entry.source.get())};
}

/* A reader that is near that time already, or one nobody needs, or a new one:
 * two clips of the same file, before and after a cut, read at two places. */
FrameReader *Renderer::reader(const QString &path, double time, bool playing)
{
    Reader *best = nullptr;
    int of = 0;
    for (Reader &r : m_readers) {
        if (r.path != path)
            continue;
        ++of;
        const double away = std::abs(r.time - time);
        if (r.used == m_draw && away > 1e-6)
            continue;
        const bool near_ = away < 1.5, idle = r.used + 20 < m_draw;
        if (playing && !near_ && !idle && of < 4)
            continue;
        if (!best || away < std::abs(best->time - time))
            best = &r;
    }
    if (!best) {
        if (m_readers.size() >= kMaxReaders) {
            const auto oldest = std::min_element(m_readers.begin(), m_readers.end(),
                                                 [](const Reader &a, const Reader &b) { return a.used < b.used; });
            if (oldest->used + 2 < m_draw)
                m_readers.erase(oldest);
        }
        m_readers.push_back({path, std::make_unique<FrameReader>(path), time, m_draw});
        best = &m_readers.back();
    }
    best->time = time;
    best->used = m_draw;
    return best->reader.get();
}

void Renderer::retire()
{
    const std::uint64_t done = m_context->completedFrameValue();
    std::erase_if(m_graveyard, [&](const auto &old) { return old.first <= done; });
    for (auto it = m_sources.begin(); it != m_sources.end();) {
        /* Sets take long to open again, and a scrub comes back. */
        const std::uint64_t keep = it->second.source->kind() == SourceKind::VirtualSet ? 900 : 90;
        if (it->second.used + keep < m_draw) {
            m_byId.erase(it->second.id);
            m_sets.erase(it->first);
            m_graveyard.emplace_back(m_context->pendingFrameFenceValue(), std::move(it->second.source));
            it = m_sources.erase(it);
        } else {
            ++it;
        }
    }
    std::erase_if(m_readers, [&](const Reader &r) { return r.used + 1500 < m_draw; });
    std::erase_if(m_given, [&](const auto &given) { return given.second.used + 90 < m_draw; });
    m_pool->trim(kPoolKeep);
}

void Renderer::rest()
{
    m_context->waitForGpu();
    m_graveyard.clear();
    m_pool->trim(1);
}

int Renderer::gridColumns(int angles) { return std::max(1, int(std::ceil(std::sqrt(double(angles))))); }

/* ---- what a clip shows ---- */

FramePtr Renderer::words(const QString &text, const QMap<QString, QString> &look, int width, int height)
{
    QString key = QStringLiteral("%1 %2 %3").arg(width).arg(height).arg(text);
    for (auto it = look.begin(); it != look.end(); ++it)
        if (it.key() != QLatin1String("text"))
            key += QLatin1Char('\n') + it.key() + QLatin1Char('=') + it.value();
    if (const auto found = m_words.constFind(key); found != m_words.constEnd())
        return *found;
    if (m_words.size() > 40)
        m_words.clear();
    const FramePtr frame = frame_of(text_picture(text, look, width, height));
    m_words.insert(key, frame);
    return frame;
}

/* A still image, read once and kept while there is room. */
FramePtr Renderer::still(const QString &path)
{
    const auto found = m_stills.constFind(path);
    if (found != m_stills.constEnd())
        return *found;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    /* Larger than any sequence draws it: smaller from the start. */
    if (const QSize size = reader.size(); size.isValid() && std::max(size.width(), size.height()) > 8192)
        reader.setScaledSize(size.scaled(8192, 8192, Qt::KeepAspectRatio));
    const FramePtr frame = frame_of(reader.read());
    std::size_t held = 0;
    for (const FramePtr &other : std::as_const(m_stills))
        held += other ? other->data.size() : 0;
    if (held > (std::size_t(1) << 30))
        m_stills.clear();
    m_stills.insert(path, frame);
    return frame;
}

SourceId Renderer::fileSource(Build &build, const MediaItem &item, double time, const QString &key)
{
    if (!QFileInfo::exists(item.path)) {
        build.problems << item.name;
        const auto [id, unused] = source<ColorSource>(
            QStringLiteral("missing"), [] { return std::make_shared<ColorSource>("#7a1f2b", 1920, 1080); });
        return id;
    }
    QString path = item.path;
    if (build.shot.proxies)
        if (const QString proxy = item.settings.value(QStringLiteral("proxy")); !proxy.isEmpty() && QFileInfo::exists(proxy))
            path = proxy;
    FrameReader *from = reader(path, time, build.shot.playing);
    FramePtr frame = from->frame(time, build.shot.exact, build.shot.backwards);
    const auto [id, target] = source<FrameSource>(key, [] { return std::make_shared<FrameSource>(); });
    if (!frame && !from->error().isEmpty())
        build.problems << item.name;
    if (frame)
        target->show(std::move(frame));
    return target->has() ? id : 0;
}

SourceId Renderer::mediaSource(Build &build, const MediaItem &item, const Sequence &sequence, const Clip &clip,
                               const Track *track, double frame, const QString &prefix, int depth)
{
    const QString key = prefix + QString::number(clip.id);
    const double time = clip.mediaTime(frame, sequence.rate);
    const std::uint32_t width = std::uint32_t(sequence.width), height = std::uint32_t(sequence.height);
    switch (item.kind) {
    case MediaKind::File: return item.video ? fileSource(build, item, time, key) : 0;
    case MediaKind::Image: {
        const FramePtr picture = still(item.path);
        if (!picture) {
            build.problems << item.name;
            return 0;
        }
        const auto [id, target] = source<FrameSource>(key, [] { return std::make_shared<FrameSource>(); });
        target->show(picture);
        return id;
    }
    case MediaKind::Color: {
        const QString color = clip.settings.value(QStringLiteral("color"),
                                                  item.settings.value(QStringLiteral("color"), QStringLiteral("#000000")));
        return source<ColorSource>(QStringLiteral("color %1 %2x%3").arg(color).arg(width).arg(height), [&] {
                   return std::make_shared<ColorSource>(color.toStdString(), width, height);
               }).first;
    }
    case MediaKind::Bars:
        return source<TestPatternSource>(QStringLiteral("bars %1x%2").arg(width).arg(height), [&] {
                   return std::make_shared<TestPatternSource>(width, height);
               }).first;
    case MediaKind::Sequence: {
        const Sequence *inner = build.shot.project.sequence(item.sequence);
        if (!inner || depth >= kMaxDepth || build.shot.project.nests(sequence.id, inner->id))
            return 0;
        const SceneId scene = buildSequence(build, *inner, double(inner->rate.framesFloor(time)),
                                            key + QLatin1Char('/'), depth + 1);
        return source<SceneSource>(QStringLiteral("scene %1").arg(scene), [&] {
                   return std::make_shared<SceneSource>(scene);
               }).first;
    }
    case MediaKind::Multicam:
        if (!item.sequence.isEmpty() && build.shot.project.nests(sequence.id, item.sequence))
            return 0;
        return angleSource(build, item, clip.angle, time, key, depth);
    case MediaKind::Text: {
        const FramePtr picture = words(clip.settings.value(QStringLiteral("text")), clip.settings, int(width), int(height));
        if (!picture)
            return 0;
        const auto [id, target] = source<FrameSource>(key, [] { return std::make_shared<FrameSource>(); });
        target->show(picture);
        return id;
    }
    case MediaKind::Title: {
        if (!m_titles)
            return 0;
        TitleRequest request;
        request.key = key;
        request.path = item.path;
        request.title = item.settings.value(QStringLiteral("title"));
        request.settings = clip.settings;
        request.time = time;
        request.until = title_until(clip, sequence.rate);
        request.fps = sequence.rate.fps();
        request.portrait = height > width && item.settings.value(QStringLiteral("portrait")) == QLatin1String("1");
        request.width = int(width);
        request.height = int(height);
        request.wait = build.shot.exact;
        request.backwards = build.shot.backwards;
        for (auto it = clip.settings.begin(); it != clip.settings.end(); ++it) {
            const QString id = track_of(it.value());
            if (id.isEmpty() || !it.key().startsWith(QLatin1String("place.")))
                continue;
            const SceneId scene = trackScene(build, sequence, id.toLongLong(), frame, prefix, depth);
            if (scene)
                request.inputs.insert(it.key().mid(6), sceneFrame(build, scene, int(width), int(height)));
        }
        FramePtr picture = m_titles->picture(request);
        const auto [id, target] = source<FrameSource>(key, [] { return std::make_shared<FrameSource>(); });
        if (picture)
            target->show(std::move(picture));
        return target->has() ? id : 0;
    }
    case MediaKind::VirtualSet: {
        const std::string set = item.settings.value(QStringLiteral("set")).toStdString();
        const auto &sets = render::builtin_sets();
        const auto info = std::find_if(sets.begin(), sets.end(), [&](const render::SetInfo &s) { return s.id == set; });
        if (info == sets.end()) {
            build.problems << item.name;
            return 0;
        }
        SourceSettings settings;
        for (auto it = clip.settings.begin(); it != clip.settings.end(); ++it)
            if (!it.key().startsWith(QLatin1String("place.")))
                settings[it.key().toStdString()] = it.value().toStdString();
        settings["set"] = set;
        std::string camera = settings.count("camera") ? settings["camera"] : std::string();
        const auto preset = std::find_if(info->cameras.begin(), info->cameras.end(),
                                         [&](const render::CameraPreset &c) { return c.id == camera; });
        const render::CameraPreset &shot = preset == info->cameras.end() ? info->cameras.front() : *preset;
        camera = shot.id;
        settings["camera"] = camera;
        for (const render::PictureSlot &slot : info->places) {
            const QString id = track_of(clip.settings.value(QStringLiteral("place.") + QString::fromStdString(slot.id)));
            const SceneId scene =
                id.isEmpty() ? 0 : trackScene(build, sequence, id.toLongLong(), frame, prefix, depth);
            settings[slot.id] = std::to_string(scene);
        }
        /* The operator's changes to the camera move with keyframes. */
        for (const CameraField &field : kCameraFields) {
            const auto param = clip.params.constFind(QStringLiteral("camera_") + QLatin1String(field.id));
            if (param != clip.params.constEnd())
                settings[camera_key(camera, field.id)] = std::to_string(param->at(time));
        }
        /* The camera's own move starts with the clip. */
        render::CameraClock clock;
        const QString mode = clip.settings.value(QStringLiteral("move"));
        if (!mode.isEmpty() && shot.moveSeconds() > 0) {
            clock.set = true;
            clock.mode = camera_mode(mode.toStdString());
            clock.start = sequence.rate.seconds(clip.start);
            clock.rate = std::clamp(clip.settings.value(QStringLiteral("move_speed"), QStringLiteral("100")).toDouble(), 10.0, 400.0) / 100.0;
            clock.length = shot.moveSeconds();
            if (clip.settings.value(QStringLiteral("move_reverse")) == QLatin1String("1")) {
                clock.from = clock.length;
                clock.rate = -clock.rate;
            }
        }
        /* One for each camera of a track: a cut to another camera is a cut,
         * not the move the Broadcaster makes, and both sides of a transition
         * have their own. */
        const QString setKey = QStringLiteral("set %1 %2 %3%4").arg(QString::fromStdString(set), QString::fromStdString(camera),
                                                                   prefix, QString::number(track ? track->id : 0));
        try {
            const auto [id, target] = source<VirtualSetSource>(setKey, [&] {
                auto made = std::make_shared<VirtualSetSource>(*m_context, settings);
                made->prepare();
                return made;
            });
            target->configure(settings, clock);
            build.sets.push_back(setKey);
            return id;
        } catch (const std::exception &e) {
            m_sources.erase(setKey);
            build.problems << item.name + QStringLiteral(": ") + QString::fromUtf8(e.what());
            return 0;
        }
    }
    case MediaKind::Adjustment: return 0;
    }
    return 0;
}

/* A camera of a multicam clip: its file, or its track when something was done
 * to it there. */
SourceId Renderer::angleSource(Build &build, const MediaItem &item, int angle, double time, const QString &key, int depth)
{
    const AngleAt there = angle_at(build.shot.project, item, angle, time, true);
    if (!there.media)
        return 0;
    if (there.plain)
        return fileSource(build, *there.media, there.time, key);
    const Sequence *inner = build.shot.project.sequence(item.sequence);
    if (!inner || depth >= kMaxDepth)
        return 0;
    const SceneId scene = trackScene(build, *inner, item.angles[angle].video, double(inner->rate.framesFloor(time + 1e-6)),
                                     key + QLatin1Char('/'), depth + 1);
    if (!scene)
        return 0;
    return source<SceneSource>(QStringLiteral("scene %1").arg(scene), [&] {
               return std::make_shared<SceneSource>(scene);
           }).first;
}

SceneId Renderer::trackScene(Build &build, const Sequence &sequence, qint64 id, double frame, const QString &prefix,
                             int depth)
{
    const Track *track = sequence.track(id);
    const std::pair<QString, qint64> mark{prefix, id};
    if (!track || !track->video || build.inside.count(mark))
        return 0;
    build.inside.insert(mark);
    std::optional<Layer> layer = trackItem(build, sequence, *track, frame, prefix, depth);
    build.inside.erase(mark);
    if (!layer)
        return 0;
    Scene scene;
    scene.id = SceneId(idOf(QStringLiteral("track %1%2").arg(prefix).arg(id)));
    if (!build.state.find(scene.id)) {
        scene.layers.push_back(*layer);
        build.state.scenes.push_back(std::move(scene));
    }
    return SceneId(idOf(QStringLiteral("track %1%2").arg(prefix).arg(id)));
}

std::vector<VideoFilter> Renderer::filters(Build &build, const QList<Effect> &effects, double time,
                                           const Sequence &sequence, double frame, const QString &prefix, int depth)
{
    std::vector<VideoFilter> list;
    for (const Effect &effect : effects) {
        if (!effect.enabled)
            continue;
        VideoFilter filter;
        filter.kind = effect.kind.toStdString();
        filter.name = filter.kind;
        filter.file = effect.text.value(QStringLiteral("file")).toStdString();
        for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
            filter.values[it.key().toStdString()] = it->at(time);
        filter.values["_uid"] = double(effect.id);
        if (filter.kind == "dynamic_mask") {
            /* What it looks through is a track, whose picture is a scene. */
            const SceneId scene =
                trackScene(build, sequence, qint64(filter.value("source", 0)), frame, prefix, depth);
            filter.values["source"] =
                scene ? double(source<SceneSource>(QStringLiteral("scene %1").arg(scene), [&] {
                                  return std::make_shared<SceneSource>(scene);
                              }).first)
                      : 0.0;
        }
        build.late = build.late || filter.kind.starts_with("nvidia") || filter.kind.starts_with("plugin") ||
                     filter.kind.find(':') != std::string::npos;
        list.push_back(std::move(filter));
    }
    return list;
}

/* Every scene is drawn in the canvas's coordinates, whatever the size of the
 * sequence it is of: one inside another lies in the middle of the canvas, as
 * large as it fits. */
struct Region {
    double scale = 1, x = 0, y = 0;
};
static Region region_of(const Canvas &canvas, int width, int height)
{
    if (width < 1 || height < 1 || (int(canvas.width) == width && int(canvas.height) == height))
        return {};
    const double scale = std::min(double(canvas.width) / width, double(canvas.height) / height);
    return {scale, (canvas.width - width * scale) / 2, (canvas.height - height * scale) / 2};
}

std::optional<Layer> Renderer::clipLayer(Build &build, const Sequence &sequence, const Track &track, const Clip &clip,
                                         double frame, const QString &prefix, int depth)
{
    const MediaItem *item = build.shot.project.item(clip.media);
    if (!item || !clip.enabled)
        return {};
    const SourceId id = mediaSource(build, *item, sequence, clip, &track, frame, prefix, depth);
    if (!id)
        return {};
    const double time = clip.mediaTime(frame, sequence.rate);
    const Source *shown = m_byId[id];
    const Region here = region_of(build.state.canvas, sequence.width, sequence.height);
    double width = shown->width(), height = shown->height();
    /* The part of the picture that is it, in the picture's pixels. */
    double pixelsX = width, pixelsY = height, marginX = 0, marginY = 0;
    /* A frame's size is only known to the source once it was drawn. */
    if (const auto *picture = dynamic_cast<const FrameSource *>(shown)) {
        width = pixelsX = picture->frameWidth();
        height = pixelsY = picture->frameHeight();
        if (item->kind == MediaKind::File && item->width > 0 && item->height > 0)
            width = height * item->width / item->height;
    } else if (shown->kind() == SourceKind::Scene) {
        const Sequence *inner = build.shot.project.sequence(item->sequence);
        width = inner ? inner->width : sequence.width;
        height = inner ? inner->height : sequence.height;
        const Region within = region_of(build.state.canvas, int(width), int(height));
        pixelsX = width * within.scale;
        pixelsY = height * within.scale;
        marginX = within.x;
        marginY = within.y;
    } else if (shown->kind() == SourceKind::VirtualSet) {
        width = pixelsX = 1920;
        height = pixelsY = 1080;
    }
    if (width < 1 || height < 1)
        return {};

    Layer layer;
    layer.id = LayerId(idOf(QStringLiteral("layer ") + prefix + QString::number(clip.id)));
    layer.source = id;
    layer.blend = layer_blend_from_id(clip.settings.value(QStringLiteral("blend")).toStdString());
    /* Effects are the clip's, and a picture may be shown by several clips:
     * its filters then go on a scene of its own. */
    std::vector<VideoFilter> effects = filters(build, clip.effects, time, sequence, frame, prefix, depth);
    if (!effects.empty()) {
        if (dynamic_cast<const FrameSource *>(shown)) {
            build.state.sourceFilters[id] = std::move(effects);
        } else {
            Scene own;
            own.id = SceneId(idOf(QStringLiteral("own ") + prefix + QString::number(clip.id)));
            const double fit = std::min(double(sequence.width) / width, double(sequence.height) / height);
            Layer inner;
            inner.id = LayerId(idOf(QStringLiteral("inner ") + prefix + QString::number(clip.id)));
            inner.source = id;
            inner.transform.fit = false;
            inner.transform.width = float(width * fit * here.scale);
            inner.transform.height = float(height * fit * here.scale);
            inner.transform.x = float(here.x + (sequence.width - width * fit) / 2 * here.scale);
            inner.transform.y = float(here.y + (sequence.height - height * fit) / 2 * here.scale);
            inner.transform.cropLeft = inner.transform.cropRight = float(marginX);
            inner.transform.cropTop = inner.transform.cropBottom = float(marginY);
            own.layers.push_back(inner);
            const auto [scene, unused] = source<SceneSource>(QStringLiteral("scene %1").arg(own.id), [&] {
                return std::make_shared<SceneSource>(own.id);
            });
            build.state.sourceFilters[scene] = std::move(effects);
            build.state.scenes.push_back(std::move(own));
            layer.source = scene;
            width = sequence.width;
            height = sequence.height;
            pixelsX = width * here.scale;
            pixelsY = height * here.scale;
            marginX = here.x;
            marginY = here.y;
        }
    }

    const auto value = [&](const char *name) { return clip.param(QString::fromLatin1(name), time); };
    LayerTransform &t = layer.transform;
    t.fit = false;
    const double fit = std::min(double(sequence.width) / width, double(sequence.height) / height);
    const double scaleY = value("scale") / 100.0;
    const double scaleX = clip.settings.value(QStringLiteral("uniform"), QStringLiteral("1")) == QLatin1String("0")
                              ? value("scale_x") / 100.0
                              : scaleY;
    const double left = std::clamp(value("crop_left") / 100.0, 0.0, 1.0), top = std::clamp(value("crop_top") / 100.0, 0.0, 1.0),
                 right = std::clamp(value("crop_right") / 100.0, 0.0, 1.0 - left),
                 bottom = std::clamp(value("crop_bottom") / 100.0, 0.0, 1.0 - top);
    const double w = width * fit * std::abs(scaleX), h = height * fit * std::abs(scaleY);
    const double shownW = w * (1.0 - left - right), shownH = h * (1.0 - top - bottom);
    if (shownW < 0.01 || shownH < 0.01)
        return {};
    /* The anchor stands at the clip's position and everything turns about it. */
    const double angle = value("rotation"), radians = angle * 3.14159265358979 / 180.0;
    const double anchorX = value("anchor_x") * scaleX * fit, anchorY = value("anchor_y") * scaleY * fit;
    const double midX = (left - right) * w / 2 - anchorX, midY = (top - bottom) * h / 2 - anchorY;
    const double cx = sequence.width / 2.0 + value("x") + midX * std::cos(radians) - midY * std::sin(radians);
    const double cy = sequence.height / 2.0 + value("y") + midX * std::sin(radians) + midY * std::cos(radians);
    t.width = float(shownW * here.scale);
    t.height = float(shownH * here.scale);
    t.x = float(here.x + (cx - shownW / 2) * here.scale);
    t.y = float(here.y + (cy - shownH / 2) * here.scale);
    t.rotation = float(angle);
    t.opacity = float(std::clamp(value("opacity") / 100.0, 0.0, 1.0));
    /* In pixels of the picture as the source has it. */
    t.cropLeft = float(marginX + left * pixelsX);
    t.cropRight = float(marginX + right * pixelsX);
    t.cropTop = float(marginY + top * pixelsY);
    t.cropBottom = float(marginY + bottom * pixelsY);
    t.flipH = (clip.settings.value(QStringLiteral("flip_h")) == QLatin1String("1")) != (scaleX < 0);
    t.flipV = (clip.settings.value(QStringLiteral("flip_v")) == QLatin1String("1")) != (scaleY < 0);
    t.scaling = shownW * here.scale > pixelsX * 1.02 && !build.shot.playing ? LayerScaling::Bicubic : LayerScaling::Bilinear;
    return layer;
}

std::optional<Layer> Renderer::trackItem(Build &build, const Sequence &sequence, const Track &track, double frame,
                                         const QString &prefix, int depth)
{
    const qint64 at = qint64(std::floor(frame + 1e-6));
    for (const Transition &x : track.transitions) {
        if (at < x.start() || at >= x.end())
            continue;
        const double along = x.through((double(at - x.start()) + 0.5) / double(x.end() - x.start()));
        const Clip *clip = track.find(x.left ? x.left : x.right);
        if (clip && (!x.left || !x.right) && x.kind == QLatin1String("dissolve") &&
            layer_blend_from_id(clip->settings.value(QStringLiteral("blend")).toStdString()) != LayerBlend::Normal) {
            /* A fade of a clip that blends in some other way: it goes on so,
             * less of it. As the eye sees it, like the dissolve. */
            std::optional<Layer> layer = clipLayer(build, sequence, track, *clip, frame, prefix, depth);
            const double much = x.left ? 1 - along : along;
            if (layer)
                layer->transform.opacity *= float(much * much);
            return layer;
        }
        const Clip *sides[2] = {x.left ? track.find(x.left) : nullptr, x.right ? track.find(x.right) : nullptr};
        SceneId scenes[2] = {0, 0};
        for (int i = 0; i < 2; ++i) {
            if (!sides[i])
                continue;
            const std::optional<Layer> layer = clipLayer(build, sequence, track, *sides[i], frame, prefix, depth);
            if (!layer)
                continue;
            Scene scene;
            scene.id = SceneId(idOf(QStringLiteral("side %1%2 %3").arg(prefix).arg(x.id).arg(i)));
            scene.layers.push_back(*layer);
            scenes[i] = scene.id;
            build.state.scenes.push_back(std::move(scene));
        }
        if (!scenes[0] && !scenes[1])
            return {};
        const auto [id, target] =
            source<TransitionSource>(QStringLiteral("transition %1%2").arg(prefix).arg(x.id),
                                     [&] { return std::make_shared<TransitionSource>(m_transitions); });
        const double length = double(x.end() - x.start());
        target->set(x.kind, x.values, scenes[0], scenes[1], along,
                    length * sequence.rate.seconds(1));
        Layer layer;
        layer.id = LayerId(idOf(QStringLiteral("transition layer %1%2").arg(prefix).arg(x.id)));
        layer.source = id;
        layer.transform.fit = false;
        layer.transform.width = float(build.state.canvas.width);
        layer.transform.height = float(build.state.canvas.height);
        return layer;
    }
    const Clip *clip = track.clipAt(at);
    return clip ? clipLayer(build, sequence, track, *clip, frame, prefix, depth) : std::nullopt;
}

SceneId Renderer::buildSequence(Build &build, const Sequence &sequence, double frame, const QString &prefix, int depth)
{
    const qint64 at = qint64(std::floor(frame + 1e-6));
    /* Tracks shown inside a set or a graphic are not shown by themselves, for
     * as long as it is there. */
    std::set<qint64> taken;
    for (const Track &track : sequence.tracks) {
        if (!track.video || track.hidden)
            continue;
        const Clip *clip = track.clipAt(at);
        const MediaItem *item = clip && clip->enabled ? build.shot.project.item(clip->media) : nullptr;
        if (!item || (item->kind != MediaKind::VirtualSet && item->kind != MediaKind::Title))
            continue;
        for (auto it = clip->settings.begin(); it != clip->settings.end(); ++it)
            if (it.key().startsWith(QLatin1String("place.")))
                if (const QString id = track_of(it.value()); !id.isEmpty())
                    taken.insert(id.toLongLong());
    }
    std::vector<Layer> layers; /* bottom first */
    int adjusted = 0;
    for (const Track &track : sequence.tracks) {
        if (!track.video || track.hidden || taken.count(track.id))
            continue;
        const Clip *clip = track.clipAt(at);
        const MediaItem *item = clip ? build.shot.project.item(clip->media) : nullptr;
        if (item && item->kind == MediaKind::Adjustment) {
            if (!clip->enabled || layers.empty())
                continue;
            const double time = clip->mediaTime(frame, sequence.rate);
            std::vector<VideoFilter> effects =
                filters(build, clip->effects, time, sequence, frame, prefix, depth);
            double opacity = std::clamp(clip->param(QStringLiteral("opacity"), time) / 100.0, 0.0, 1.0);
            for (const Transition &x : track.transitions)
                if (at >= x.start() && at < x.end() && (x.left ? x.left : x.right) == clip->id && !(x.left && x.right)) {
                    const double along = x.through((double(at - x.start()) + 0.5) / double(x.end() - x.start()));
                    opacity *= x.left ? 1 - along : along;
                }
            if (effects.empty() || opacity <= 0)
                continue;
            /* All that is under it, as one picture, with the effects. */
            Scene under;
            under.id = SceneId(idOf(QStringLiteral("under %1%2 %3").arg(prefix).arg(sequence.id).arg(adjusted++)));
            under.layers.assign(layers.rbegin(), layers.rend());
            const SceneId scene = under.id;
            build.state.scenes.push_back(std::move(under));
            /* Named after the clip: its own effects, whatever is under it. */
            const auto [id, unused] = source<SceneSource>(QStringLiteral("scene %1").arg(scene), [&] {
                return std::make_shared<SceneSource>(scene);
            });
            build.state.sourceFilters[id] = std::move(effects);
            Layer layer;
            layer.id = LayerId(idOf(QStringLiteral("layer ") + prefix + QString::number(clip->id)));
            layer.source = id;
            layer.transform.fit = false;
            const Region here = region_of(build.state.canvas, sequence.width, sequence.height);
            const double w = sequence.width * here.scale, h = sequence.height * here.scale;
            const auto crop = [&](const char *name) {
                return std::clamp(clip->param(QString::fromLatin1(name), time) / 100.0, 0.0, 1.0);
            };
            const double l = crop("crop_left"), r = crop("crop_right"), t = crop("crop_top"), b = crop("crop_bottom");
            if (l + r >= 1 || t + b >= 1)
                continue;
            layer.transform.x = float(here.x + l * w);
            layer.transform.y = float(here.y + t * h);
            layer.transform.width = float((1 - l - r) * w);
            layer.transform.height = float((1 - t - b) * h);
            layer.transform.cropLeft = float(here.x + l * w);
            layer.transform.cropRight = float(here.x + r * w);
            layer.transform.cropTop = float(here.y + t * h);
            layer.transform.cropBottom = float(here.y + b * h);
            layer.transform.opacity = float(opacity);
            if (opacity >= 1 && l + r + t + b <= 0)
                layers.clear();
            layers.push_back(layer);
            continue;
        }
        if (std::optional<Layer> layer = trackItem(build, sequence, track, frame, prefix, depth))
            layers.push_back(*layer);
    }
    const Caption *caption = depth == 0 && build.shot.what == Shot::What::Sequence && sequence.captionsShown
                                 ? sequence.captionAt(at) : nullptr;
    if (caption) {
        QMap<QString, QString> look;
        for (const char *name : {"font", "size", "bold", "italic", "color", "align", "leading", "tracking", "stroke", "stroke_color",
                                 "shadow", "box", "box_color", "box_opacity", "place"})
            look.insert(QLatin1String(name), sequence.captionLook.value(QLatin1String(name), text_default(QLatin1String(name), true)));
        if (const FramePtr picture = words(caption->text, look, sequence.width, sequence.height)) {
            const auto [id, target] = source<FrameSource>(QStringLiteral("caption"), [] { return std::make_shared<FrameSource>(); });
            target->show(picture);
            const Region here = region_of(build.state.canvas, sequence.width, sequence.height);
            Layer layer;
            layer.id = LayerId(idOf(QStringLiteral("caption layer")));
            layer.source = id;
            layer.transform.fit = false;
            layer.transform.x = float(here.x);
            layer.transform.y = float(here.y);
            layer.transform.width = float(sequence.width * here.scale);
            layer.transform.height = float(sequence.height * here.scale);
            layers.push_back(layer);
        }
    }
    Scene scene;
    scene.id = SceneId(idOf(QStringLiteral("sequence %1%2").arg(prefix, sequence.id)));
    scene.layers.assign(layers.rbegin(), layers.rend());
    const SceneId id = scene.id;
    build.state.scenes.push_back(std::move(scene));
    return id;
}

void Renderer::buildShot(Build &build)
{
    const Shot &shot = build.shot;
    if (shot.what == Shot::What::Sequence) {
        const Sequence *sequence = shot.project.sequence(shot.id);
        if (!sequence)
            return;
        build.state.canvas = {std::uint32_t(sequence->width), std::uint32_t(sequence->height), std::uint32_t(std::lround(sequence->rate.fps()))};
        build.frame = shot.frame;
        build.scene = buildSequence(build, *sequence, double(shot.frame), QString(), 0);
        return;
    }
    const MediaItem *item = shot.project.item(shot.id);
    if (!item)
        return;
    /* A media item by itself, as a clip of a sequence made for it. */
    Sequence sequence;
    sequence.id = QStringLiteral("shot");
    sequence.rate = Rate::of(item->fps > 0 ? item->fps : 25);
    build.frame = sequence.rate.frames(shot.seconds);
    const auto clip_of = [&](const MediaItem &media, double time, qint64 id) {
        Clip clip;
        clip.id = id;
        clip.media = media.id;
        clip.settings = media.settings;
        clip.start = build.frame;
        clip.length = 1;
        clip.in = time;
        /* By itself a graphic lasts as long as it was made to: else it would
         * be leaving in the one frame that is asked. */
        if (media.kind == MediaKind::Title) {
            const double own = media.settings.value(QStringLiteral("length")).toDouble();
            clip.settings[QStringLiteral("until")] = QString::number(own > 0 ? own : 5);
        }
        return clip;
    };
    if (shot.what == Shot::What::Media) {
        const bool own = item->kind == MediaKind::File || item->kind == MediaKind::Image;
        sequence.width = own && item->width > 0 ? item->width : std::max(shot.width, 16);
        sequence.height = own && item->height > 0 ? item->height : std::max(shot.height, 16);
        if (!own) {
            const Sequence *nested = shot.project.sequence(item->sequence);
            const Sequence *like = nested ? nested : shot.project.active();
            sequence.width = like ? like->width : 1920;
            sequence.height = like ? like->height : 1080;
        }
        build.state.canvas = {std::uint32_t(sequence.width), std::uint32_t(sequence.height), std::uint32_t(std::lround(sequence.rate.fps()))};
        Track track;
        track.id = 1;
        track.clips.append(clip_of(*item, shot.seconds, 1));
        sequence.tracks.append(track);
        build.scene = buildSequence(build, sequence, double(build.frame), QStringLiteral("media ") + item->id + QLatin1Char(' '), 0);
        return;
    }
    /* The angles, each in its own cell. */
    const int count = int(item->angles.size()), columns = gridColumns(count), rows = (count + columns - 1) / columns;
    const int cellW = 960, cellH = 540;
    sequence.width = cellW * columns;
    sequence.height = cellH * std::max(1, rows);
    build.state.canvas = {std::uint32_t(sequence.width), std::uint32_t(sequence.height), std::uint32_t(std::lround(sequence.rate.fps()))};
    Scene scene;
    scene.id = SceneId(idOf(QStringLiteral("angles ") + item->id));
    for (int i = 0; i < count; ++i) {
        const AngleAt there = angle_at(shot.project, *item, i, shot.seconds, true);
        const MediaItem *file = there.media;
        if (!file || there.time < 0 || (file->duration > 0 && there.time >= file->duration))
            continue;
        const SourceId id = angleSource(build, *item, i, shot.seconds, QStringLiteral("angle %1 %2").arg(item->id).arg(i), 0);
        if (!id)
            continue;
        Layer layer;
        layer.id = LayerId(idOf(QStringLiteral("angle layer %1").arg(i)));
        layer.source = id;
        layer.transform.fit = false;
        /* A track is a picture of its timeline, with nothing around it. */
        const MediaItem *sized = there.plain ? file : item;
        const double aspect = sized->width > 0 && sized->height > 0 ? double(sized->width) / sized->height : 16.0 / 9;
        if (!there.plain) {
            const Region within = region_of(build.state.canvas, item->width, item->height);
            layer.transform.cropLeft = layer.transform.cropRight = float(within.x);
            layer.transform.cropTop = layer.transform.cropBottom = float(within.y);
        }
        const double w = std::min<double>(cellW - 8, (cellH - 8) * aspect), h = w / aspect;
        layer.transform.width = float(w);
        layer.transform.height = float(h);
        layer.transform.x = float((i % columns) * cellW + (cellW - w) / 2);
        layer.transform.y = float((i / columns) * cellH + (cellH - h) / 2);
        scene.layers.push_back(layer);
    }
    build.scene = scene.id;
    build.state.scenes.push_back(std::move(scene));
}

/* ---- drawing ---- */

void Renderer::submit(Build &build, const Target &target)
{
    /* The effects that move follow the recording, so that a frame is the same
     * whenever it is drawn. */
    VideoEffects::setMoment(build.shot.what == Shot::What::Sequence && build.shot.project.sequence(build.shot.id)
                                ? build.shot.project.sequence(build.shot.id)->rate.seconds(double(build.shot.frame))
                                : build.shot.seconds,
                            build.shot.exact);
    D3D12Context &context = *m_context;
    ID3D12GraphicsCommandList *list = context.beginFrame();
    {
        RenderGraph graph(context, *m_pool);
        const Shot &shot = build.shot;
        const Sequence *sequence = shot.what == Shot::What::Sequence ? shot.project.sequence(shot.id) : nullptr;
        const double time = sequence ? sequence->rate.seconds(shot.frame) : shot.seconds;
        SourceFrameContext frame{context, list, graph, *m_pipelines, context.pendingFrameFenceValue(), time};
        PluginVideoFilters::instance().beginFrame(context, build.state);
        NvidiaVideoEffects::instance().beginFrame(context);
        m_compositor->beginFrame(build.state);

        const std::uint32_t width = std::uint32_t(shot.width), height = std::uint32_t(shot.height);
        const RGHandle canvas = graph.createTexture({width, height, kCanvasFormat, {0, 0, 0, shot.alpha ? 0.0f : 1.0f}}, "Canvas");
        m_compositor->buildScene(frame, build.state, build.scene, kMainCanvas, canvas, width, height,
                                 [this](SourceId id) {
                                     const auto found = m_byId.find(id);
                                     return found == m_byId.end() ? nullptr : found->second;
                                 },
                                 true, shot.alpha ? 0.0f : 1.0f);

        const RGTextureDesc out{width, height, kSdrFormat};
        const RGHandle monitor =
            target.texture ? graph.importTexture(target.texture, out, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Monitor")
                           : graph.createTexture(out, "Picture");
        const CompositorPipelines &pipelines = *m_pipelines;
        graph.addPass("Monitor", [canvas, monitor, &pipelines, alpha = shot.alpha](PassContext &pass) {
            ID3D12GraphicsCommandList *commands = pass.list();
            const RGTextureDesc &desc = pass.desc(monitor);
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(monitor);
            const D3D12_VIEWPORT viewport{0, 0, float(desc.width), float(desc.height), 0, 1};
            const D3D12_RECT scissor{0, 0, LONG(desc.width), LONG(desc.height)};
            commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            commands->RSSetViewports(1, &viewport);
            commands->RSSetScissorRects(1, &scissor);
            commands->SetGraphicsRootSignature(pipelines.rootSignature());
            commands->SetPipelineState(pipelines.get(alpha ? Pipeline::SceneFeed : Pipeline::Monitor));
            commands->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                                     pass.srvTable({pass.srv(canvas), pass.srv(canvas)}));
            const DrawConstants constants = whole_target();
            commands->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(constants) / 4,
                                                    &constants, 0);
            commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            commands->DrawInstanced(4, 1, 0, 0);
        }).read(canvas).write(monitor);
        graph.markOutput(monitor);

        if (target.readback) {
            Readback &back = *target.readback;
            const std::uint32_t pitch = (width * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) &
                                        ~std::uint32_t(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
            if (!back.buffer || back.width != width || back.height != height) {
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = std::uint64_t(pitch) * height;
                desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                back.buffer.Reset();
                throw_if_failed(context.device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                          IID_PPV_ARGS(&back.buffer)),
                                "CreateCommittedResource(readback)");
                back.width = width;
                back.height = height;
                back.pitch = pitch;
            }
            /* The graph leaves a texture it made as its last pass did: this
             * pass "reads" it, and copies from where that leaves it. */
            ID3D12Resource *buffer = back.buffer.Get();
            const RGHandle done = graph.createTexture({4, 4, kSdrFormat}, "Copied");
            graph.addPass("Read back", [monitor, buffer, width, height, pitch](PassContext &pass) {
                ID3D12Resource *texture = pass.resource(monitor);
                D3D12_RESOURCE_BARRIER barrier = transition_barrier(texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                pass.list()->ResourceBarrier(1, &barrier);
                D3D12_TEXTURE_COPY_LOCATION to{buffer, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
                to.PlacedFootprint = {0, {kSdrFormat, width, height, 1, pitch}};
                D3D12_TEXTURE_COPY_LOCATION from{texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
                from.SubresourceIndex = 0;
                pass.list()->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
                std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                pass.list()->ResourceBarrier(1, &barrier);
            }).read(monitor).write(done);
            graph.markOutput(done);
        }

        for (const auto &run : frame.beforeExecute)
            run();
        graph.execute(list);
        PluginVideoFilters::instance().record(list);
        NvidiaVideoEffects::instance().record(list);
        const std::uint64_t fence = context.endFrame();
        PluginVideoFilters::instance().submitted(fence);
        NvidiaVideoEffects::instance().submitted(fence);
        for (const auto &[signal, value] : frame.afterSubmit)
            context.queue()->Signal(signal.Get(), value);
        m_pool->endFrame(fence);
        if (target.readback)
            target.readback->fence = fence;
    }
}

/* A scene of the picture being built, drawn first by itself: Flux Motion takes
 * it as pixels. */
FramePtr Renderer::sceneFrame(Build &build, SceneId scene, int width, int height)
{
    Shot shot;
    shot.what = build.shot.what;
    shot.project = build.shot.project;
    shot.id = build.shot.id;
    shot.frame = build.shot.frame;
    shot.seconds = build.shot.seconds;
    shot.width = width;
    shot.height = height;
    shot.alpha = true;
    Build own{shot, build.state, scene, {}, {}, false, build.frame, {}};
    Given &given = m_given[scene];
    given.used = m_draw;
    submit(own, {nullptr, &given.readback});
    auto frame = std::make_shared<VideoFrame>();
    frame->width = std::uint32_t(width);
    frame->height = std::uint32_t(height);
    frame->format = DXGI_FORMAT_B8G8R8A8_UNORM;
    frame->premultiplied = true;
    frame->opaque = false;
    frame->data.resize(std::size_t(width) * height * 4);
    collect(given.readback, frame->data.data(), std::size_t(width) * 4, true);
    /* The same picture is the same frame: Flux Motion need not draw again. */
    if (given.frame && given.frame->width == frame->width && given.frame->data == frame->data)
        return given.frame;
    frame->serial = next_frame_serial();
    given.frame = frame;
    return frame;
}

std::uint64_t Renderer::draw(const Shot &shot, const Target &target)
{
    ++m_draw;
    Build build{shot, {}, 0, {}, {}, false, 0, {}};
    if (shot.exact && shot.what == Shot::What::Sequence) {
        /* Every file starts decoding before the first is waited for. */
        Shot ask = shot;
        ask.exact = false;
        prepareAhead(ask);
    }
    buildShot(build);
    if (!build.scene) {
        Scene empty;
        empty.id = SceneId(idOf(QStringLiteral("nothing")));
        build.scene = empty.id;
        if (!build.state.canvas.width)
            build.state.canvas = {std::uint32_t(shot.width), std::uint32_t(shot.height), 25};
        build.state.scenes.push_back(std::move(empty));
    }
    m_problems = build.problems;
    if (shot.exact) {
        /* A set is there from its first picture on, and clean: after a jump it
         * is drawn until its light has settled. */
        int again = 0;
        for (const QString &key : build.sets) {
            auto *set = static_cast<VirtualSetSource *>(m_sources[key].source.get());
            set->prepare();
            for (int waited = 0; set->loading() && waited < 60000; waited += 5) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                if (waited % 100 == 0)
                    set->prepare();
            }
            SetState &state = m_sets[key];
            if (state.frame < 0 || std::abs(build.frame - state.frame) > 2)
                again = kSetWarmDraws;
            state.frame = build.frame;
        }
        if (build.late)
            again = std::max(again, 3);
        for (int i = 0; i < again; ++i) {
            submit(build, {});
            if (build.late) {
                m_context->waitForGpu();
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
        }
    } else {
        for (const QString &key : build.sets)
            m_sets[key].frame = build.frame;
    }
    const std::uint64_t value = m_context->pendingFrameFenceValue();
    submit(build, target);
    retire();
    return value;
}

bool Renderer::collect(const Readback &readback, std::uint8_t *out, std::size_t stride, bool bgra)
{
    if (!readback.buffer || !readback.fence)
        return false;
    ID3D12Fence *fence = m_context->frameFence();
    if (fence->GetCompletedValue() < readback.fence)
        fence->SetEventOnCompletion(readback.fence, nullptr); /* returns when it is reached */
    const D3D12_RANGE range{0, std::size_t(readback.pitch) * readback.height}, none{0, 0};
    void *mapped = nullptr;
    if (FAILED(readback.buffer->Map(0, &range, &mapped)))
        return false;
    for (std::uint32_t y = 0; y < readback.height; ++y) {
        const std::uint8_t *from = static_cast<const std::uint8_t *>(mapped) + std::size_t(y) * readback.pitch;
        std::uint8_t *to = out + std::size_t(y) * stride;
        if (!bgra) {
            std::memcpy(to, from, std::size_t(readback.width) * 4);
            continue;
        }
        const auto *in = reinterpret_cast<const std::uint32_t *>(from);
        auto *o = reinterpret_cast<std::uint32_t *>(to);
        for (std::uint32_t x = 0; x < readback.width; ++x) {
            const std::uint32_t c = in[x];
            o[x] = (c & 0xff00ff00u) | ((c & 0xffu) << 16) | ((c >> 16) & 0xffu);
        }
    }
    readback.buffer->Unmap(0, &none);
    return true;
}

QImage Renderer::image(const Shot &shot)
{
    if (shot.width < 1 || shot.height < 1)
        return {};
    Readback readback;
    draw(shot, {nullptr, &readback});
    QImage image(shot.width, shot.height, shot.alpha ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_RGBX8888);
    if (!collect(readback, image.bits(), std::size_t(image.bytesPerLine()), false))
        return {};
    return image;
}

void Renderer::prepareAhead(const Shot &shot)
{
    if (shot.what != Shot::What::Sequence)
        return;
    const Sequence *sequence = shot.project.sequence(shot.id);
    if (!sequence)
        return;
    const qint64 reach = sequence->rate.frames(kAheadSeconds);
    for (const Track &track : sequence->tracks) {
        if (!track.video || track.hidden)
            continue;
        for (const Clip &clip : track.clips) {
            const bool now = clip.start <= shot.frame && clip.end() > shot.frame;
            const bool soon = shot.playing && (shot.backwards ? clip.end() <= shot.frame && clip.end() > shot.frame - reach
                                                              : clip.start > shot.frame && clip.start <= shot.frame + reach);
            if (!clip.enabled || (!now && !soon))
                continue;
            const MediaItem *item = shot.project.item(clip.media);
            double time = clip.mediaTime(double(now ? shot.frame : shot.backwards ? clip.end() - 1 : clip.start), sequence->rate);
            if (item && item->kind == MediaKind::Multicam) {
                const AngleAt there = angle_at(shot.project, *item, clip.angle, time, true);
                item = there.media;
                time = there.time;
            }
            if (!item || item->kind != MediaKind::File || !item->video || !QFileInfo::exists(item->path))
                continue;
            reader(item->path, time, shot.playing)->prepare(time, shot.backwards != clip.reverse);
        }
    }
}

} // namespace flux::vision
