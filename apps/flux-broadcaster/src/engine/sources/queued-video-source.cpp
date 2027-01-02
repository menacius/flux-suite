#include "queued-video-source.h"

#include "../compositor-pipelines.h"
#include "../media/media-clock.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace flux::broadcaster::engine {

namespace {

/* More than this many frames waiting means the engine is not taking them
 * (the source is in no scene, or the clock is far off): keep the newest. */
constexpr std::size_t kMaxQueued = 180;
/* Frames overtaken by a newer one this long ago will not be shown: the
 * engine would have taken them by now. More than any tick runs late. */
constexpr double kOvertakenSeconds = 0.15;

std::size_t frame_bytes(const QueuedFrame &frame)
{
    switch (frame.format) {
    case QueuedFrame::Format::Nv12: return std::size_t(frame.width) * frame.height * 3 / 2;
    case QueuedFrame::Format::Uyvy: return std::size_t(frame.width) * frame.height * 2;
    case QueuedFrame::Format::Bgra:
    case QueuedFrame::Format::Bgrx: break;
    }
    return std::size_t(frame.width) * frame.height * 4;
}

/* The texture a frame is uploaded into: UYVY pairs as one RGBA8 texel. */
DXGI_FORMAT upload_format(QueuedFrame::Format format)
{
    switch (format) {
    case QueuedFrame::Format::Nv12: return DXGI_FORMAT_NV12;
    case QueuedFrame::Format::Uyvy: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case QueuedFrame::Format::Bgra:
    case QueuedFrame::Format::Bgrx: break;
    }
    return DXGI_FORMAT_B8G8R8A8_UNORM;
}

} // namespace

std::size_t QueuedVideoSource::queued() const
{
    std::lock_guard lock(m_mutex);
    return m_queue.size();
}

std::size_t QueuedVideoSource::queuedOnGpu() const
{
    std::lock_guard lock(m_mutex);
    return std::size_t(std::count_if(m_queue.begin(), m_queue.end(), [](const QueuedFrame &f) { return f.gpu != nullptr; }));
}

void QueuedVideoSource::recycleLocked(std::vector<std::uint8_t> &&data)
{
    /* Not taken when there are enough: the caller frees it. */
    if (data.capacity() > 0 && m_spare.size() < 4)
        m_spare.push_back(std::move(data));
}

void QueuedVideoSource::dropGpuPicture(std::uint64_t frameFence)
{
    if (!m_gpu)
        return;
    m_retired.emplace_back(m_gpu->texture, frameFence);
    m_gpu.reset();
}

void QueuedVideoSource::setBlend(FrameBlend blend, double interval)
{
    std::lock_guard lock(m_mutex);
    m_blend = blend;
    m_interval = interval;
}

void QueuedVideoSource::forgetBefore(std::uint64_t frameFence)
{
    if (m_before.gpu)
        m_retired.emplace_back(m_before.gpu->texture, frameFence);
    m_before.gpu.reset();
    m_before.have = false;
}

void QueuedVideoSource::keepBefore(std::uint64_t frameFence)
{
    forgetBefore(frameFence);
    m_before.time = m_time;
    m_before.have = true;
    if (m_gpu) {
        m_before.gpu = std::move(m_gpu);
        return;
    }
    /* The two textures take turns. */
    std::swap(m_before.texture, m_texture);
    std::swap(m_before.format, m_format);
    std::swap(m_before.width, m_textureWidth);
    std::swap(m_before.height, m_textureHeight);
}

bool QueuedVideoSource::blend(SourceFrameContext &frame, SourcePicture &picture)
{
    FrameBlend mode;
    double interval;
    {
        std::lock_guard lock(m_mutex);
        mode = m_blend;
        interval = m_interval;
    }
    const double span = m_time - m_before.time;
    if (mode == FrameBlend::Off || !m_before.have || span <= 0 || span > interval * 1.6)
        return false;
    /* NV12 files only: with alpha, one over another is not a mix. */
    ID3D12Resource *from = m_before.gpu ? m_before.gpu->texture.Get() : m_before.texture.Get();
    const std::uint32_t width = m_before.gpu ? m_before.gpu->width : m_before.width;
    const std::uint32_t height = m_before.gpu ? m_before.gpu->height : m_before.height;
    if (!from || picture.layout != PixelLayout::Nv12 || (!m_before.gpu && m_before.format != QueuedFrame::Format::Nv12) ||
        width != picture.width || height != picture.height)
        return false;
    float share = float(std::clamp((frame.timeSeconds - m_before.time) / span, 0.0, 1.0));
    if (mode == FrameBlend::Smooth) {
        const float t = std::clamp((share - 0.2f) / 0.6f, 0.0f, 1.0f);
        share = t * t * (3.0f - 2.0f * t);
    }
    if (share > 0.995f)
        return false;
    if (m_before.gpu)
        m_before.gpu->readUntil = frame.frameFenceValue;
    if (m_blendedFrame != frame.frameFenceValue) {
        const D3D12_RESOURCE_STATES state =
            m_before.gpu ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        const RGHandle before =
            frame.graph.importTexture(from, {width, height, DXGI_FORMAT_NV12}, state, state, "Frame before");
        const RGHandle current = picture.texture;
        const RGHandle mixed = frame.graph.createTexture({width, height, kCanvasFormat}, "Blended frames");
        DrawConstants k{};
        k.row0[0] = 2.0f; k.row0[2] = -1.0f;
        k.row1[1] = -2.0f; k.row1[2] = 1.0f;
        k.uvRect[2] = 1.0f; k.uvRect[3] = 1.0f;
        k.params[0] = 1.0f;
        k.color[0] = picture.scale;
        k.color[2] = float(picture.yuv);
        DrawConstants over = k;
        over.params[0] = share;
        const CompositorPipelines &pipelines = frame.pipelines;
        frame.graph
            .addPass("Frame blend",
                     [before, current, mixed, k, over, width, height, &pipelines](PassContext &pass) {
                         ID3D12GraphicsCommandList *list = pass.list();
                         const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(mixed);
                         list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                         const D3D12_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
                         const D3D12_RECT scissor{0, 0, LONG(width), LONG(height)};
                         list->RSSetViewports(1, &viewport);
                         list->RSSetScissorRects(1, &scissor);
                         list->SetGraphicsRootSignature(pipelines.rootSignature());
                         list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
                         const auto draw = [&](Pipeline pipeline, RGHandle from, const DrawConstants &constants) {
                             ID3D12Resource *source = pass.resource(from);
                             list->SetPipelineState(pipelines.get(pipeline));
                             list->SetGraphicsRootDescriptorTable(
                                 CompositorPipelines::kTextureTableParameter,
                                 pass.srvTable({{source, DXGI_FORMAT_R8_UNORM, 0}, {source, DXGI_FORMAT_R8G8_UNORM, 1}}));
                             list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                                 sizeof(DrawConstants) / 4, &constants, 0);
                             list->DrawInstanced(4, 1, 0, 0);
                         };
                         draw(Pipeline::DecodeNv12, before, k);
                         draw(Pipeline::LayerNv12, current, over);
                     })
            .read(before)
            .read(current)
            .write(mixed);
        m_blended = mixed;
        m_blendedFrame = frame.frameFenceValue;
    }
    picture.texture = m_blended;
    picture.layout = PixelLayout::Linear;
    picture.format = kCanvasFormat;
    picture.scale = 1.0f;
    picture.yuv = 0;
    return true;
}

void QueuedVideoSource::submitFrame(QueuedFrame frame)
{
    if (frame.width == 0 || frame.height == 0 || (!frame.gpu && frame.data.size() < frame_bytes(frame)) ||
        (frame.format == QueuedFrame::Format::Uyvy && (frame.width & 1)))
        return;
    setSize(frame.width, frame.height);
    /* Freed after the lock is let go: large buffers take a while to free,
     * and the engine takes this lock on the render thread. */
    std::vector<QueuedFrame> dropped;
    std::lock_guard lock(m_mutex);
    if (m_regularize) {
        frame.time = m_cadence.regularize(frame.time);
        m_health.frame(media::now_seconds());
    }
    if (!m_queue.empty() && frame.time < m_queue.back().time) {
        for (QueuedFrame &old : m_queue)
            recycleLocked(std::move(old.data));
        m_queue.clear();
    }
    m_queue.push_back(std::move(frame));
    /* Nothing draws the source: its frames go as they are overtaken, here,
     * not all at once on the render thread when it is drawn again. */
    const double overtaken = media::now_seconds() - kOvertakenSeconds;
    while (m_queue.size() > kMaxQueued || (m_queue.size() > 1 && m_queue[1].time <= overtaken)) {
        recycleLocked(std::move(m_queue.front().data));
        dropped.push_back(std::move(m_queue.front()));
        m_queue.pop_front();
    }
}

void QueuedVideoSource::setRegularize(bool on)
{
    std::lock_guard lock(m_mutex);
    m_regularize = on;
    m_cadence.reset();
    m_health.reset();
}

void QueuedVideoSource::describeLive(std::string label, double nominalFps, std::string hint)
{
    m_health.configure(std::move(label), nominalFps, std::move(hint));
}

SourceHealth QueuedVideoSource::health() const
{
    bool live;
    {
        std::lock_guard lock(m_mutex);
        live = m_regularize;
    }
    return live ? m_health.health(media::now_seconds()) : SourceHealth{};
}

std::vector<std::uint8_t> QueuedVideoSource::takeBuffer(std::size_t bytes)
{
    std::lock_guard lock(m_mutex);
    for (auto it = m_spare.begin(); it != m_spare.end(); ++it) {
        if (it->capacity() >= bytes) {
            std::vector<std::uint8_t> buffer = std::move(*it);
            m_spare.erase(it);
            buffer.resize(bytes);
            return buffer;
        }
    }
    return std::vector<std::uint8_t>(bytes);
}

void QueuedVideoSource::clearFrames()
{
    std::lock_guard lock(m_mutex);
    for (QueuedFrame &old : m_queue)
        recycleLocked(std::move(old.data));
    m_queue.clear();
    m_cut = true;
    m_cadence.reset();
    m_health.reset();
}

void QueuedVideoSource::shiftFrames(double seconds)
{
    std::lock_guard lock(m_mutex);
    m_cadence.reset();
    for (QueuedFrame &frame : m_queue)
        frame.time += seconds;
}

void QueuedVideoSource::clearPicture()
{
    clearFrames();
    std::lock_guard lock(m_mutex);
    m_clearPicture = true;
}

bool QueuedVideoSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });

    /* Once per frame: a source drawn in several places uploads once. */
    if (frame.frameFenceValue != m_lastFrameFence) {
        m_lastFrameFence = frame.frameFenceValue;
        QueuedFrame due;
        bool found = false;
        bool clear = false;
        bool blending = false, cut = false;
        {
            std::lock_guard lock(m_mutex);
            if (m_clearPicture) {
                m_clearPicture = false;
                m_havePicture = false;
                clear = true;
            }
            /* Blending looks one picture ahead. */
            blending = m_blend != FrameBlend::Off && m_interval > 0;
            const double until = frame.timeSeconds + (blending ? std::min(m_interval, 0.5) : 0.0);
            while (!m_queue.empty() && m_queue.front().time <= until) {
                if (found)
                    recycleLocked(std::move(due.data));
                due = std::move(m_queue.front());
                m_queue.pop_front();
                found = true;
            }
        }
        {
            std::lock_guard lock(m_mutex);
            /* After a seek the next picture does not follow the one shown. */
            if (found || clear)
                cut = std::exchange(m_cut, false);
        }
        if (clear)
            dropGpuPicture(frame.frameFenceValue);
        if (clear || cut || !blending)
            forgetBefore(frame.frameFenceValue);
        if (found) {
            if (blending && m_havePicture && !cut)
                keepBefore(frame.frameFenceValue);
            m_time = due.time;
        }
        if (found)
            m_shownPlace = due.place;
        if (found && due.gpu) {
            /* On the GPU already: the queue waits there for the producer's
             * copy, once. */
            dropGpuPicture(frame.frameFenceValue);
            m_gpu = std::move(due.gpu);
            frame.context.waitOnQueue(m_gpu->ready.Get(), m_gpu->readyValue, "the picture of " + m_gpuName);
            m_havePicture = true;
        } else if (found) {
            if (upload(frame, due)) {
                dropGpuPicture(frame.frameFenceValue);
                m_havePicture = true;
            }
            std::lock_guard lock(m_mutex);
            recycleLocked(std::move(due.data));
        }
    }
    if (m_havePicture && m_gpu) {
        m_gpu->readUntil = frame.frameFenceValue;
        /* Shared textures decay to COMMON between uses on different devices. */
        picture.texture = frame.graph.importTexture(m_gpu->texture.Get(),
                                                    {m_gpu->width, m_gpu->height, DXGI_FORMAT_NV12},
                                                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                    "Queued GPU frame");
        picture.layout = PixelLayout::Nv12;
        picture.format = DXGI_FORMAT_NV12;
        picture.width = m_gpu->width;
        picture.height = m_gpu->height;
        blend(frame, picture);
        return true;
    }
    if (!m_havePicture || !m_texture)
        return false;

    if (m_format == QueuedFrame::Format::Uyvy) {
        if (!m_converted)
            return false;
        picture.texture = m_convertedFrame == frame.frameFenceValue
                              ? m_convertedHandle
                              : frame.graph.importTexture(m_converted.Get(),
                                                          {m_textureWidth, m_textureHeight, kSdrFormat},
                                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Queued frame");
        picture.layout = PixelLayout::Rgbx;
        picture.format = kSdrFormat;
        picture.width = m_textureWidth;
        picture.height = m_textureHeight;
        return true;
    }

    const bool nv12 = m_format == QueuedFrame::Format::Nv12;
    const DXGI_FORMAT format = nv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
    picture.texture = frame.graph.importTexture(m_texture.Get(), {m_textureWidth, m_textureHeight, format},
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Queued frame");
    picture.layout = nv12 ? PixelLayout::Nv12
                   : m_format == QueuedFrame::Format::Bgrx ? PixelLayout::Rgbx
                                                           : PixelLayout::Rgba;
    picture.format = format;
    picture.width = m_textureWidth;
    picture.height = m_textureHeight;
    blend(frame, picture);
    return true;
}

bool QueuedVideoSource::upload(SourceFrameContext &frame, const QueuedFrame &queued)
{
    ID3D12Device *device = frame.context.device();
    const bool nv12 = queued.format == QueuedFrame::Format::Nv12;
    const bool uyvy = queued.format == QueuedFrame::Format::Uyvy;
    const DXGI_FORMAT format = upload_format(queued.format);
    if (!m_texture || m_format != queued.format || m_textureWidth != queued.width ||
        m_textureHeight != queued.height) {
        if (m_texture)
            m_retired.emplace_back(m_texture, frame.frameFenceValue);
        if (m_converted)
            m_retired.emplace_back(m_converted, frame.frameFenceValue);
        m_texture.Reset();
        m_converted.Reset();
        m_texture = create_texture_2d(device, uyvy ? queued.width / 2 : queued.width, queued.height, format,
                                      D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                      L"Flux Broadcaster queued frame");
        if (uyvy && m_texture)
            m_converted = create_texture_2d(device, queued.width, queued.height, kSdrFormat,
                                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                            L"Flux Broadcaster queued frame (converted)");
        if (!m_texture || (uyvy && !m_converted)) {
            m_texture.Reset();
            m_converted.Reset();
            return false;
        }
        m_format = queued.format;
        m_textureWidth = queued.width;
        m_textureHeight = queued.height;
    }

    const UINT planes = nv12 ? 2 : 1;
    D3D12_RESOURCE_DESC desc = m_texture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2];
    UINT rows[2];
    UINT64 rowSizes[2];
    UINT64 total = 0;
    device->GetCopyableFootprints(&desc, 0, planes, 0, layouts, rows, rowSizes, &total);

    auto staging = frame.context.allocateUpload(total);
    const std::size_t rowBytes = nv12 ? queued.width : std::size_t(queued.width) * (uyvy ? 2 : 4);
    const std::uint8_t *src = queued.data.data();
    for (UINT plane = 0; plane < planes; ++plane) {
        for (UINT row = 0; row < rows[plane]; ++row) {
            std::memcpy(static_cast<std::uint8_t *>(staging.cpu) + layouts[plane].Offset +
                            std::size_t(row) * layouts[plane].Footprint.RowPitch,
                        src, rowBytes);
            src += rowBytes;
        }
    }

    ID3D12GraphicsCommandList *list = frame.list;
    auto barrier = transition_barrier(m_texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                      D3D12_RESOURCE_STATE_COPY_DEST);
    list->ResourceBarrier(1, &barrier);
    for (UINT plane = 0; plane < planes; ++plane) {
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = m_texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = plane;
        D3D12_TEXTURE_COPY_LOCATION from{};
        from.pResource = staging.buffer;
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = layouts[plane];
        from.PlacedFootprint.Offset += staging.offset;
        list->CopyTextureRegion(&dst, 0, 0, 0, &from, nullptr);
    }
    barrier = transition_barrier(m_texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &barrier);

    if (uyvy) {
        /* Into RGB once, here, however many times the frame is drawn. */
        const RGHandle packed =
            frame.graph.importTexture(m_texture.Get(), {queued.width / 2, queued.height, format},
                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "UYVY frame");
        const RGHandle converted =
            frame.graph.importTexture(m_converted.Get(), {queued.width, queued.height, kSdrFormat},
                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "UYVY frame converted");
        DrawConstants k{};
        k.row0[0] = 2.0f; k.row0[2] = -1.0f;
        k.row1[1] = -2.0f; k.row1[2] = 1.0f;
        k.uvRect[2] = 1.0f; k.uvRect[3] = 1.0f;
        k.params[0] = 1.0f;
        k.color[0] = queued.bt601 ? 1.0f : 0.0f;
        const CompositorPipelines &pipelines = frame.pipelines;
        const std::uint32_t width = queued.width, height = queued.height;
        frame.graph.addPass("UYVY convert", [packed, converted, k, width, height, &pipelines](PassContext &pass) {
            ID3D12GraphicsCommandList *list = pass.list();
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(converted);
            list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            const D3D12_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
            const D3D12_RECT scissor{0, 0, LONG(width), LONG(height)};
            list->RSSetViewports(1, &viewport);
            list->RSSetScissorRects(1, &scissor);
            list->SetGraphicsRootSignature(pipelines.rootSignature());
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            list->SetPipelineState(pipelines.get(Pipeline::ConvertUyvy));
            ID3D12Resource *source = pass.resource(packed);
            list->SetGraphicsRootDescriptorTable(
                CompositorPipelines::kTextureTableParameter,
                pass.srvTable({{source, DXGI_FORMAT_R8G8B8A8_UNORM, 0}, {source, DXGI_FORMAT_R8G8B8A8_UNORM, 0}}));
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(DrawConstants) / 4,
                                                &k, 0);
            list->DrawInstanced(4, 1, 0, 0);
        }).read(packed).write(converted);
        /* Kept even when nothing draws the source this frame: the picture is
         * converted only once. Draws this frame use the same handle, which
         * the graph knows to be written. */
        frame.graph.markOutput(converted);
        m_convertedHandle = converted;
        m_convertedFrame = frame.frameFenceValue;
    }
    return true;
}

} // namespace flux::broadcaster::engine
