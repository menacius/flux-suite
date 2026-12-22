#include "queued-video-source.h"

#include "../media/media-clock.h"

#include <algorithm>
#include <cstring>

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
    return frame.format == QueuedFrame::Format::Nv12 ? std::size_t(frame.width) * frame.height * 3 / 2
                                                     : std::size_t(frame.width) * frame.height * 4;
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

void QueuedVideoSource::submitFrame(QueuedFrame frame)
{
    if (frame.width == 0 || frame.height == 0 || (!frame.gpu && frame.data.size() < frame_bytes(frame)))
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
        {
            std::lock_guard lock(m_mutex);
            if (m_clearPicture) {
                m_clearPicture = false;
                m_havePicture = false;
                clear = true;
            }
            while (!m_queue.empty() && m_queue.front().time <= frame.timeSeconds) {
                if (found)
                    recycleLocked(std::move(due.data));
                due = std::move(m_queue.front());
                m_queue.pop_front();
                found = true;
            }
        }
        if (clear)
            dropGpuPicture(frame.frameFenceValue);
        if (found && due.gpu) {
            /* On the GPU already: the queue waits there for the producer's
             * copy, once. */
            dropGpuPicture(frame.frameFenceValue);
            m_gpu = std::move(due.gpu);
            frame.context.queue()->Wait(m_gpu->ready.Get(), m_gpu->readyValue);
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
        return true;
    }
    if (!m_havePicture || !m_texture)
        return false;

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
    return true;
}

bool QueuedVideoSource::upload(SourceFrameContext &frame, const QueuedFrame &queued)
{
    ID3D12Device *device = frame.context.device();
    const bool nv12 = queued.format == QueuedFrame::Format::Nv12;
    const DXGI_FORMAT format = nv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
    if (!m_texture || m_format != queued.format || m_textureWidth != queued.width ||
        m_textureHeight != queued.height) {
        if (m_texture)
            m_retired.emplace_back(m_texture, frame.frameFenceValue);
        m_texture = create_texture_2d(device, queued.width, queued.height, format, D3D12_RESOURCE_FLAG_NONE,
                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, L"Flux Broadcaster queued frame");
        if (!m_texture)
            return false;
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
    const std::size_t rowBytes = nv12 ? queued.width : std::size_t(queued.width) * 4;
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
    return true;
}

} // namespace flux::broadcaster::engine
