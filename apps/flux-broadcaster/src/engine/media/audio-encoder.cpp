#include "audio-encoder.h"

#include "audio-input.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace flux::broadcaster::media {

AudioEncoder::AudioEncoder(const std::string &codecName, std::uint32_t bitrateKbps, PacketCallback onPacket,
                           int track)
    : m_onPacket(std::move(onPacket)), m_track(track)
{
    const bool opus = codecName == "opus";
    const AVCodec *codec = opus ? avcodec_find_encoder_by_name("libopus") : avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!codec)
        throw std::runtime_error(opus ? "FFmpeg has no Opus encoder" : "FFmpeg has no AAC encoder");
    m_codec = avcodec_alloc_context3(codec);
    /* AAC takes planar float; libopus interleaved float. */
    m_planar = !opus;
    m_codec->sample_fmt = m_planar ? AV_SAMPLE_FMT_FLTP : AV_SAMPLE_FMT_FLT;
    m_codec->sample_rate = int(kAudioRate);
    av_channel_layout_default(&m_codec->ch_layout, int(kAudioChannels));
    m_codec->bit_rate = std::int64_t(bitrateKbps) * 1000;
    m_codec->time_base = AVRational{1, int(kAudioRate)};
    m_codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    AVDictionary *options = nullptr;
    if (opus)
        av_dict_set(&options, "application", "audio", 0);
    const int result = avcodec_open2(m_codec, codec, &options);
    av_dict_free(&options);
    if (result < 0) {
        avcodec_free_context(&m_codec);
        throw std::runtime_error("Could not open the " + codecName + " encoder");
    }
    m_frameSize = std::uint32_t(m_codec->frame_size > 0 ? m_codec->frame_size : 1024);

    m_frame = av_frame_alloc();
    m_frame->format = m_codec->sample_fmt;
    m_frame->sample_rate = int(kAudioRate);
    av_channel_layout_copy(&m_frame->ch_layout, &m_codec->ch_layout);
    m_frame->nb_samples = int(m_frameSize);
    av_frame_get_buffer(m_frame, 0);
    m_packet = av_packet_alloc();
    m_pending.reserve(std::size_t(m_frameSize + kAudioBlock) * kAudioChannels);

    m_info.type = MediaType::Audio;
    m_info.codec = opus ? "opus" : "aac";
    m_info.sampleRate = kAudioRate;
    m_info.channels = kAudioChannels;
    m_info.frameSize = m_frameSize;
    m_info.timeBaseNum = 1;
    m_info.timeBaseDen = int(kAudioRate);
    m_info.bitrate = m_codec->bit_rate;
    if (m_codec->extradata_size > 0)
        m_info.extradata.assign(m_codec->extradata, m_codec->extradata + m_codec->extradata_size);
}

AudioEncoder::~AudioEncoder()
{
    av_packet_free(&m_packet);
    av_frame_free(&m_frame);
    avcodec_free_context(&m_codec);
}

void AudioEncoder::setOrigin(double time)
{
    m_origin = time;
    m_haveOrigin = true;
}

void AudioEncoder::push(const float *samples, std::uint32_t frames, double time)
{
    if (!m_haveOrigin || frames == 0)
        return;
    const double origin = m_origin.load();
    if (time < origin)
        return;

    /* Consecutive blocks follow on exactly; start over from the clock only
     * after a real gap. */
    const std::int64_t pts = std::llround((time - origin) * kAudioRate);
    const std::int64_t expected =
        m_pendingPts == INT64_MIN ? INT64_MIN : m_pendingPts + std::int64_t(m_pending.size() / kAudioChannels);
    if (expected == INT64_MIN || std::llabs(pts - expected) > 2) {
        m_pending.clear();
        m_pendingPts = pts;
    }
    m_pending.insert(m_pending.end(), samples, samples + std::size_t(frames) * kAudioChannels);
    while (m_pending.size() >= std::size_t(m_frameSize) * kAudioChannels)
        encodeFrame();
}

void AudioEncoder::encodeFrame()
{
    av_frame_make_writable(m_frame);
    const std::size_t count = std::size_t(m_frameSize) * kAudioChannels;
    if (m_planar) {
        auto *left = reinterpret_cast<float *>(m_frame->data[0]);
        auto *right = reinterpret_cast<float *>(m_frame->data[1]);
        for (std::uint32_t i = 0; i < m_frameSize; ++i) {
            left[i] = m_pending[i * 2];
            right[i] = m_pending[i * 2 + 1];
        }
    } else {
        std::copy(m_pending.begin(), m_pending.begin() + std::ptrdiff_t(count),
                  reinterpret_cast<float *>(m_frame->data[0]));
    }
    m_pending.erase(m_pending.begin(), m_pending.begin() + std::ptrdiff_t(count));
    m_frame->pts = m_pendingPts;
    m_pendingPts += m_frameSize;
    if (avcodec_send_frame(m_codec, m_frame) >= 0)
        drain();
}

void AudioEncoder::drain()
{
    while (avcodec_receive_packet(m_codec, m_packet) >= 0) {
        auto packet = std::make_shared<EncodedPacket>();
        packet->type = MediaType::Audio;
        packet->track = m_track;
        packet->data.assign(m_packet->data, m_packet->data + m_packet->size);
        packet->pts = m_packet->pts;
        packet->dts = m_packet->dts;
        packet->duration = m_packet->duration ? m_packet->duration : m_frameSize;
        packet->keyframe = true;
        packet->time = m_origin.load() + double(m_packet->pts) / kAudioRate;
        av_packet_unref(m_packet);
        if (m_onPacket)
            m_onPacket(packet);
    }
}

} // namespace flux::broadcaster::media
