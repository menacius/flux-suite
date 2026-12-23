#include "whip-source.h"

#include "../media/media-clock.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

namespace flux::broadcaster::engine {

double WhipSource::Anchor::place(double sender, double arrival)
{
    const double offset = arrival - sender;
    /* The sender's clock jumped (it started again): begin anew. */
    if (m_have && std::abs(offset - m_offset) > 3.0)
        reset();
    if (arrival - m_turn > 5.0) {
        m_windows[0] = m_windows[1];
        m_windows[1] = kNone;
        m_turn = arrival;
    }
    m_windows[1] = std::min(m_windows[1], offset);
    const double least = std::min(m_windows[0], m_windows[1]);
    /* Clocks drift by microseconds a second: follow slowly, without steps.
     * A large change is the first packets, late from the connection being
     * made, or another path through the network: take it at once. */
    if (!m_have || std::abs(least - m_offset) > 0.03)
        m_offset = least;
    else
        m_offset += std::clamp(least - m_offset, -0.0005, 0.0005);
    m_have = true;
    return sender + m_offset;
}

struct WhipSource::Decoders {
    AVCodecContext *video = nullptr;
    AVCodecContext *audio = nullptr;
    WhipPacket::Kind videoKind = WhipPacket::Kind::H264;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    SwsContext *scaler = nullptr;
    std::deque<std::pair<std::int64_t, double>> times; /* the pictures in the decoder */
    std::int64_t next = 0;
    std::vector<float> samples;

    ~Decoders()
    {
        close();
        av_packet_free(&packet);
        av_frame_free(&frame);
        sws_freeContext(scaler);
    }
    void close()
    {
        avcodec_free_context(&video);
        avcodec_free_context(&audio);
        times.clear();
    }
    static AVCodecContext *open(AVCodecID id, bool video)
    {
        const AVCodec *codec = avcodec_find_decoder(id);
        AVCodecContext *context = codec ? avcodec_alloc_context3(codec) : nullptr;
        if (!context)
            return nullptr;
        if (video) {
            /* Slices, not frames, share the work: no added delay. */
            context->flags |= AV_CODEC_FLAG_LOW_DELAY;
            context->thread_type = FF_THREAD_SLICE;
            context->thread_count = 4;
        } else {
            context->sample_rate = 48000;
            av_channel_layout_default(&context->ch_layout, 2);
        }
        if (avcodec_open2(context, codec, nullptr) < 0)
            avcodec_free_context(&context);
        return context;
    }
};

WhipSource::WhipSource(WhipSettings settings) : m_settings(std::move(settings))
{
    setGpuName("the WHIP stream " + m_settings.name);
    m_server = WhipServer::onPort(m_settings.port, m_error);
    if (m_server) {
        WhipEndpoint endpoint;
        endpoint.token = m_settings.token;
        endpoint.connected = [this] {
            std::lock_guard lock(m_mutex);
            m_connected = true;
            m_restart = true;
            m_packets.clear();
        };
        endpoint.packet = [this](WhipPacket packet) {
            {
                std::lock_guard lock(m_mutex);
                /* A decoder that cannot keep up must not eat the memory. */
                if (m_packets.size() > 600)
                    m_packets.clear();
                m_packets.push_back(std::move(packet));
            }
            m_wake.notify_one();
        };
        endpoint.disconnected = [this] {
            {
                std::lock_guard lock(m_mutex);
                m_connected = false;
                m_restart = true;
                m_packets.clear();
                m_picture.clear();
            }
            m_wake.notify_one();
        };
        if (!m_server->add(m_settings.name, std::move(endpoint))) {
            m_error = "Another source has the name " + m_settings.name;
            m_server.reset();
        }
    }
    if (m_server)
        m_thread = std::thread([this] { run(); });
}

WhipSource::~WhipSource()
{
    if (m_server)
        m_server->remove(m_settings.name);
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    if (m_thread.joinable())
        m_thread.join();
}

std::string WhipSource::status() const
{
    std::lock_guard lock(m_mutex);
    if (!m_error.empty())
        return m_error;
    if (!m_connected)
        return "Waiting for a publisher on port " + std::to_string(m_settings.port);
    return m_picture.empty() ? "Connected" : m_picture;
}

void WhipSource::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster WHIP input");
    Decoders decoders;
    for (;;) {
        WhipPacket packet;
        bool restart, have = false, connected;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || m_restart || !m_packets.empty(); });
            if (m_stop)
                return;
            restart = std::exchange(m_restart, false);
            connected = m_connected;
            if (!m_packets.empty()) {
                packet = std::move(m_packets.front());
                m_packets.pop_front();
                have = true;
            }
        }
        if (restart) {
            decoders.close();
            m_common.reset();
            m_videoOwn.reset();
            m_audioOwn.reset();
            m_videoReports = m_audioReports = false;
            m_haveRtp[0] = m_haveRtp[1] = false;
            m_audio->clear();
            clearFrames();
            if (!connected)
                clearPicture();
        }
        if (have)
            decode(decoders, packet);
    }
}

double WhipSource::timeOf(const WhipPacket &packet)
{
    const bool sound = packet.kind == WhipPacket::Kind::Opus;
    /* The 32-bit RTP time, unwrapped. */
    const int i = sound ? 1 : 0;
    if (!m_haveRtp[i]) {
        m_haveRtp[i] = true;
        m_rtp[i] = 0;
    } else {
        m_rtp[i] += std::int32_t(packet.rtpTime - m_lastRtp[i]);
    }
    m_lastRtp[i] = packet.rtpTime;

    /* The sender's clock once both have it (or the only one there is). */
    if (packet.senderTime >= 0)
        (sound ? m_audioReports : m_videoReports) = true;
    const bool common = packet.senderTime >= 0 && (m_videoReports || !m_haveRtp[0]) && (m_audioReports || !m_haveRtp[1]);
    /* Always kept, so that there is no gap if the reports stop. */
    const double own = (sound ? m_audioOwn : m_videoOwn)
                           .place(double(m_rtp[i]) / (sound ? 48000.0 : 90000.0), packet.arrival);
    if (common) {
        const double time = m_common.place(packet.senderTime, packet.arrival);
        /* A report that makes no sense (a sender with a broken clock). */
        if (std::abs(time - own) < 1.0)
            return time + m_settings.bufferSeconds;
    }
    return own + m_settings.bufferSeconds;
}

void WhipSource::decode(Decoders &decoders, const WhipPacket &packet)
{
    const double time = timeOf(packet);
    const bool sound = packet.kind == WhipPacket::Kind::Opus;
    AVCodecContext *&context = sound ? decoders.audio : decoders.video;
    if (!sound && context && decoders.videoKind != packet.kind)
        avcodec_free_context(&context);
    if (!context) {
        context = Decoders::open(sound                                   ? AV_CODEC_ID_OPUS
                                 : packet.kind == WhipPacket::Kind::Hevc ? AV_CODEC_ID_HEVC
                                                                         : AV_CODEC_ID_H264,
                                 !sound);
        if (!sound)
            decoders.videoKind = packet.kind;
        if (!context)
            return;
    }
    if (av_new_packet(decoders.packet, int(packet.data.size())) < 0)
        return;
    std::copy(packet.data.begin(), packet.data.end(), decoders.packet->data);
    if (!sound) {
        decoders.packet->pts = decoders.next++;
        decoders.times.emplace_back(decoders.packet->pts, time);
        while (decoders.times.size() > 64)
            decoders.times.pop_front();
    }
    const int sent = avcodec_send_packet(context, decoders.packet);
    av_packet_unref(decoders.packet);
    if (sent < 0 && !sound)
        m_server->requestKeyframe(m_settings.name);

    while (avcodec_receive_frame(context, decoders.frame) >= 0) {
        AVFrame *frame = decoders.frame;
        if (sound) {
            const int channels = std::max(1, frame->ch_layout.nb_channels);
            if (frame->format == AV_SAMPLE_FMT_FLTP) {
                decoders.samples.resize(std::size_t(frame->nb_samples) * media::kAudioChannels);
                const auto *left = reinterpret_cast<const float *>(frame->extended_data[0]);
                const auto *right = reinterpret_cast<const float *>(frame->extended_data[channels > 1 ? 1 : 0]);
                for (int i = 0; i < frame->nb_samples; ++i) {
                    decoders.samples[std::size_t(i) * 2] = left[i];
                    decoders.samples[std::size_t(i) * 2 + 1] = right[i];
                }
                m_audio->setHasSound(true);
                m_audio->pushSamples(decoders.samples.data(), std::uint32_t(frame->nb_samples), time);
            }
            av_frame_unref(frame);
            continue;
        }

        double shown = time;
        for (const auto &[pts, at] : decoders.times)
            if (pts == frame->pts)
                shown = at;
        /* Damaged until the next key frame: keep the last good picture. */
        if (frame->flags & AV_FRAME_FLAG_CORRUPT || frame->decode_error_flags) {
            m_server->requestKeyframe(m_settings.name);
            av_frame_unref(frame);
            continue;
        }
        QueuedFrame out;
        out.width = std::uint32_t(frame->width) & ~1u;
        out.height = std::uint32_t(frame->height) & ~1u;
        out.time = shown;
        out.data = takeBuffer(std::size_t(out.width) * out.height * 3 / 2);
        decoders.scaler = sws_getCachedContext(decoders.scaler, int(out.width), int(out.height),
                                               AVPixelFormat(frame->format), int(out.width), int(out.height),
                                               AV_PIX_FMT_NV12, SWS_POINT, nullptr, nullptr, nullptr);
        if (decoders.scaler && out.width && out.height) {
            std::uint8_t *planes[4] = {out.data.data(), out.data.data() + std::size_t(out.width) * out.height};
            const int strides[4] = {int(out.width), int(out.width)};
            sws_scale(decoders.scaler, frame->data, frame->linesize, 0, int(out.height), planes, strides);
            const std::string picture = std::to_string(out.width) + "×" + std::to_string(out.height) +
                                        (packet.kind == WhipPacket::Kind::Hevc ? " · HEVC" : " · H.264");
            {
                std::lock_guard lock(m_mutex);
                m_picture = picture;
            }
            submitFrame(std::move(out));
        }
        av_frame_unref(frame);
    }
}

} // namespace flux::broadcaster::engine
