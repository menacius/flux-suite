#include "media-source.h"
#include "../media/time-stretch.h"

#include <emmintrin.h>
#include <utility>
#include <functional>
#include <deque>

#include "../d3d12/d3d11-bridge.h"
#include "../media/media-clock.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace flux::broadcaster::engine {

namespace {

/* Files start this long after they open or are sought, so the first
 * pictures are decoded in time. */
constexpr double kPreroll = 0.1;
/* Files are decoded at most this far ahead of the clock. */
constexpr double kLead = 0.25;
/* A file's sound is decoded this far ahead of the clock, past the pictures'
 * packets kept aside: a picture that takes long to read back never leaves a
 * hole in the sound. */
constexpr double kAudioAhead = 0.7;
constexpr std::size_t kMaxPicturePackets = 240;
/* While a file waits to be started its clock stands this far ahead of now,
 * so nothing decoded for it is due. */
constexpr double kWaitAhead = 1e6;
/* Files larger than this, or than a quarter of the memory free, are read
 * from the disk as they play. */
constexpr std::uint64_t kMaxInMemory = 4ull << 30;

AVPixelFormat pick_format(AVCodecContext *, const AVPixelFormat *formats)
{
    for (const AVPixelFormat *p = formats; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == AV_PIX_FMT_D3D11)
            return *p;
    for (const AVPixelFormat *p = formats; *p != AV_PIX_FMT_NONE; ++p) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(*p);
        if (desc && !(desc->flags & AV_PIX_FMT_FLAG_HWACCEL))
            return *p;
    }
    return formats[0];
}

int sws_space(AVColorSpace space, int height)
{
    switch (space) {
    case AVCOL_SPC_BT709: return SWS_CS_ITU709;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
    case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
    case AVCOL_SPC_UNSPECIFIED: return height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    default: return SWS_CS_ITU601;
    }
}

std::string error_text(int error)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(error, text, sizeof text);
    return text;
}

int interrupt(void *opaque)
{
    return static_cast<std::atomic<bool> *>(opaque)->load() ? 1 : 0;
}

} // namespace

/* A file's bytes in memory. A thread reads it from start to end; FFmpeg gets
 * what is there from memory and the rest straight from the file, so playing
 * does not wait for it. */
class MediaSource::FileInMemory {
public:
    /* Null when it cannot be opened or is too large. */
    static std::shared_ptr<FileInMemory> open(const std::string &path)
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
        std::wstring wide(std::size_t(std::max(1, length)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), length);
        HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return nullptr;
        LARGE_INTEGER size{};
        MEMORYSTATUSEX memory{sizeof memory};
        GlobalMemoryStatusEx(&memory);
        void *data = nullptr;
        if (GetFileSizeEx(handle, &size) && size.QuadPart > 0 && std::uint64_t(size.QuadPart) <= kMaxInMemory &&
            std::uint64_t(size.QuadPart) <= memory.ullAvailPhys / 4)
            data = VirtualAlloc(nullptr, std::size_t(size.QuadPart), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!data) {
            CloseHandle(handle);
            return nullptr;
        }
        return std::shared_ptr<FileInMemory>(new FileInMemory(handle, static_cast<std::uint8_t *>(data), size.QuadPart));
    }

    ~FileInMemory()
    {
        m_stop = true;
        m_thread.join();
        VirtualFree(m_data, 0, MEM_RELEASE);
        CloseHandle(m_handle);
    }

    double loaded() const { return double(m_loaded.load()) / double(m_size); }

    /* One reader (an AVFormatContext) at a time. */
    AVIOContext *io()
    {
        m_position = 0;
        constexpr int kBuffer = 1 << 16;
        auto *buffer = static_cast<unsigned char *>(av_malloc(kBuffer));
        return buffer ? avio_alloc_context(buffer, kBuffer, 0, this, read, nullptr, seek) : nullptr;
    }

private:
    FileInMemory(HANDLE handle, std::uint8_t *data, std::int64_t size) : m_handle(handle), m_data(data), m_size(size)
    {
        m_thread = std::thread([this] { load(); });
    }

    /* Reads at a position of its own: both threads share the handle. */
    int readAt(std::int64_t at, std::uint8_t *out, int bytes) const
    {
        OVERLAPPED where{};
        where.Offset = DWORD(at);
        where.OffsetHigh = DWORD(at >> 32);
        DWORD got = 0;
        return ReadFile(m_handle, out, DWORD(bytes), &got, &where) ? int(got) : -1;
    }

    void load()
    {
        SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster media preload");
        constexpr std::int64_t kChunk = 1 << 20;
        std::int64_t at = 0;
        while (!m_stop && at < m_size) {
            const int got = readAt(at, m_data + at, int(std::min(kChunk, m_size - at)));
            if (got <= 0)
                return; /* the rest is read from the file */
            at += got;
            m_loaded.store(at, std::memory_order_release);
        }
    }

    static int read(void *opaque, std::uint8_t *out, int bytes)
    {
        auto *file = static_cast<FileInMemory *>(opaque);
        const std::int64_t left = file->m_size - file->m_position;
        if (left <= 0)
            return AVERROR_EOF;
        const std::int64_t ready = file->m_loaded.load(std::memory_order_acquire) - file->m_position;
        int count = int(std::min<std::int64_t>(bytes, left));
        if (ready > 0) {
            count = int(std::min<std::int64_t>(count, ready));
            std::memcpy(out, file->m_data + file->m_position, std::size_t(count));
        } else {
            count = file->readAt(file->m_position, out, count);
            if (count <= 0)
                return count == 0 ? AVERROR_EOF : AVERROR(EIO);
        }
        file->m_position += count;
        return count;
    }

    static std::int64_t seek(void *opaque, std::int64_t offset, int whence)
    {
        auto *file = static_cast<FileInMemory *>(opaque);
        switch (whence & ~AVSEEK_FORCE) {
        case AVSEEK_SIZE: return file->m_size;
        case SEEK_SET: break;
        case SEEK_CUR: offset += file->m_position; break;
        case SEEK_END: offset += file->m_size; break;
        default: return AVERROR(EINVAL);
        }
        if (offset < 0)
            return AVERROR(EINVAL);
        return file->m_position = offset;
    }

    HANDLE m_handle;
    std::uint8_t *m_data;
    const std::int64_t m_size;
    std::int64_t m_position = 0; /* the reader's */
    std::atomic<std::int64_t> m_loaded{0};
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};

struct MediaSource::Decoder {
    AVFormatContext *format = nullptr;
    AVIOContext *io = nullptr; /* of the file in memory */
    AVCodecContext *video = nullptr;
    AVCodecContext *audio = nullptr;
    int videoStream = -1, audioStream = -1;
    AVBufferRef *hw = nullptr;
    SwsContext *sws = nullptr;
    SwrContext *swr = nullptr;
    AVChannelLayout swrLayout{};
    int swrRate = 0, swrFormat = -1;
    double speed = 1.0; /* of the pass being played */
    bool keepPitch = true;
    media::TimeStretch stretch;
    double stretchTime = -1e300; /* of the next sample it gives; unset: -1e300 */
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    AVFrame *transfer = av_frame_alloc();
    std::atomic<bool> abort{false};

    ~Decoder()
    {
        close();
        av_packet_free(&packet);
        av_frame_free(&frame);
        av_frame_free(&transfer);
    }
    void close()
    {
        avcodec_free_context(&video);
        avcodec_free_context(&audio);
        avformat_close_input(&format);
        if (io)
            av_freep(&io->buffer);
        avio_context_free(&io);
        av_buffer_unref(&hw);
        sws_freeContext(sws);
        sws = nullptr;
        resetAudio();
        resetStretch();
        videoStream = audioStream = -1;
    }
    void resetAudio()
    {
        swr_free(&swr);
        av_channel_layout_uninit(&swrLayout);
        swrRate = 0;
        swrFormat = -1;
    }
    void resetStretch()
    {
        stretch.reset();
        stretchTime = -1e300;
    }
    /* A loop keeps the stretcher: its sound carries on over it. */
    void flush(bool loop = false)
    {
        if (!loop)
            resetStretch();
        if (video)
            avcodec_flush_buffers(video);
        if (audio)
            avcodec_flush_buffers(audio);
        resetAudio();
    }
};

namespace {
/* 10-bit 4:2:0 to the 8 bits the compositor reads: the high byte, rounded.
 * The general converter takes most of a 4K60 frame's time for this. */
void narrow_p010(const std::uint8_t *from, int stride, std::uint8_t *to, std::uint32_t width, std::uint32_t rows)
{
    const __m128i half = _mm_set1_epi16(128);
    for (std::uint32_t y = 0; y < rows; ++y, from += stride, to += width) {
        const auto *in = reinterpret_cast<const std::uint16_t *>(from);
        std::uint32_t x = 0;
        for (; x + 16 <= width; x += 16) {
            const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in + x));
            const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in + x + 8));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(to + x),
                             _mm_packus_epi16(_mm_srli_epi16(_mm_adds_epu16(a, half), 8),
                                              _mm_srli_epi16(_mm_adds_epu16(b, half), 8)));
        }
        for (; x < width; ++x)
            to[x] = std::uint8_t(std::min(255, (in[x] + 128) >> 8));
    }
}
} // namespace

bool MediaSource::isNetwork(const std::string &path)
{
    const auto scheme = path.find("://");
    return scheme != std::string::npos && scheme > 1 && path.compare(0, 7, "file://") != 0;
}

/* Decoded pictures copied on the GPU, from the decoder's texture into shared
 * textures the engine shows: a few are in use at a time (the one shown and
 * those queued ahead); more than the ring holds go the CPU way. */
struct MediaSource::GpuShare {
    struct Slot : GpuFrame {
        ComPtr<ID3D11Texture2D> d3d11;
    };

    explicit GpuShare(D3D12Context &context) : bridge(context, true), fence(bridge.createSharedFence()) {}

    /* The picture of decoded frame f (an NV12 texture of this device), or
     * null: none free, or it failed. */
    std::shared_ptr<GpuFrame> copy(const AVFrame *f, std::uint32_t width, std::uint32_t height)
    {
        auto *texture = reinterpret_cast<ID3D11Texture2D *>(f->data[0]);
        const UINT index = UINT(reinterpret_cast<intptr_t>(f->data[1]));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_NV12)
            return nullptr;
        if (width != slotWidth || height != slotHeight) {
            slots.clear(); /* those in use live on in their frames */
            slotWidth = width;
            slotHeight = height;
        }
        /* Free: held by nothing but the ring. */
        std::shared_ptr<Slot> slot;
        for (const auto &candidate : slots)
            if (candidate.use_count() == 1) {
                slot = candidate;
                break;
            }
        if (!slot) {
            const std::size_t frameBytes = std::size_t(width) * height * 3 / 2;
            const std::size_t limit = std::clamp<std::size_t>(kRingBytes / std::max<std::size_t>(1, frameBytes), 8, 32);
            if (slots.size() >= limit)
                return nullptr;
            D3D11Bridge::SharedTexture shared = bridge.createSharedTexture(
                width, height, DXGI_FORMAT_NV12, L"Flux Broadcaster media frame", D3D11_BIND_SHADER_RESOURCE);
            slot = std::make_shared<Slot>();
            slot->d3d11 = shared.d3d11;
            slot->texture = shared.d3d12;
            slot->width = width;
            slot->height = height;
            slot->ready = fence.d3d12;
            slots.push_back(slot);
        }

        const auto *frames = reinterpret_cast<const AVHWFramesContext *>(f->hw_frames_ctx->data);
        const auto *device = static_cast<const AVD3D11VADeviceContext *>(frames->device_ctx->hwctx);
        ID3D11DeviceContext4 *context = bridge.context();
        device->lock(device->lock_ctx);
        /* After the engine's last read of the slot. */
        bridge.waitForEngine(slot->readUntil.load());
        const D3D11_BOX box{0, 0, 0, width, height, 1};
        context->CopySubresourceRegion(slot->d3d11.Get(), 0, 0, 0, 0, texture, index, &box);
        slot->readyValue = ++value;
        context->Signal(fence.d3d11.Get(), slot->readyValue);
        context->Flush();
        device->unlock(device->lock_ctx);
        return slot;
    }

    static constexpr std::size_t kRingBytes = 256u << 20;
    D3D11Bridge bridge;
    D3D11Bridge::SharedFence fence;
    std::uint64_t value = 0;
    std::vector<std::shared_ptr<Slot>> slots;
    std::uint32_t slotWidth = 0, slotHeight = 0;
};

AVBufferRef *MediaSource::hardwareDevice()
{
    if (m_d3d12 && !m_share && !m_shareFailed) {
        try {
            m_share = std::make_unique<GpuShare>(*m_d3d12);
        } catch (const std::exception &e) {
            m_shareFailed = true;
            std::fprintf(stderr, "Flux Broadcaster: media decoding on the engine's GPU is not available: %s\n",
                         e.what());
        }
    }
    if (m_share) {
        AVBufferRef *ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (ref) {
            auto *device = static_cast<AVD3D11VADeviceContext *>(reinterpret_cast<AVHWDeviceContext *>(ref->data)->hwctx);
            device->device = m_share->bridge.device();
            device->device->AddRef(); /* FFmpeg releases it */
            if (av_hwdevice_ctx_init(ref) >= 0)
                return ref;
            av_buffer_unref(&ref);
        }
    }
    AVBufferRef *ref = nullptr;
    if (av_hwdevice_ctx_create(&ref, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0) < 0)
        return nullptr;
    return ref;
}

namespace {
/* What the settings play: the playlist, or the one file; sections put right. */
double speed_of(const MediaSettings &settings)
{
    return std::clamp(settings.speed, 0.1, 4.0);
}

std::vector<MediaItem> items_of(const MediaSettings &settings)
{
    std::vector<MediaItem> items = settings.playlist;
    if (items.empty())
        items.push_back({settings.path, settings.in, settings.out});
    for (MediaItem &item : items) {
        item.in = std::max(0.0, item.in);
        if (item.out <= item.in || MediaSource::isNetwork(item.path))
            item.out = 0;
        else
            item.out = std::max(item.out, item.in + 0.1); /* a few pictures at least */
        if (MediaSource::isNetwork(item.path))
            item.in = 0;
        else {
            item.in /= speed_of(settings);
            item.out /= speed_of(settings);
        }
    }
    return items;
}
} // namespace

MediaSource::MediaSource(MediaSettings settings, D3D12Context *gpu)
    : m_settings(std::move(settings)), m_network(false), m_items(items_of(m_settings)), m_d3d12(gpu)
{
    openItemLocked(0);
    m_network = isNetwork(m_playing.path);
    m_speed = m_network ? 1.0 : speed_of(m_settings);
    /* Not in the mixer until the file shows it has sound. */
    m_audio->setHasSound(false);
    setGpuName("the media file " + m_playing.path);
    m_subtitles.setSettings(m_settings.subtitles);
    m_thread = std::thread([this] { run(); });
}

MediaSource::~MediaSource()
{
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void MediaSource::setStatus(std::string status)
{
    std::lock_guard lock(m_mutex);
    m_status = std::move(status);
}

std::string MediaSource::status() const
{
    std::lock_guard lock(m_mutex);
    std::string text = m_info.empty() ? m_status : m_info;
    if (!m_info.empty() && m_status != "Playing")
        text += " · " + m_status;
    if (playlistLocked())
        text += " · " + (m_detached ? std::string("–") : std::to_string(m_item + 1)) + "/" + std::to_string(m_items.size());
    if (m_waiting)
        text += " · Ready";
    else if (m_paused)
        text += " · Paused";
    else if (m_ended)
        text += " · Ended";
    return text;
}

bool MediaSource::starting() const
{
    const State now = state();
    return (now.preloaded >= 0 && now.preloaded < 1) || (now.decoded >= 0 && now.decoded < 1);
}

void MediaSource::subtitleMediaLocked()
{
    m_subtitles.setMedia(isNetwork(m_playing.path) ? std::string() : m_playing.path, !playlistLocked(), m_fps);
}

/* The picture, with the subtitle of its moment over it: both into a picture
 * of the same size, in canvas units. */
bool MediaSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::erase_if(m_lineRetired,
                  [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });
    if (!QueuedVideoSource::addToGraph(frame, picture))
        return false;
    double place;
    {
        std::lock_guard lock(m_mutex);
        if (m_network)
            return true;
        place = m_still ? placeLocked() * m_speed : shownPlace();
    }
    if (m_composedFrame != frame.frameFenceValue) {
        const auto line = m_subtitles.at(place, picture.width, picture.height);
        if (!line)
            return true;
        ID3D12Device *device = frame.context.device();
        if (line != m_lineShown) {
            if (m_line)
                m_lineRetired.emplace_back(m_line, frame.frameFenceValue);
            m_lineShown.reset();
            m_line = create_texture_2d(device, line->width, line->height, DXGI_FORMAT_B8G8R8A8_UNORM,
                                       D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                                       L"Flux Broadcaster subtitle");
            if (!m_line)
                return true;
            const D3D12_RESOURCE_DESC desc = m_line->GetDesc();
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
            UINT64 total = 0;
            device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &total);
            auto staging = frame.context.allocateUpload(total);
            const std::size_t rowBytes = std::size_t(line->width) * 4;
            for (std::uint32_t row = 0; row < line->height; ++row)
                std::memcpy(static_cast<std::uint8_t *>(staging.cpu) + std::size_t(row) * layout.Footprint.RowPitch,
                            line->pixels.data() + std::size_t(row) * rowBytes, rowBytes);
            D3D12_TEXTURE_COPY_LOCATION to{};
            to.pResource = m_line.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION from{};
            from.pResource = staging.buffer;
            from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            from.PlacedFootprint = layout;
            from.PlacedFootprint.Offset += staging.offset;
            frame.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            const auto barrier = transition_barrier(m_line.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            frame.list->ResourceBarrier(1, &barrier);
            m_lineShown = line;
        }

        const RGHandle text = frame.graph.importTexture(
            m_line.Get(), {line->width, line->height, DXGI_FORMAT_B8G8R8A8_UNORM},
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Subtitle");
        const RGHandle composed =
            frame.graph.createTexture({picture.width, picture.height, kCanvasFormat}, "Subtitled picture");
        /* The unit quad over the whole target, then over the line's place. */
        DrawConstants whole{};
        whole.row0[0] = 2.0f;
        whole.row0[2] = -1.0f;
        whole.row1[1] = -2.0f;
        whole.row1[2] = 1.0f;
        whole.uvRect[2] = whole.uvRect[3] = 1.0f;
        whole.params[0] = 1.0f;
        DrawConstants over = whole;
        over.row0[0] = 2.0f * float(line->width) / float(picture.width);
        over.row0[2] = 2.0f * float(line->x) / float(picture.width) - 1.0f;
        over.row1[1] = -2.0f * float(line->height) / float(picture.height);
        over.row1[2] = 1.0f - 2.0f * float(line->y) / float(picture.height);
        whole.color[0] = picture.scale;
        whole.color[2] = picture.layout == PixelLayout::Nv12 ? float(picture.yuv) : picture.peak;

        const SourcePicture base = picture;
        const CompositorPipelines &pipelines = frame.pipelines;
        frame.graph
            .addPass("Subtitle",
                     [base, text, composed, whole, over, &pipelines](PassContext &pass) {
                         ID3D12GraphicsCommandList *list = pass.list();
                         const RGTextureDesc &size = pass.desc(composed);
                         const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(composed);
                         list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                         const D3D12_VIEWPORT viewport{0, 0, float(size.width), float(size.height), 0, 1};
                         const D3D12_RECT scissor{0, 0, LONG(size.width), LONG(size.height)};
                         list->RSSetViewports(1, &viewport);
                         list->RSSetScissorRects(1, &scissor);
                         list->SetGraphicsRootSignature(pipelines.rootSignature());
                         list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
                         const auto draw = [&](Pipeline pipeline, const std::vector<SrvRequest> &srvs,
                                               const DrawConstants &k) {
                             list->SetPipelineState(pipelines.get(pipeline));
                             list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                                                  pass.srvTable(srvs));
                             list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                                 sizeof(DrawConstants) / 4, &k, 0);
                             list->DrawInstanced(4, 1, 0, 0);
                         };
                         ID3D12Resource *video = pass.resource(base.texture);
                         if (base.layout == PixelLayout::Linear)
                             draw(Pipeline::Copy, {{video, base.format, 0}, {video, base.format, 0}}, whole);
                         else if (base.layout == PixelLayout::Nv12)
                             draw(Pipeline::DecodeNv12,
                                  {{video, DXGI_FORMAT_R8_UNORM, 0}, {video, DXGI_FORMAT_R8G8_UNORM, 1}}, whole);
                         else
                             draw(base.layout == PixelLayout::Rgbx ? Pipeline::DecodeRgbx : Pipeline::DecodeRgba,
                                  {{video, base.format, 0}, {video, base.format, 0}}, whole);
                         ID3D12Resource *line = pass.resource(text);
                         draw(Pipeline::LayerRgbaPremultiplied,
                              {{line, DXGI_FORMAT_B8G8R8A8_UNORM, 0}, {line, DXGI_FORMAT_B8G8R8A8_UNORM, 0}}, over);
                     })
            .read(picture.texture)
            .read(text)
            .write(composed);
        m_composed = composed;
        m_composedFrame = frame.frameFenceValue;
    }
    picture.texture = m_composed;
    picture.layout = PixelLayout::Linear;
    picture.format = kCanvasFormat;
    picture.scale = 1.0f;
    picture.yuv = 0;
    return true;
}

MediaSource::State MediaSource::state() const
{
    std::lock_guard lock(m_mutex);
    State s;
    s.in = m_playing.in * m_speed;
    s.fileDuration = m_duration * m_speed;
    s.duration = std::max(0.0, endLocked() - m_playing.in);
    s.waiting = m_waiting;
    s.preloaded = m_memory ? m_memory->loaded() : -1.0;
    s.decoded = m_decodedShare;
    s.paused = pausedLocked() || m_waiting;
    s.ended = m_ended;
    s.live = m_network;
    if (playlistLocked()) {
        s.index = m_detached ? -1 : m_item;
        s.count = int(m_items.size());
    }
    s.hasVideo = m_hasVideo;
    s.hasAudio = m_hasAudio;
    s.fileVideo = m_fileVideo;
    s.fileAudio = m_fileAudio;
    s.position = m_waiting && !m_looking ? 0.0 : std::max(0.0, placeLocked() - m_playing.in);
    if (s.duration > 0)
        s.position = std::min(s.position, s.duration);
    s.position *= m_speed;
    s.duration *= m_speed;
    return s;
}

double MediaSource::placeLocked() const
{
    if (m_waiting)
        return m_waitClock - m_base;
    if (m_paused)
        return m_pausedPosition;
    if (m_pauseAt > 0)
        return m_pauseAtPosition;
    if (m_ended)
        return endLocked();
    return std::max(0.0, media::now_seconds() - m_base);
}

double MediaSource::endLocked() const
{
    if (m_playing.out <= 0)
        return m_duration;
    return m_duration > 0 ? std::min(m_playing.out, m_duration) : m_playing.out;
}

void MediaSource::openItemLocked(int index)
{
    m_item = std::clamp(index, 0, int(m_items.size()) - 1);
    m_detached = false;
    m_playing = m_items[std::size_t(m_item)];
}

void MediaSource::takeSectionLocked()
{
    if (!m_detached && m_items[std::size_t(m_item)].path == m_playing.path)
        m_playing = m_items[std::size_t(m_item)];
    /* The file is another now, shorter than where its section starts. */
    if (m_duration > 0 && m_playing.in > m_duration - 0.1)
        m_playing.in = m_playing.out = 0;
}

void MediaSource::changeItemsLocked(std::vector<MediaItem> items)
{
    const MediaItem before = m_detached ? m_playing : m_items[std::size_t(m_item)];
    const std::vector<MediaItem> old = std::exchange(m_items, std::move(items));
    m_history.clear();
    /* What plays, wherever it is now: the same section of the same file, else
     * the file with a section that was not in the list (its section was
     * changed), nearest to where it was. */
    const auto find = [&](bool section) {
        int best = -1;
        for (int i = 0; i < int(m_items.size()); ++i) {
            const MediaItem &item = m_items[std::size_t(i)];
            if ((section ? item == before
                         : item.path == before.path && std::find(old.begin(), old.end(), item) == old.end()) &&
                (best < 0 || std::abs(i - m_item) < std::abs(best - m_item)))
                best = i;
        }
        return best;
    };
    int at = find(true);
    if (at < 0)
        at = find(false);
    if (at < 0) {
        /* Taken off the list. On air it plays out, and then comes the item
         * that is in its place now; off air that one opens at once. */
        m_detached = true;
        if (!m_onAir) {
            m_target = m_item < int(m_items.size()) ? m_item : 0;
            m_command = Command::Item;
        }
        return;
    }
    m_item = at;
    m_detached = false;
    const MediaItem &now = m_items[std::size_t(at)];
    if (now == m_playing)
        return;
    if (m_waiting) {
        m_playing = now;
        if (!m_looking) {
            m_waitAt = 0;
            m_command = Command::Wait;
        }
        return;
    }
    const double place = placeLocked();
    /* Sound and pictures up to a second ahead may be handed over already. */
    const double margin = pausedLocked() ? 0.0 : 1.0;
    if (m_ended || (place >= now.in - 0.01 && (now.out <= 0 || place <= now.out - margin))) {
        m_playing = now;
    } else if (!m_onAir) {
        m_playing = now;
        m_keepPaused = pausedLocked();
        m_command = Command::Restart;
    } /* else this pass plays on as it was; the next one takes it */
}

double MediaSource::clockLocked() const
{
    return m_waiting ? m_waitClock : media::now_seconds();
}

void MediaSource::waitLocked()
{
    m_waiting = true;
    m_waitClock = media::now_seconds() + kWaitAhead;
    m_base = m_waitClock;
}

void MediaSource::startLocked(double time)
{
    /* Normally the first pictures are there already and the first shows at
     * once; just opened or sought, they need a moment. */
    const double by = (queued() > 0 || !m_audio->empty() ? time : time + kPreroll) - m_waitClock;
    m_base += by;
    shiftFrames(by);
    m_audio->shift(by);
    m_waiting = false;
}

void MediaSource::setOnAir(OnAir state, double timeSeconds)
{
    {
        std::unique_lock lock(m_mutex);
        m_onAir = state != OnAir::Off;
        if (m_network)
            return;
        /* Once in the program it plays until the transition away is over. */
        bool on = state != OnAir::Off;
        if (m_settings.start == MediaStart::AfterTransition)
            on = state == OnAir::On;
        else if (m_settings.start == MediaStart::AtTransitionPoint)
            /* Once started it goes on, also if the T-bar is taken back. */
            on = state == OnAir::On || state == OnAir::PastPoint ||
                 (m_started && state == OnAir::Entering);
        /* The window is open: a file that waits for nothing else starts, also
         * outside the program (in it, below). */
        const bool opened = m_opensHeld && !sources_held();
        if (opened)
            m_opensHeld = false;
        if (on == m_started) {
            if (!opened || on || m_settings.start != MediaStart::Always || !m_waiting)
                return;
            if (m_command == Command::Wait)
                m_command = Command::Restart;
            else
                startLocked(timeSeconds - 0.002);
            lock.unlock();
            m_wake.notify_all();
            return;
        }
        m_started = on;
        if (on) {
            m_keepPaused = false;
            if (m_held)
                m_pauseAt = -1; /* sought while held: it goes on from there */
            if (m_looking) {
                m_looking = m_held = false;
                m_command = Command::Restart;
            } else if (m_waiting && m_command == Command::Wait)
                m_command = Command::Restart; /* on its way to a new start */
            else if (m_waiting)
                /* A little before the frame's time, so that pictures at the
                 * canvas's own rate fall clearly inside their frames. */
                startLocked(timeSeconds - 0.002);
            else if (m_held && m_paused)
                m_command = Command::Play;
            else if (m_held)
                m_command = Command::None; /* not paused yet: just go on */
            else if (m_settings.restartOnActive)
                m_command = Command::Restart;
            m_held = false;
        } else if (m_settings.start != MediaStart::Always) {
            if (m_settings.restartOnActive) {
                m_held = false;
                m_waitAt = 0;
                m_command = Command::Wait;
            } else if (!pausedLocked() && !m_ended && !m_waiting) {
                m_command = Command::Pause;
                m_held = true;
            }
        }
    }
    m_wake.notify_all();
}

void MediaSource::setInUse(bool inUse)
{
    {
        std::lock_guard lock(m_mutex);
        if (inUse == m_inUse)
            return;
        m_inUse = inUse;
        if (closedLocked())
            m_command = Command::Close;
    }
    m_wake.notify_all();
}

void MediaSource::apply(const MediaSettings &settings)
{
    {
        std::lock_guard lock(m_mutex);
        const bool reload = settings.hardware != m_settings.hardware || settings.preload != m_settings.preload ||
                            settings.decodeToMemory != m_settings.decodeToMemory;
        const bool startNow = settings.start == MediaStart::Always && m_waiting && !m_opensHeld;
        m_settings.loop = settings.loop;
        m_settings.hardware = settings.hardware;
        m_settings.preload = settings.preload;
        m_settings.decodeToMemory = settings.decodeToMemory;
        m_settings.restartOnActive = settings.restartOnActive;
        m_settings.closeWhenInactive = settings.closeWhenInactive;
        m_settings.start = settings.start;
        m_settings.bufferSeconds = settings.bufferSeconds;
        m_settings.playlistMode = settings.playlistMode;
        m_settings.subtitles = settings.subtitles;
        m_settings.frameBlend = settings.frameBlend;
        bool faster = false;
        if (!m_network && (speed_of(settings) != m_speed || settings.keepPitch != m_settings.keepPitch)) {
            changeSpeedLocked(settings);
            faster = true;
        }
        m_settings.speed = settings.speed;
        m_settings.keepPitch = settings.keepPitch;
        m_subtitles.setSettings(settings.subtitles);
        if (std::vector<MediaItem> items = items_of(settings); items != m_items)
            changeItemsLocked(std::move(items));
        subtitleMediaLocked();
        if (startNow && m_command == Command::Wait)
            m_command = Command::Restart;
        else if (startNow)
            startLocked(media::now_seconds());
        if (closedLocked())
            m_command = Command::Close;
        else if (reload || (faster && m_command == Command::None))
            m_command = Command::Reload;
        blendLocked();
    }
    m_wake.notify_all();
}

/* The same place in the file at another speed: every time in played seconds
 * changes with it, and what was decoded ahead is dropped. */
void MediaSource::changeSpeedLocked(const MediaSettings &settings)
{
    const double speed = speed_of(settings);
    const double scale = m_speed / speed;
    const double clock = clockLocked();
    m_base = clock - (clock - m_base) * scale;
    for (double *time : {&m_duration, &m_startPts, &m_playing.in, &m_playing.out, &m_waitAt, &m_seekTo,
                         &m_pausedPosition, &m_pauseAtPosition, &m_audioEnd})
        *time *= scale;
    for (MediaItem &item : m_items) {
        item.in *= scale;
        item.out *= scale;
    }
    /* The same numbers as items_of() gives, so the list is seen as it was. */
    MediaSettings before = m_settings;
    before.speed = speed;
    if (std::vector<MediaItem> exact = items_of(before); exact.size() == m_items.size()) {
        m_items = std::move(exact);
        if (!m_detached && m_item < int(m_items.size()) && m_items[std::size_t(m_item)].path == m_playing.path)
            m_playing = m_items[std::size_t(m_item)];
    }
    m_speed = speed;
    m_speedChanged = true;
    clearFrames();
    m_audio->clear();
}

void MediaSource::blendLocked()
{
    setBlend(m_network ? FrameBlend::Off : m_settings.frameBlend, m_fps > 0 ? 1.0 / (m_fps * m_speed) : 0.0);
}

void MediaSource::play()
{
    {
        std::lock_guard lock(m_mutex);
        m_keepPaused = false;
        /* Just sought: it plays already, and now goes on. */
        m_pauseAt = -1;
        /* A seek or restart not taken up yet: it plays from there, and is
         * not to be replaced by going on from the old place. */
        if (m_command == Command::Seek || m_command == Command::Restart)
            return;
        if (m_command == Command::Wait) /* on its way to stand somewhere */
            m_command = m_looking ? Command::Seek : Command::Restart;
        else if (m_waiting)
            startLocked(media::now_seconds());
        else if (m_paused)
            m_command = Command::Play;
        else if (m_ended && playlistLocked() && m_settings.playlistMode == PlaylistMode::Once) {
            /* The playlist played out: again from its first item. */
            m_target = 0;
            m_command = Command::Item;
        } else if (m_ended)
            m_command = Command::Restart;
        else
            return;
    }
    m_wake.notify_all();
}

int MediaSource::nextItemLocked()
{
    const int count = int(m_items.size());
    if (m_detached)
        return m_item < count ? m_item : count > 1 && m_settings.playlistMode == PlaylistMode::Once ? -1 : 0;
    if (count < 2)
        return -1;
    switch (m_settings.playlistMode) {
    case PlaylistMode::RepeatOne:
        return m_item;
    case PlaylistMode::Once:
        return m_item + 1 < count ? m_item + 1 : -1;
    case PlaylistMode::Manual:
        return -1;
    case PlaylistMode::Shuffle: {
        static std::mt19937 random{std::random_device{}()};
        const int pick = int(random() % unsigned(count - 1));
        return pick >= m_item ? pick + 1 : pick; /* any but the one playing */
    }
    case PlaylistMode::Loop:
        break;
    }
    return (m_item + 1) % count;
}

int MediaSource::previousItemLocked()
{
    const int count = int(m_items.size());
    if (count < 2)
        return m_detached ? 0 : -1;
    if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_history.empty()) {
        const int back = m_history.back();
        m_history.pop_back();
        return back;
    }
    return (m_item + count - 1) % count;
}

void MediaSource::next()
{
    {
        std::lock_guard lock(m_mutex);
        /* Asked for, it is the next one also while an item repeats or waits
         * for the user. */
        const bool manual = m_settings.playlistMode == PlaylistMode::Manual;
        const bool stays = manual || m_settings.playlistMode == PlaylistMode::RepeatOne;
        const int item = stays && playlistLocked() && !m_detached ? (m_item + 1) % int(m_items.size())
                         : manual && m_detached ? (m_item < int(m_items.size()) ? m_item : 0)
                                                : nextItemLocked();
        if (item < 0)
            return;
        if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_detached)
            m_history.push_back(m_item);
        m_target = item;
        m_command = Command::Item;
    }
    m_wake.notify_all();
}

void MediaSource::previous()
{
    {
        std::lock_guard lock(m_mutex);
        const int item = previousItemLocked();
        if (item < 0)
            return;
        m_target = item;
        m_command = Command::Item;
    }
    m_wake.notify_all();
}

void MediaSource::select(int index)
{
    {
        std::lock_guard lock(m_mutex);
        if (!playlistLocked() || index < 0 || index >= int(m_items.size()))
            return;
        if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_detached)
            m_history.push_back(m_item);
        m_target = index;
        m_command = Command::Item;
    }
    m_wake.notify_all();
}

void MediaSource::pause()
{
    {
        std::lock_guard lock(m_mutex);
        if (m_network || m_paused || m_ended || m_waiting)
            return;
        m_command = Command::Pause;
    }
    m_wake.notify_all();
}

void MediaSource::restart(bool keepPaused)
{
    {
        std::lock_guard lock(m_mutex);
        m_keepPaused = keepPaused && pausedLocked() && !m_network;
        m_command = Command::Restart;
    }
    m_wake.notify_all();
}

void MediaSource::seek(double seconds, bool keepPaused)
{
    {
        std::lock_guard lock(m_mutex);
        if (m_network)
            return;
        m_keepPaused = keepPaused && pausedLocked();
        m_looking = false;
        m_command = Command::Seek;
        m_seekTo = m_playing.in + std::max(0.0, seconds) / m_speed;
    }
    m_wake.notify_all();
}

/* decodeToMemory: the file's frames in the order they are handed over
 * (each sound a little ahead of the pictures, as when read live). Pictures
 * are kept as the compositor reads them: NV12 BT.709 limited range, or BGRA
 * when they have alpha. */
struct MediaSource::Decoded {
    struct Entry {
        bool video = false;
        double pts = 0, length = 0;
        AVFrame *frame = nullptr;
    };
    std::vector<Entry> entries;
    std::size_t bytes = 0;

    Decoded() = default;
    Decoded(const Decoded &) = delete;
    Decoded &operator=(const Decoded &) = delete;
    ~Decoded()
    {
        for (Entry &entry : entries)
            av_frame_free(&entry.frame);
    }
};

bool MediaSource::decodeAll(Decoder &d, Decoded &out)
{
    MEMORYSTATUSEX memory{sizeof memory};
    GlobalMemoryStatusEx(&memory);
    const std::uint64_t budget = memory.ullAvailPhys / 2;
    AVStream *videoStream = d.videoStream >= 0 ? d.format->streams[d.videoStream] : nullptr;
    AVStream *audioStream = d.audioStream >= 0 ? d.format->streams[d.audioStream] : nullptr;
    AVFrame *transfer = av_frame_alloc();
    SwsContext *sws = nullptr;
    double lastVideo = -1e300, lastAudioEnd = -1e300;
    bool ok = true;
    const auto interrupted = [this] {
        std::lock_guard lock(m_mutex);
        return m_stop.load() || closedLocked() || m_command == Command::Reload || m_command == Command::Item ||
               m_command == Command::Close;
    };
    /* One decoded frame into the list. */
    const auto keep = [&](AVFrame *f, AVStream *stream, bool video) {
        const double tb = av_q2d(stream->time_base);
        const std::int64_t ts = f->best_effort_timestamp;
        Decoded::Entry entry;
        entry.video = video;
        if (video) {
            const double fps = av_q2d(stream->avg_frame_rate);
            entry.length = f->duration > 0 ? double(f->duration) * tb : fps > 0 ? 1.0 / fps : 1.0 / 30.0;
            entry.pts = ts != AV_NOPTS_VALUE ? double(ts) * tb : lastVideo + entry.length;
            lastVideo = entry.pts;
            AVFrame *src = f;
            if (f->format == AV_PIX_FMT_D3D11) {
                av_frame_unref(transfer);
                if (av_hwframe_transfer_data(transfer, f, 0) < 0)
                    return true;
                src = transfer;
            }
            const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(src->format));
            const bool alpha = desc && (desc->flags & AV_PIX_FMT_FLAG_ALPHA);
            const int w = src->width & ~1, h = src->height & ~1;
            if (w <= 0 || h <= 0)
                return true;
            AVFrame *picture = av_frame_alloc();
            picture->format = alpha ? AV_PIX_FMT_BGRA : AV_PIX_FMT_NV12;
            picture->width = w;
            picture->height = h;
            picture->colorspace = AVCOL_SPC_BT709;
            picture->color_range = AVCOL_RANGE_MPEG;
            if (av_frame_get_buffer(picture, 0) < 0) {
                av_frame_free(&picture);
                return false;
            }
            const int space = sws_space(f->colorspace, src->height);
            const bool full = f->color_range == AVCOL_RANGE_JPEG;
            sws = sws_getCachedContext(sws, src->width, src->height, AVPixelFormat(src->format), w, h,
                                       AVPixelFormat(picture->format), SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws) {
                av_frame_free(&picture);
                return true;
            }
            sws_setColorspaceDetails(sws, sws_getCoefficients(space), full ? 1 : 0, sws_getCoefficients(SWS_CS_ITU709),
                                     alpha ? 1 : 0, 0, 1 << 16, 1 << 16);
            sws_scale(sws, src->data, src->linesize, 0, src->height, picture->data, picture->linesize);
            entry.frame = picture;
            out.bytes += std::size_t(w) * h * (alpha ? 4 : 3) / (alpha ? 1 : 2);
        } else {
            entry.length = f->sample_rate > 0 ? double(f->nb_samples) / f->sample_rate : 0.0;
            entry.pts = ts != AV_NOPTS_VALUE ? double(ts) * tb : lastAudioEnd;
            lastAudioEnd = entry.pts + entry.length;
            entry.frame = av_frame_clone(f);
            if (!entry.frame)
                return false;
            out.bytes += std::size_t(f->nb_samples) * std::size_t(std::max(1, f->ch_layout.nb_channels)) * 4;
        }
        out.entries.push_back(entry);
        return out.bytes <= budget;
    };
    const auto drain = [&](AVCodecContext *ctx, AVStream *stream, bool video) {
        while (ok && avcodec_receive_frame(ctx, d.frame) >= 0) {
            ok = keep(d.frame, stream, video);
            av_frame_unref(d.frame);
        }
    };
    const auto send = [&](AVCodecContext *ctx, AVStream *stream, bool video, const AVPacket *packet) {
        if (avcodec_send_packet(ctx, packet) == AVERROR(EAGAIN)) {
            drain(ctx, stream, video);
            avcodec_send_packet(ctx, packet);
        }
        drain(ctx, stream, video);
    };
    double duration;
    {
        std::lock_guard lock(m_mutex);
        duration = m_duration;
        m_decodedShare = 0;
        m_status = "Preloading video to RAM";
    }
    while (ok) {
        if (interrupted()) {
            ok = false;
            break;
        }
        const int read = av_read_frame(d.format, d.packet);
        if (read < 0) {
            for (auto [ctx, stream, video] : {std::tuple{d.video, videoStream, true}, std::tuple{d.audio, audioStream, false}})
                if (ctx)
                    send(ctx, stream, video, nullptr);
            break;
        }
        if (d.packet->stream_index == d.videoStream && d.video)
            send(d.video, videoStream, true, d.packet);
        else if (d.packet->stream_index == d.audioStream && d.audio)
            send(d.audio, audioStream, false, d.packet);
        av_packet_unref(d.packet);
        if (duration > 0 && lastVideo > -1e299) {
            std::lock_guard lock(m_mutex);
            m_decodedShare = std::clamp((lastVideo / d.speed - m_startPts) / duration, 0.0, 0.99);
        }
    }
    av_packet_unref(d.packet);
    av_frame_free(&transfer);
    sws_freeContext(sws);
    if (!ok) {
        std::lock_guard lock(m_mutex);
        m_decodedShare = -1;
        if (!m_stop && out.bytes > budget)
            std::fprintf(stderr, "Flux Broadcaster: %s does not fit in memory decoded; it plays from the file\n",
                         m_playing.path.c_str());
        return false;
    }
    /* Each sound a little ahead of the pictures, as read live. */
    std::stable_sort(out.entries.begin(), out.entries.end(), [](const Decoded::Entry &a, const Decoded::Entry &b) {
        return a.pts - (a.video ? 0.0 : kAudioAhead) < b.pts - (b.video ? 0.0 : kAudioAhead);
    });
    std::lock_guard lock(m_mutex);
    m_decodedShare = 1;
    return true;
}

void MediaSource::hold(double seconds)
{
    {
        std::lock_guard lock(m_mutex);
        if (m_network || m_started)
            return;
        /* Waiting there: the picture at that place, and no further. */
        m_keepPaused = false;
        m_looking = true;
        m_waitAt = std::max(0.0, seconds) / m_speed;
        m_seekTo = m_playing.in + m_waitAt; /* for a play() that comes before it stands there */
        m_command = Command::Wait;
    }
    m_wake.notify_all();
}

void MediaSource::rest()
{
    {
        std::lock_guard lock(m_mutex);
        if (m_network || m_started || (m_waiting && !m_looking) || m_settings.start == MediaStart::Always)
            return;
        m_keepPaused = false;
        m_looking = false;
        m_waitAt = 0;
        m_command = Command::Wait;
    }
    m_wake.notify_all();
}

void MediaSource::run()
{
    while (!m_stop) {
        {
            std::unique_lock lock(m_mutex);
            if (closedLocked()) {
                /* No file, no memory, no picture until it is shown again. */
                m_memory.reset();
                m_decoded.reset();
                m_decodedShare = -1;
                m_info.clear();
                m_status = "Closed while inactive";
                m_resume = false;
                m_command = Command::None;
                m_paused = m_ended = m_waiting = m_held = false;
                m_pauseAt = -1;
                if (m_detached)
                    openItemLocked(m_item < int(m_items.size()) ? m_item : 0);
                lock.unlock();
                clearPicture();
                clearFrames();
                m_audio->clear();
                lock.lock();
                m_wake.wait(lock, [this] { return m_stop.load() || !closedLocked(); });
                if (m_stop)
                    break;
                m_command = Command::None;
            }
        }
        MediaSettings settings;
        bool resume;
        {
            std::lock_guard lock(m_mutex);
            settings = m_settings;
            m_advance = false;
            m_network = isNetwork(m_playing.path);
            /* A stream's stamps (whole milliseconds, a sender's clock)
             * jitter; a file's are exact. */
            setRegularize(m_network);
            if (m_network)
                describeLive(m_playing.path, 0, "the network or the sender");
            resume = m_resume;
            if (!settings.preload)
                m_memory.reset();
            /* Opened again (settings or another file): decoded again. */
            m_decoded.reset();
            m_decodedShare = settings.decodeToMemory && !m_network ? 0.0 : -1.0;
        }
        Decoder decoder;
        decoder.format = avformat_alloc_context();
        decoder.format->interrupt_callback = {interrupt, &decoder.abort};
        std::string error;
        AVDictionary *options = nullptr;
        if (m_network) {
            av_dict_set(&options, "rw_timeout", "5000000", 0);
            av_dict_set(&options, "timeout", "5000000", 0);
            if (m_playing.path.rfind("rtsp", 0) == 0)
                av_dict_set(&options, "rtsp_transport", "tcp", 0);
        }
        if (!resume)
            setStatus(m_network ? "Connecting" : "Opening");
        /* Stop while opening a network stream: the callback aborts it. */
        std::thread watchdog([this, &decoder] {
            std::unique_lock lock(m_mutex);
            while (!m_stop && !decoder.abort)
                m_wake.wait_for(lock, std::chrono::milliseconds(100));
            decoder.abort = true;
        });
        if (!m_network && settings.preload) {
            auto memory = FileInMemory::open(m_playing.path);
            {
                std::lock_guard lock(m_mutex);
                m_memory = memory;
            }
            if (memory) {
                decoder.io = memory->io();
                decoder.format->pb = decoder.io;
            }
        }
        int result = avformat_open_input(&decoder.format, m_playing.path.c_str(), nullptr, &options);
        av_dict_free(&options);
        if (result >= 0)
            result = avformat_find_stream_info(decoder.format, nullptr);
        if (result < 0) {
            error = m_playing.path.empty() ? "No file chosen" : error_text(result);
        } else {
            decoder.videoStream = av_find_best_stream(decoder.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
            decoder.audioStream = av_find_best_stream(decoder.format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
            if (decoder.videoStream < 0 && decoder.audioStream < 0)
                error = "No picture or sound";
            {
                std::lock_guard lock(m_mutex);
                m_fileVideo = decoder.videoStream >= 0;
                m_fileAudio = decoder.audioStream >= 0;
            }
            /* One of the two left out, when the file has both. */
            if (decoder.videoStream >= 0 && decoder.audioStream >= 0) {
                int &skipped = m_settings.skipVideo ? decoder.videoStream : decoder.audioStream;
                if (m_settings.skipVideo || m_settings.skipAudio) {
                    decoder.format->streams[skipped]->discard = AVDISCARD_ALL;
                    skipped = -1;
                }
            }
        }
        std::string info;
        /* The decoders: the picture on the GPU when it can be. */
        if (error.empty() && decoder.videoStream >= 0) {
            AVStream *stream = decoder.format->streams[decoder.videoStream];
            const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
            /* VP8 and VP9 with transparency (WebM stingers): only libvpx
             * decodes the alpha. */
            if (const AVDictionaryEntry *mode = av_dict_get(stream->metadata, "alpha_mode", nullptr, 0);
                mode && std::string(mode->value) == "1") {
                const AVCodec *vpx = avcodec_find_decoder_by_name(
                    stream->codecpar->codec_id == AV_CODEC_ID_VP8 ? "libvpx" : "libvpx-vp9");
                if (vpx) {
                    codec = vpx;
                    settings.hardware = false;
                }
            }
            for (int attempt = 0; codec && attempt < 2 && !decoder.video; ++attempt) {
                const bool hardware = attempt == 0 && settings.hardware;
                if (attempt == 0 && !settings.hardware)
                    continue;
                AVCodecContext *ctx = avcodec_alloc_context3(codec);
                avcodec_parameters_to_context(ctx, stream->codecpar);
                ctx->pkt_timebase = stream->time_base;
                if (hardware) {
                    decoder.hw = hardwareDevice();
                    if (!decoder.hw) {
                        avcodec_free_context(&ctx);
                        continue;
                    }
                    ctx->hw_device_ctx = av_buffer_ref(decoder.hw);
                    ctx->get_format = pick_format;
                } else {
                    ctx->thread_count = 0;
                }
                if (avcodec_open2(ctx, codec, nullptr) < 0) {
                    avcodec_free_context(&ctx);
                    av_buffer_unref(&decoder.hw);
                    continue;
                }
                decoder.video = ctx;
                char line[160];
                const double fps = av_q2d(stream->avg_frame_rate);
                char rate[32] = "";
                const bool cover = stream->disposition & AV_DISPOSITION_ATTACHED_PIC;
                if (fps > 0 && !cover)
                    std::snprintf(rate, sizeof rate, " · %.4g fps", fps);
                std::snprintf(line, sizeof line, "%d×%d%s · %s%s", ctx->width, ctx->height, rate, codec->name,
                              hardware && !cover ? " (GPU)" : "");
                info = line;
            }
            if (!decoder.video)
                decoder.videoStream = -1;
        }
        if (error.empty() && decoder.audioStream >= 0) {
            AVStream *stream = decoder.format->streams[decoder.audioStream];
            const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
            AVCodecContext *ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
            if (ctx) {
                avcodec_parameters_to_context(ctx, stream->codecpar);
                ctx->pkt_timebase = stream->time_base;
                if (avcodec_open2(ctx, codec, nullptr) < 0)
                    avcodec_free_context(&ctx);
            }
            decoder.audio = ctx;
            if (!ctx)
                decoder.audioStream = -1;
            else
                info += std::string(info.empty() ? "" : " · ") + codec->name;
        }
        if (error.empty() && !decoder.video && !decoder.audio)
            error = "No decoder for its picture or sound";

        if (error.empty()) {
            {
                std::lock_guard lock(m_mutex);
                m_info = info;
                m_fps = decoder.video ? av_q2d(decoder.format->streams[decoder.videoStream]->avg_frame_rate) : 0.0;
                m_audio->setHasSound(decoder.audio != nullptr);
                m_hasVideo = decoder.video != nullptr;
                m_hasAudio = decoder.audio != nullptr;
                decoder.speed = m_speed;
                decoder.keepPitch = m_settings.keepPitch;
                m_duration = !m_network && decoder.format->duration > 0
                                 ? double(decoder.format->duration) / AV_TIME_BASE / m_speed
                                 : 0.0;
                m_startPts = decoder.format->start_time != AV_NOPTS_VALUE
                                 ? double(decoder.format->start_time) / AV_TIME_BASE / m_speed
                                 : 0.0;
                m_still = !decoder.video || (decoder.format->streams[decoder.videoStream]->disposition &
                                             AV_DISPOSITION_ATTACHED_PIC);
                subtitleMediaLocked();
                blendLocked();
            }
            playOnce(decoder);
        } else {
            std::lock_guard lock(m_mutex);
            m_status = m_stop ? m_status : error;
            m_info.clear();
        }
        decoder.abort = true;
        m_wake.notify_all();
        watchdog.join();
        decoder.close();
        if (m_stop)
            break;
        /* Open again: a dropped stream at once, an unreadable file after a
         * while (it may be copied there later), or on restart. */
        std::unique_lock lock(m_mutex);
        if (closedLocked() || m_advance || (m_resume && error.empty()))
            continue;
        m_resume = false;
        /* A playlist item that cannot be opened: on to the next, after a moment. */
        const bool skip = !error.empty() && playlistLocked() && nextItemLocked() >= 0 &&
                          m_settings.playlistMode != PlaylistMode::RepeatOne;
        if (m_status == "Playing")
            m_status = m_network ? "Reconnecting" : "Opening";
        m_wake.wait_for(lock, std::chrono::seconds(skip ? 1 : m_network && error.empty() ? 1 : 3), [this] {
            return m_stop.load() || m_command == Command::Restart || m_command == Command::Item || closedLocked();
        });
        if (m_command == Command::Restart) {
            m_command = Command::None;
        } else if (m_command == Command::Item) {
            m_command = Command::None;
            openItemLocked(m_target);
        } else if (skip && !m_stop && !closedLocked()) {
            const int item = nextItemLocked();
            if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_detached)
                m_history.push_back(m_item);
            if (item >= 0) /* the list may be another by now */
                openItemLocked(item);
        }
    }
}

MediaFileInfo probe_media(const std::string &path)
{
    MediaFileInfo info;
    AVFormatContext *format = nullptr;
    if (avformat_open_input(&format, path.c_str(), nullptr, nullptr) < 0)
        return info;
    if (avformat_find_stream_info(format, nullptr) >= 0) {
        info.video = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0) >= 0;
        info.audio = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0) >= 0;
        info.opened = info.video || info.audio;
        if (format->duration != AV_NOPTS_VALUE && format->duration > 0)
            info.duration = double(format->duration) / AV_TIME_BASE;
    }
    avformat_close_input(&format);
    return info;
}

bool MediaSource::playOnce(Decoder &d)
{
    /* Preload Video to RAM: decoded once, then played from memory. */
    std::shared_ptr<Decoded> cached;
    std::size_t cacheIndex = 0;
    {
        bool decode;
        {
            std::lock_guard lock(m_mutex);
            decode = m_settings.decodeToMemory && !m_network && !playlistLocked();
            cached = decode ? m_decoded : nullptr;
        }
        if (decode && !cached) {
            auto decoded = std::make_shared<Decoded>();
            if (decodeAll(d, *decoded)) {
                cached = std::move(decoded);
                std::lock_guard lock(m_mutex);
                m_decoded = cached;
            } else {
                bool stop;
                {
                    std::lock_guard lock(m_mutex);
                    stop = m_stop || closedLocked() || m_command == Command::Reload || m_command == Command::Item ||
                           m_command == Command::Close;
                }
                if (stop)
                    return false;
                /* Too large: played from the file, from its start. */
                const std::int64_t start = std::int64_t(m_startPts * d.speed * AV_TIME_BASE);
                avformat_seek_file(d.format, -1, INT64_MIN, start, start, 0);
                d.flush();
            }
        }
    }
    const double startPts = m_startPts;
    double skipUntil = -1e300;
    /* Opened again: the sound handed over before plays on, and is not sent twice. */
    double skipAudio = -1e300;
    /* Where the stream ends: the picture's end when there is a picture (the
     * sound of AAC runs a little longer), else the sound's. */
    double endPts = startPts, endVideoPts = startPts;
    double lastVideo = -1e300, lastAudioEnd = -1e300;
    bool anchored = !m_network;
    bool resume = false;
    {
        std::lock_guard lock(m_mutex);
        resume = std::exchange(m_resume, false);
        /* Opened again where it was: its clock goes on as it is. */
        if (!resume) {
            takeSectionLocked();
            if (waitsLocked())
                waitLocked();
            else
                m_base = media::now_seconds() + kPreroll;
            m_paused = false;
            m_pauseAt = -1;
        }
        m_status = "Playing";
        m_ended = false;
    }
    /* Waiting: the first picture shows at once, and is also the first played. */
    bool showFirst = true;

    const auto setBase = [&](double base) {
        std::lock_guard lock(m_mutex);
        m_base = base;
    };
    const auto base = [&] {
        std::lock_guard lock(m_mutex);
        return m_base;
    };
    /* The cover of a sound file: one picture, whatever the time. The sound
     * sets the pace there. */
    const bool still =
        d.video && d.videoStream >= 0 && (d.format->streams[d.videoStream]->disposition & AV_DISPOSITION_ATTACHED_PIC);
    const bool moving = d.video && !still;
    /* A file with both: picture packets wait here while the sound is
     * decoded ahead of them. */
    const bool readsAhead = !cached && !m_network && moving && d.audio;
    std::deque<AVPacket *> pictures;
    const auto dropPictures = [&] {
        for (AVPacket *&packet : pictures)
            av_packet_free(&packet);
        pictures.clear();
    };
    struct Guard {
        std::function<void()> run;
        ~Guard() { run(); }
    } guard{dropPictures};
    bool atEnd = false;

    /* Where the section ends, a time stamp; and which streams have come to it
     * (in a pass that has begun to end it stays where it is). */
    double sectionEnd = 1e300;
    bool videoDone = false, audioDone = false, pastEnd = false;
    const auto newPass = [&] { videoDone = audioDone = pastEnd = false; };
    /* The first time stamp of the stream that sets the pace, seen when the
     * file was played from its start. */
    bool fromStart = !resume;
    double head = 1e300;

    /* A new place in the file: its first picture may take a moment to decode
     * (all since the key frame before it). Until it is there the sound is
     * held, and if it comes late the clock starts with it, so neither loses
     * its beginning. */
    const bool anchors = !cached && !m_network && moving;
    bool anchoring = anchors && !resume;
    struct HeldSound {
        std::vector<float> samples;
        std::uint32_t frames;
        double pts;
    };
    std::vector<HeldSound> held;
    double heldSeconds = 0;
    /* With m_mutex held. pts: of what is there first. */
    const auto anchorLocked = [&](double pts) {
        if (!anchoring)
            return;
        anchoring = false;
        const double late = media::now_seconds() + 0.02 - (m_base + std::max(pts, skipUntil) - startPts);
        if (late > 0 && !m_waiting) {
            m_base += late;
            if (m_pauseAt > 0)
                m_pauseAt += late;
        }
        for (const HeldSound &sound : held)
            m_audio->pushSamples(sound.samples.data(), sound.frames, m_base + sound.pts - startPts);
        held.clear();
        heldSeconds = 0;
    };

    /* Plays from a position, seconds from the start, or waits there; ByRule:
     * waits if the program has yet to start it. */
    enum class Then { Play, Wait, ByRule };
    const auto seekTo = [&](double to, Then then = Then::Play) {
        double position = to;
        double end;
        {
            std::lock_guard lock(m_mutex);
            end = endLocked();
        }
        if (end > 0)
            position = std::min(position, std::max(0.0, end - 0.05));
        position = std::max(0.0, position);
        const std::int64_t target = std::int64_t((startPts + position) * d.speed * AV_TIME_BASE);
        avformat_seek_file(d.format, -1, INT64_MIN, target, target, 0);
        d.flush();
        dropPictures();
        cacheIndex = 0; /* the frames before the place are skipped (skipUntil) */
        atEnd = false;
        clearFrames();
        m_audio->clear();
        skipUntil = startPts + position - 0.001;
        skipAudio = -1e300;
        lastVideo = lastAudioEnd = -1e300;
        showFirst = true;
        newPass();
        held.clear();
        heldSeconds = 0;
        anchoring = anchors;
        fromStart = position <= 0;
        std::lock_guard lock(m_mutex);
        const bool wait =
            then == Then::Wait || (then == Then::ByRule && waitsLocked());
        m_waiting = false;
        m_base = media::now_seconds() + kPreroll - position;
        if (wait) {
            waitLocked();
            /* The picture there, not the file's first, is the one that is due. */
            m_base -= position;
        }
        m_ended = false;
        m_paused = false;
        /* A restart or seek of a paused file leaves it paused, once the
         * picture of the new place has been shown. */
        m_pauseAt = m_keepPaused && !wait ? media::now_seconds() + kPreroll + 0.25 : -1;
        m_pauseAtPosition = position;
        m_keepPaused = false;
    };
    /* Waits until `lead` seconds before a time stamp plays; false when a
     * command or stop comes first. */
    const auto waitUntil = [&](double pts, double lead) {
        std::unique_lock lock(m_mutex);
        while (!m_stop) {
            if (m_command != Command::None)
                return false;
            const double left = m_base + pts - startPts - lead - clockLocked();
            if (left <= 0)
                return true;
            m_wake.wait_for(lock, std::chrono::duration<double>(std::min(left, 0.05)));
        }
        return false;
    };
    /* A stream's time stamp to the media clock; network streams anchor on
     * the first one and again when they fall behind or jump ahead. */
    const auto clockOf = [&](double pts) {
        const double now = media::now_seconds();
        if (m_network) {
            double t = base() + pts - startPts;
            if (!anchored || t < now - 0.3 || t > now + 3.0) {
                anchored = true;
                setBase(now + m_settings.bufferSeconds - (pts - startPts));
                t = now + m_settings.bufferSeconds;
            }
            return t;
        }
        return base() + pts - startPts;
    };

    /* A file's clock may be started at any moment: the time is taken, and the
     * picture or sound queued with it, in one go. */
    const auto fileTime = [&](double pts) { return m_base + pts - startPts; };

    /* Queues a picture; a file's time is taken here (see fileTime). */
    const auto submitPicture = [&](QueuedFrame q, double pts) {
        std::lock_guard lock(m_mutex);
        q.place = std::max(0.0, pts - startPts) * d.speed;
        if (!m_network) {
            anchorLocked(pts);
            q.time = fileTime(pts);
            if (m_waiting && showFirst) {
                QueuedFrame first = q;
                first.time = 0;
                submitFrame(std::move(first));
            }
            showFirst = false;
        }
        submitFrame(std::move(q));
    };

    const auto deliverVideo = [&](AVFrame *f, double time, double pts) {
        /* NV12 BT.709 limited range, what the compositor reads, decoded on
         * our device: copied on the GPU, no read-back. */
        if (f->format == AV_PIX_FMT_D3D11 && m_share && f->hw_frames_ctx) {
            const auto *frames = reinterpret_cast<const AVHWFramesContext *>(f->hw_frames_ctx->data);
            const auto *device = static_cast<const AVD3D11VADeviceContext *>(frames->device_ctx->hwctx);
            const std::uint32_t w = std::uint32_t(f->width) & ~1u, h = std::uint32_t(f->height) & ~1u;
            if (frames->sw_format == AV_PIX_FMT_NV12 && device->device == m_share->bridge.device() && w && h &&
                sws_space(f->colorspace, f->height) == SWS_CS_ITU709 && f->color_range != AVCOL_RANGE_JPEG) {
                std::shared_ptr<GpuFrame> gpu;
                try {
                    gpu = m_share->copy(f, w, h);
                } catch (const std::exception &e) {
                    std::fprintf(stderr, "Flux Broadcaster: media frame on the GPU failed: %s\n", e.what());
                }
                if (gpu) {
                    QueuedFrame q;
                    q.format = QueuedFrame::Format::Nv12;
                    q.width = w;
                    q.height = h;
                    q.time = time;
                    q.gpu = std::move(gpu);
                    submitPicture(std::move(q), pts);
                    return;
                }
            }
        }
        AVFrame *src = f;
        if (f->format == AV_PIX_FMT_D3D11) {
            /* Into the same memory every time: a new 4K buffer per picture
             * costs more than the copy. */
            const auto *frames = reinterpret_cast<const AVHWFramesContext *>(f->hw_frames_ctx->data);
            if (d.transfer->buf[0] && (d.transfer->width != f->width || d.transfer->height != f->height ||
                                       d.transfer->format != frames->sw_format))
                av_frame_unref(d.transfer);
            if (av_hwframe_transfer_data(d.transfer, f, 0) < 0)
                return;
            src = d.transfer;
        }
        const AVPixelFormat format = AVPixelFormat(src->format);
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(format);
        const bool alpha = desc && (desc->flags & AV_PIX_FMT_FLAG_ALPHA);
        const std::uint32_t w = std::uint32_t(src->width) & ~1u, h = std::uint32_t(src->height) & ~1u;
        if (w == 0 || h == 0)
            return;
        QueuedFrame q;
        q.format = alpha ? QueuedFrame::Format::Bgra : QueuedFrame::Format::Nv12;
        q.width = w;
        q.height = h;
        q.time = time;
        q.data = takeBuffer(alpha ? std::size_t(w) * h * 4 : std::size_t(w) * h * 3 / 2);
        /* The decoded frame has the colour; a read-back one has none. */
        const int space = sws_space(f->colorspace, src->height);
        const bool full = f->color_range == AVCOL_RANGE_JPEG;
        if (format == AV_PIX_FMT_BGRA && src->width == int(w) && src->height == int(h)) {
            /* Already what the compositor reads (a picture decoded into memory). */
            std::uint8_t *out = q.data.data();
            for (std::uint32_t y = 0; y < h; ++y, out += std::size_t(w) * 4)
                std::memcpy(out, src->data[0] + std::size_t(y) * src->linesize[0], std::size_t(w) * 4);
        } else if (!alpha && format == AV_PIX_FMT_NV12 && space == SWS_CS_ITU709 && !full) {
            /* Already what the compositor reads: copy the planes. */
            std::uint8_t *out = q.data.data();
            for (std::uint32_t y = 0; y < h; ++y, out += w)
                std::memcpy(out, src->data[0] + std::size_t(y) * src->linesize[0], w);
            for (std::uint32_t y = 0; y < h / 2; ++y, out += w)
                std::memcpy(out, src->data[1] + std::size_t(y) * src->linesize[1], w);
        } else if (!alpha && format == AV_PIX_FMT_P010 && space == SWS_CS_ITU709 && !full) {
            narrow_p010(src->data[0], src->linesize[0], q.data.data(), w, h);
            narrow_p010(src->data[1], src->linesize[1], q.data.data() + std::size_t(w) * h, w, h / 2);
        } else {
            const AVPixelFormat target = alpha ? AV_PIX_FMT_BGRA : AV_PIX_FMT_NV12;
            d.sws = sws_getCachedContext(d.sws, src->width, src->height, format, int(w), int(h), target,
                                         SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!d.sws)
                return;
            /* NV12 out is BT.709 limited range, as the compositor expects. */
            sws_setColorspaceDetails(d.sws, sws_getCoefficients(space), full ? 1 : 0,
                                     sws_getCoefficients(SWS_CS_ITU709), alpha ? 1 : 0, 0, 1 << 16, 1 << 16);
            std::uint8_t *planes[4] = {q.data.data(), alpha ? nullptr : q.data.data() + std::size_t(w) * h,
                                       nullptr, nullptr};
            int strides[4] = {alpha ? int(w) * 4 : int(w), alpha ? 0 : int(w), 0, 0};
            sws_scale(d.sws, src->data, src->linesize, 0, src->height, planes, strides);
        }
        submitPicture(std::move(q), pts);
    };

    /* A looping file with a picture ends where the picture ends: the sound
     * past it (AAC padding) would push the next pass's sound late. */
    double audioCut = 1e300;
    if (moving && d.videoStream >= 0) {
        const AVStream *vs = d.format->streams[d.videoStream];
        if (vs->duration > 0 && vs->duration != AV_NOPTS_VALUE)
            audioCut = double((vs->start_time != AV_NOPTS_VALUE ? vs->start_time : 0) + vs->duration) *
                       av_q2d(vs->time_base) / d.speed;
    }
    const auto deliverAudio = [&](AVFrame *f, double time, double pts) {
        const bool stretched = d.keepPitch && d.speed != 1.0;
        if (!d.swr || d.swrRate != f->sample_rate || d.swrFormat != f->format ||
            av_channel_layout_compare(&d.swrLayout, &f->ch_layout) != 0) {
            d.resetAudio();
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            /* Pitch not kept: read as faster or slower sound. */
            const int rate = stretched ? f->sample_rate : int(std::lround(f->sample_rate * d.speed));
            if (swr_alloc_set_opts2(&d.swr, &stereo, AV_SAMPLE_FMT_FLT, int(media::kAudioRate), &f->ch_layout,
                                    AVSampleFormat(f->format), rate, 0, nullptr) < 0 ||
                swr_init(d.swr) < 0) {
                swr_free(&d.swr);
                return;
            }
            av_channel_layout_copy(&d.swrLayout, &f->ch_layout);
            m_audio->setMonoSound(f->ch_layout.nb_channels == 1);
            d.swrRate = f->sample_rate;
            d.swrFormat = f->format;
        }
        double delay = double(swr_get_delay(d.swr, media::kAudioRate)) / media::kAudioRate;
        const int capacity = swr_get_out_samples(d.swr, f->nb_samples);
        if (capacity <= 0)
            return;
        std::vector<float> samples(std::size_t(capacity) * media::kAudioChannels);
        std::uint8_t *out[1] = {reinterpret_cast<std::uint8_t *>(samples.data())};
        int converted = swr_convert(d.swr, out, capacity, const_cast<const std::uint8_t **>(f->extended_data),
                                    f->nb_samples);
        if (converted <= 0)
            return;
        /* Stretched after trimming: until then a sample is 1 / speed of a
         * played one. */
        const double perSecond = media::kAudioRate * (stretched ? d.speed : 1.0);
        if (stretched)
            delay /= d.speed;
        std::lock_guard lock(m_mutex);
        const double cut =
            (std::min(sectionEnd, m_settings.loop ? audioCut : 1e300) - (pts - delay)) * perSecond;
        int keep = cut < double(converted) ? std::max(0, int(std::lround(cut))) : converted;
        if (keep <= 0)
            return;
        /* The part of a block before the place sought (a block of FLAC is a
         * tenth of a second). */
        const double early = (std::max(skipUntil + 0.001, skipAudio) - (pts - delay)) * perSecond;
        if (early >= 1.0) {
            const int skipped = early < double(keep) ? int(std::lround(early)) : keep;
            if (skipped >= keep)
                return;
            samples.erase(samples.begin(), samples.begin() + std::ptrdiff_t(skipped) * media::kAudioChannels);
            keep -= skipped;
            pts += double(skipped) / perSecond;
            if (m_network)
                time += double(skipped) / media::kAudioRate;
        }
        m_audioEnd = pts - delay + double(keep) / perSecond - startPts;
        if (stretched) {
            /* What comes out is later than what goes in: its own times, on
             * from the last ones unless the place jumped. */
            const double first = pts - delay - d.stretch.pending(d.speed) / media::kAudioRate;
            if (std::abs(first - d.stretchTime) > 0.05)
                d.stretchTime = first;
            std::vector<float> ready;
            d.stretch.process(samples.data(), std::uint32_t(keep), d.speed, ready);
            if (ready.empty())
                return;
            samples = std::move(ready);
            keep = int(samples.size() / media::kAudioChannels);
            pts = d.stretchTime;
            delay = 0;
            d.stretchTime += double(keep) / media::kAudioRate;
        }
        if (anchoring) {
            held.push_back({std::move(samples), std::uint32_t(keep), pts - delay});
            heldSeconds += double(keep) / media::kAudioRate;
            /* No picture in sight: the sound does not wait for ever. */
            if (heldSeconds > 2.0)
                anchorLocked(held.front().pts);
            return;
        }
        if (!m_network)
            time = fileTime(pts);
        m_audio->pushSamples(samples.data(), std::uint32_t(keep), time - delay);
    };

    /* Takes the decoded frames out of a decoder. False: a command came. */
    /* One frame, at its time stamp: handed over when it is due. False: a
     * command came. */
    const auto process = [&](AVFrame *frame, bool video, double pts, double length) {
            if (pts >= sectionEnd - 0.0005) {
                (video ? videoDone : audioDone) = true;
                return true;
            }
            if (fromStart && (video || !moving))
                head = std::min(head, pts);
            if (video)
                lastVideo = pts;
            else
                lastAudioEnd = pts + length;
            endPts = std::max(endPts, pts + length);
            if (video)
                endVideoPts = std::max(endVideoPts, pts + length);
            if (video ? pts < skipUntil && !still : pts + length <= std::max(skipUntil, skipAudio))
                return true;
            const double time = clockOf(pts);
            /* Files keep only a little ahead of the clock. The picture sets
             * the pace when there is one: a video decoder holds frames back
             * (reordering), so the sound, read alongside, runs ahead of it,
             * and waiting on the sound would starve the picture. */
            /* Blending needs the next picture a picture early. */
            double early = 0;
            {
                std::lock_guard lock(m_mutex);
                if (m_settings.frameBlend != FrameBlend::Off && m_fps > 0)
                    early = std::min(0.5, 1.0 / (m_fps * d.speed));
            }
            if (!m_network && (video || !moving) && !waitUntil(pts, (video ? kLead : 2 * kLead) + early))
                return false;
            if (video)
                deliverVideo(frame, time, pts);
            else
                deliverAudio(frame, time, pts);
            return true;
    };
    /* Takes the decoded frames out of a decoder. False: a command came. */
    const auto drain = [&](AVCodecContext *ctx, AVStream *stream, bool video) {
        while (avcodec_receive_frame(ctx, d.frame) >= 0) {
            const double tb = av_q2d(stream->time_base);
            const std::int64_t ts = d.frame->best_effort_timestamp;
            double pts;
            double length;
            if (video) {
                const double fps = av_q2d(stream->avg_frame_rate);
                length = d.frame->duration > 0 ? double(d.frame->duration) * tb : fps > 0 ? 1.0 / fps : 1.0 / 30.0;
                length /= d.speed;
                pts = ts != AV_NOPTS_VALUE ? double(ts) * tb / d.speed : lastVideo + length;
            } else {
                length = d.frame->sample_rate > 0 ? double(d.frame->nb_samples) / d.frame->sample_rate : 0.0;
                length /= d.speed;
                pts = ts != AV_NOPTS_VALUE ? double(ts) * tb / d.speed : lastAudioEnd;
            }
            const bool ok = process(d.frame, video, pts, length);
            av_frame_unref(d.frame);
            if (!ok)
                return false;
        }
        return true;
    };

    AVStream *videoStream = d.videoStream >= 0 ? d.format->streams[d.videoStream] : nullptr;
    AVStream *audioStream = d.audioStream >= 0 ? d.format->streams[d.audioStream] : nullptr;

    if (resume && !m_network) {
        double position = 0;
        bool waiting, paused;
        {
            std::lock_guard lock(m_mutex);
            waiting = m_waiting;
            paused = m_paused;
            /* What was decoded ahead plays on; go on from where it ends. */
            /* For another speed nothing decoded ahead was left: from now. */
            const bool anew = std::exchange(m_speedChanged, false);
            position = waiting  ? m_waitClock - m_base
                       : paused ? m_pausedPosition
                                : std::max(0.0, media::now_seconds() + (anew ? kPreroll : kLead) - m_base);
            if (anew)
                m_audioEnd = position;
            if (m_duration > 0)
                position = std::min(position, std::max(0.0, m_duration - 0.05));
            if (paused)
                m_command = Command::Pause;
        }
        if (waiting) {
            clearFrames();
            m_audio->clear();
        }
        if (position > 0) {
            const std::int64_t target = std::int64_t((startPts + position) * d.speed * AV_TIME_BASE);
            avformat_seek_file(d.format, -1, INT64_MIN, target, target, 0);
            skipUntil = startPts + position - 0.001;
            if (!paused && !waiting) {
                std::lock_guard lock(m_mutex);
                skipAudio = startPts + m_audioEnd;
            }
        }
    } else if (!m_network && m_playing.in > 0) {
        seekTo(m_playing.in, Then::ByRule);
    }

    while (!m_stop) {
        /* Commands */
        Command command;
        {
            std::lock_guard lock(m_mutex);
            if (closedLocked())
                return false;
            command = m_command;
            m_command = Command::None;
            if (command == Command::None && m_pauseAt > 0 && media::now_seconds() >= m_pauseAt && !anchoring)
                command = Command::Pause;
            /* A pass begins: with the section as it is set now. */
            if (command == Command::Restart || command == Command::Wait)
                takeSectionLocked();
            if (!videoDone && !audioDone && !pastEnd)
                sectionEnd = m_playing.out > 0 && !m_network ? startPts + m_playing.out : 1e300;
            /* Paused from here on, for a play() that comes right now. */
            if (command == Command::Pause) {
                if (!m_paused) {
                    const double position =
                        m_pauseAt > 0 ? m_pauseAtPosition : std::max(0.0, media::now_seconds() - m_base);
                    m_pausedPosition = m_duration > 0 ? std::min(position, m_duration) : position;
                }
                m_paused = true;
                m_pauseAt = -1;
            }
        }
        if (command == Command::Restart) {
            if (m_network)
                return false;
            seekTo(m_playing.in);
            continue;
        } else if (command == Command::Seek) {
            double to;
            {
                std::lock_guard lock(m_mutex);
                to = m_seekTo;
            }
            seekTo(to);
            continue;
        } else if (command == Command::Item) {
            {
                std::lock_guard lock(m_mutex);
                if (m_target < 0 || m_target >= int(m_items.size()))
                    continue;
                const bool same = !m_network && m_items[std::size_t(m_target)].path == m_playing.path;
                openItemLocked(m_target);
                if (!same) {
                    m_advance = true;
                    return false;
                }
            }
            /* Another section of the file that is open. */
            seekTo(m_playing.in, Then::ByRule);
            continue;
        } else if (command == Command::Reload) {
            std::lock_guard lock(m_mutex);
            m_resume = !m_network;
            return false;
        } else if (command == Command::Pause) {
            /* The picture stays; what was decoded ahead is dropped and
             * decoded again from the pause on. */
            clearFrames();
            m_audio->clear();
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop.load() || (m_command != Command::None && m_command != Command::Pause); });
            if (m_stop)
                break;
            if (m_command == Command::Play) {
                m_command = Command::Seek;
                m_seekTo = m_pausedPosition;
            }
            continue;
        } else if (command == Command::Wait) {
            double at;
            {
                std::lock_guard lock(m_mutex);
                at = m_playing.in + m_waitAt;
            }
            seekTo(at, Then::Wait);
            continue;
        }

        /* The section has played out: its end is the file's. */
        if (videoDone)
            dropPictures();
        if ((videoDone || audioDone) && (videoDone || !moving) && (audioDone || !d.audio)) {
            atEnd = true;
            if (cached)
                cacheIndex = cached->entries.size();
        }

        /* Decoded into memory: the next frame from there. */
        if (cached && cacheIndex < cached->entries.size()) {
            const Decoded::Entry &entry = cached->entries[cacheIndex++];
            process(entry.frame, entry.video, entry.pts / d.speed, entry.length / d.speed);
            continue;
        }

        /* Read on while the sound is not far enough ahead; else the next
         * picture, which waits for its time. */
        if (readsAhead && !pictures.empty()) {
            bool enough = atEnd || audioDone || pictures.size() >= kMaxPicturePackets;
            if (!enough && lastAudioEnd > -1e299) {
                std::lock_guard lock(m_mutex);
                enough = m_base + lastAudioEnd - startPts - clockLocked() >= kAudioAhead;
            }
            if (enough) {
                AVPacket *packet = pictures.front();
                pictures.pop_front();
                if (avcodec_send_packet(d.video, packet) == AVERROR(EAGAIN)) {
                    drain(d.video, videoStream, true);
                    avcodec_send_packet(d.video, packet);
                }
                av_packet_free(&packet);
                drain(d.video, videoStream, true);
                continue;
            }
        }

        const int read = atEnd || cached ? AVERROR_EOF : av_read_frame(d.format, d.packet);
        if (read < 0) {
            if (m_stop)
                break;
            if (m_network || read != AVERROR_EOF) {
                setStatus(read == AVERROR_EOF ? "Stream ended" : error_text(read));
                return false;
            }
            /* The pictures still aside play first. */
            if (!pictures.empty()) {
                atEnd = true;
                continue;
            }
            atEnd = false;
            /* The end of the file: what the decoders still hold, then loop
             * or wait for a command. */
            bool interrupted = false;
            for (auto [ctx, stream, video] : {std::tuple{d.video, videoStream, true}, std::tuple{d.audio, audioStream, false}}) {
                if (!ctx || cached)
                    continue;
                avcodec_send_packet(ctx, nullptr);
                interrupted = !drain(ctx, stream, video) || interrupted;
            }
            if (interrupted)
                continue;
            if (!held.empty()) {
                std::lock_guard lock(m_mutex);
                anchorLocked(held.front().pts);
            }
            /* Where this pass ends: at the section's end, unless the picture
             * ended just before it. */
            const bool byVideo = moving && endVideoPts > startPts;
            double passEnd = byVideo ? endVideoPts : endPts;
            const bool cut = videoDone || audioDone || pastEnd;
            if (cut && (videoDone || !byVideo || sectionEnd - endVideoPts > 0.5))
                passEnd = sectionEnd;
            /* Never far ahead of the clock, also where a section has sound
             * only and no picture sets the pace. */
            if (!waitUntil(passEnd, 1.0))
                continue;
            bool loop;
            int following = -1;
            {
                std::lock_guard lock(m_mutex);
                loop = m_settings.loop;
                if (playlistLocked() || m_detached) {
                    /* A playlist goes on to its next item; the same item again
                     * is a loop. */
                    loop = m_settings.playlistMode == PlaylistMode::RepeatOne && !m_detached;
                    if (!loop)
                        following = nextItemLocked();
                    /* The next item is a section of this file: no need to open it. */
                    if (following >= 0 && m_items[std::size_t(following)].path == m_playing.path) {
                        if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_detached)
                            m_history.push_back(m_item);
                        openItemLocked(following);
                        loop = true;
                    }
                }
                if (loop)
                    takeSectionLocked();
            }
            if (loop) {
                /* The next pass's first time stamp lands where this pass ends:
                 * base' + first - start = base + end - start. */
                const double in = m_playing.in;
                const double first = in > 0 ? startPts + in : head < 1e299 ? head : startPts;
                const std::int64_t target = std::int64_t((startPts + in) * d.speed * AV_TIME_BASE);
                avformat_seek_file(d.format, -1, INT64_MIN, target, target, 0);
                d.flush(true);
                cacheIndex = 0;
                endPts = endVideoPts = startPts;
                lastVideo = lastAudioEnd = -1e300;
                skipUntil = in > 0 ? startPts + in - 0.001 : -1e300;
                skipAudio = -1e300;
                newPass();
                anchoring = anchors;
                fromStart = in <= 0;
                /* The next pass starts where this one ends, or now if that is past. */
                std::lock_guard lock(m_mutex);
                m_base = std::max(m_base + passEnd - first, clockLocked() + kPreroll - (first - startPts));
                continue;
            }
            if (following >= 0) {
                /* The last picture plays out, then the next item opens. */
                if (!waitUntil(cut ? passEnd : endPts, 0.0))
                    continue;
                std::lock_guard lock(m_mutex);
                if (m_command != Command::None)
                    continue;
                following = nextItemLocked(); /* the list may be another by now */
                if (following < 0)
                    continue;
                if (m_settings.playlistMode == PlaylistMode::Shuffle && !m_detached)
                    m_history.push_back(m_item);
                openItemLocked(following);
                m_advance = true;
                return false;
            }
            /* The last picture stays until it is played again. */
            if (!waitUntil(cut ? passEnd : endPts, 0.0))
                continue;
            std::unique_lock lock(m_mutex);
            m_ended = true;
            m_pauseAt = -1;
            m_wake.wait(lock, [this] { return m_stop.load() || m_command != Command::None; });
            if (m_command == Command::Play)
                m_command = Command::Restart;
            continue;
        }

        /* Well past the section's end, whatever a stream has left to say
         * (one that is shorter, or packed unevenly). */
        if (sectionEnd < 1e299) {
            const std::int64_t ts = d.packet->dts != AV_NOPTS_VALUE ? d.packet->dts : d.packet->pts;
            if (ts != AV_NOPTS_VALUE &&
                double(ts) * av_q2d(d.format->streams[d.packet->stream_index]->time_base) / d.speed > sectionEnd + 3.0) {
                av_packet_unref(d.packet);
                atEnd = pastEnd = true;
                continue;
            }
        }

        bool ok = true;
        if ((videoDone && d.packet->stream_index == d.videoStream) ||
            (audioDone && d.packet->stream_index == d.audioStream)) {
            /* Not needed any more. */
        } else if (readsAhead && d.packet->stream_index == d.videoStream) {
            AVPacket *packet = av_packet_alloc();
            av_packet_move_ref(packet, d.packet);
            pictures.push_back(packet);
        } else if (d.packet->stream_index == d.videoStream && d.video) {
            if (avcodec_send_packet(d.video, d.packet) == AVERROR(EAGAIN)) {
                ok = drain(d.video, videoStream, true);
                avcodec_send_packet(d.video, d.packet);
            }
            ok = ok && drain(d.video, videoStream, true);
        } else if (d.packet->stream_index == d.audioStream && d.audio) {
            if (avcodec_send_packet(d.audio, d.packet) == AVERROR(EAGAIN)) {
                ok = drain(d.audio, audioStream, false);
                avcodec_send_packet(d.audio, d.packet);
            }
            ok = ok && drain(d.audio, audioStream, false);
        }
        av_packet_unref(d.packet);
        (void)ok; /* a command interrupted: handled at the top */
    }
    return false;
}

} // namespace flux::broadcaster::engine
