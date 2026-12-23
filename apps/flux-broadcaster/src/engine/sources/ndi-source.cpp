#include "ndi-source.h"

#include "../media/media-clock.h"

#include <Processing.NDI.Lib.h>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
}

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace flux::broadcaster::engine {

class NdiAudioInput final : public media::AudioInput {
public:
    std::string status() const override { return "NDI"; }
    void pushSamples(const float *samples, std::uint32_t frames, double time) {
        setHasSound(true);
        push(samples, frames, time);
    }
    NdiAudioInput() { setHasSound(false); }
};

namespace {

std::mutex g_ndiMutex;
const NDIlib_v6 *g_ndi = nullptr;
std::string g_ndiError;
NDIlib_find_instance_t g_find = nullptr;

/* The runtime, loaded once; null with g_ndiError when it is missing. */
const NDIlib_v6 *ndi()
{
    std::lock_guard lock(g_ndiMutex);
    if (g_ndi || !g_ndiError.empty())
        return g_ndi;
    HMODULE module = nullptr;
    char folder[MAX_PATH];
    const DWORD length = GetEnvironmentVariableA(NDILIB_REDIST_FOLDER, folder, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        const std::string path = std::string(folder) + "\\" + NDILIB_LIBRARY_NAME;
        module = LoadLibraryA(path.c_str());
    }
    if (!module)
        module = LoadLibraryA(NDILIB_LIBRARY_NAME);
    if (!module) {
        g_ndiError = "The NDI 6 runtime is not installed (" NDILIB_REDIST_URL ")";
        return nullptr;
    }
    using Load = const NDIlib_v6 *(*)();
    const auto load = reinterpret_cast<Load>(GetProcAddress(module, "NDIlib_v6_load"));
    const NDIlib_v6 *lib = load ? load() : nullptr;
    if (!lib || !lib->initialize()) {
        g_ndiError = lib ? "NDI does not run on this processor" : "The NDI runtime is too old (NDI 6 needed)";
        return nullptr;
    }
    g_ndi = lib;
    return g_ndi;
}

} // namespace

std::vector<NdiSourceInfo> list_ndi_sources(std::string *error)
{
    std::vector<NdiSourceInfo> list;
    const NDIlib_v6 *lib = ndi();
    if (!lib) {
        if (error) {
            std::lock_guard lock(g_ndiMutex);
            *error = g_ndiError;
        }
        return list;
    }
    NDIlib_find_instance_t find;
    bool first = false;
    {
        std::lock_guard lock(g_ndiMutex);
        if (!g_find) {
            NDIlib_find_create_t create{};
            create.show_local_sources = true;
            g_find = lib->find_create_v2(&create);
            first = true;
        }
        find = g_find;
    }
    if (!find)
        return list;
    /* The first look waits a moment for answers. */
    if (first)
        lib->find_wait_for_sources(find, 1500);
    std::uint32_t count = 0;
    const NDIlib_source_t *sources = lib->find_get_current_sources(find, &count);
    for (std::uint32_t i = 0; i < count; ++i)
        list.push_back({sources[i].p_ndi_name ? sources[i].p_ndi_name : "",
                        sources[i].p_url_address ? sources[i].p_url_address : ""});
    return list;
}

NdiSource::NdiSource(std::string name, bool lowBandwidth, double bufferSeconds)
    : m_name(std::move(name)), m_lowBandwidth(lowBandwidth), m_buffer(bufferSeconds),
      m_audio(std::make_shared<NdiAudioInput>())
{
    /* The sender's stamps carry its scheduling jitter. */
    setRegularize(true);
    setGpuName("the NDI source " + m_name);
    m_thread = std::thread([this] { run(); });
}

NdiSource::~NdiSource()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

std::shared_ptr<media::AudioInput> NdiSource::audio() const
{
    return m_audio;
}

void NdiSource::setStatus(std::string status)
{
    std::lock_guard lock(m_mutex);
    m_status = std::move(status);
}

std::string NdiSource::status() const
{
    std::lock_guard lock(m_mutex);
    return m_status;
}

void NdiSource::run()
{
    const NDIlib_v6 *lib = ndi();
    if (!lib) {
        std::lock_guard lock(g_ndiMutex);
        setStatus(g_ndiError);
        return;
    }
    if (m_name.empty()) {
        setStatus("No NDI source chosen");
        return;
    }
    NDIlib_recv_create_v3_t create{};
    create.source_to_connect_to.p_ndi_name = m_name.c_str();
    /* UYVY (half the bytes of BGRA, and what NDI decodes to natively) for
     * pictures without alpha, converted to RGB on the GPU; BGRA with alpha. */
    create.color_format = NDIlib_recv_color_format_UYVY_BGRA;
    create.bandwidth = m_lowBandwidth ? NDIlib_recv_bandwidth_lowest : NDIlib_recv_bandwidth_highest;
    create.allow_video_fields = false;
    create.p_ndi_recv_name = "Flux Broadcaster";
    NDIlib_recv_instance_t recv = lib->recv_create_v3(&create);
    if (!recv) {
        setStatus("Could not create an NDI receiver");
        return;
    }
    setStatus("Connecting to " + m_name);

    /* Sender time (100 ns) to the media clock: anchored on the first frame. */
    bool anchored = false;
    double base = 0;
    std::int64_t origin = 0;
    const auto clockOf = [&](std::int64_t stamp) {
        const double now = media::now_seconds();
        double t = base + double(stamp - origin) * 1e-7;
        if (!anchored || t < now - 0.3 || t > now + 1.0) {
            anchored = true;
            origin = stamp;
            base = now + m_buffer;
            t = base;
        }
        return t;
    };

    SwrContext *swr = nullptr;
    int swrRate = 0, swrChannels = 0;
    std::vector<float> converted;
    double lastVideoAt = 0;
    std::string format;

    while (!m_stop) {
        NDIlib_video_frame_v2_t video{};
        NDIlib_audio_frame_v3_t audio{};
        const NDIlib_frame_type_e type = lib->recv_capture_v3(recv, &video, &audio, nullptr, 100);
        if (type == NDIlib_frame_type_video) {
            const std::int64_t stamp =
                video.timestamp != NDIlib_recv_timestamp_undefined ? video.timestamp : video.timecode;
            const bool bgra = video.FourCC == NDIlib_FourCC_video_type_BGRA;
            const bool bgrx = video.FourCC == NDIlib_FourCC_video_type_BGRX;
            const bool uyvy = video.FourCC == NDIlib_FourCC_video_type_UYVY && (video.xres & 1) == 0;
            if ((bgra || bgrx || uyvy) && video.xres > 0 && video.yres > 0 && video.p_data) {
                QueuedFrame frame;
                frame.format = uyvy ? QueuedFrame::Format::Uyvy
                               : bgra ? QueuedFrame::Format::Bgra
                                      : QueuedFrame::Format::Bgrx;
                /* NDI: BT.601 for SD, BT.709 from 720 lines up. */
                frame.bt601 = video.yres < 720;
                frame.width = std::uint32_t(video.xres);
                frame.height = std::uint32_t(video.yres);
                frame.time = clockOf(stamp);
                const std::size_t row = std::size_t(video.xres) * (uyvy ? 2 : 4);
                frame.data = takeBuffer(row * std::size_t(video.yres));
                for (int y = 0; y < video.yres; ++y)
                    std::memcpy(frame.data.data() + row * std::size_t(y),
                                video.p_data + std::size_t(y) * std::size_t(video.line_stride_in_bytes), row);
                submitFrame(std::move(frame));
                char text[128];
                const double fps = video.frame_rate_D > 0 ? double(video.frame_rate_N) / video.frame_rate_D : 0.0;
                std::snprintf(text, sizeof text, "%d×%d · %.4g fps%s", video.xres, video.yres, fps,
                              m_lowBandwidth ? " · low bandwidth" : "");
                if (format != text) {
                    format = text;
                    setStatus(format);
                    describeLive(m_name, fps, "the network or the sender");
                }
                lastVideoAt = media::now_seconds();
            }
            lib->recv_free_video_v2(recv, &video);
        } else if (type == NDIlib_frame_type_audio) {
            const std::int64_t stamp =
                audio.timestamp != NDIlib_recv_timestamp_undefined ? audio.timestamp : audio.timecode;
            if (audio.FourCC == NDIlib_FourCC_audio_type_FLTP && audio.no_channels > 0 && audio.no_samples > 0) {
                if (!swr || swrRate != audio.sample_rate || swrChannels != audio.no_channels) {
                    swr_free(&swr);
                    AVChannelLayout in{}, out = AV_CHANNEL_LAYOUT_STEREO;
                    av_channel_layout_default(&in, audio.no_channels);
                    if (swr_alloc_set_opts2(&swr, &out, AV_SAMPLE_FMT_FLT, int(media::kAudioRate), &in,
                                            AV_SAMPLE_FMT_FLTP, audio.sample_rate, 0, nullptr) < 0 ||
                        swr_init(swr) < 0)
                        swr_free(&swr);
                    av_channel_layout_uninit(&in);
                    swrRate = audio.sample_rate;
                    swrChannels = audio.no_channels;
                    m_audio->setMonoSound(audio.no_channels == 1);
                }
                if (swr) {
                    std::vector<const std::uint8_t *> planes(std::size_t(audio.no_channels));
                    for (int c = 0; c < audio.no_channels; ++c)
                        planes[std::size_t(c)] = audio.p_data + std::size_t(c) * std::size_t(audio.channel_stride_in_bytes);
                    const double delay = double(swr_get_delay(swr, media::kAudioRate)) / media::kAudioRate;
                    const int capacity = swr_get_out_samples(swr, audio.no_samples);
                    converted.resize(std::size_t(std::max(capacity, 0)) * media::kAudioChannels);
                    std::uint8_t *out[1] = {reinterpret_cast<std::uint8_t *>(converted.data())};
                    const int count = capacity > 0 ? swr_convert(swr, out, capacity, planes.data(), audio.no_samples) : 0;
                    if (count > 0)
                        m_audio->pushSamples(converted.data(), std::uint32_t(count), clockOf(stamp) - delay);
                }
            }
            lib->recv_free_audio_v3(recv, &audio);
        } else if (type == NDIlib_frame_type_error) {
            setStatus("Connection lost; reconnecting");
        } else if (type == NDIlib_frame_type_none && lastVideoAt > 0 && media::now_seconds() - lastVideoAt > 2.0) {
            /* Sound only, or the sender stopped. */
            if (lib->recv_get_no_connections(recv) == 0)
                setStatus("Waiting for " + m_name);
        }
    }
    swr_free(&swr);
    lib->recv_destroy(recv);
}

} // namespace flux::broadcaster::engine
