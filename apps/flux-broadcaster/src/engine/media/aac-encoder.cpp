#include "aac-encoder.h"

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

AacEncoder::AacEncoder(std::uint32_t bitrateKbps, PacketCallback onPacket) : m_onPacket(std::move(onPacket))
{
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!codec)
        throw std::runtime_error("FFmpeg has no AAC encoder");
    m_codec = avcodec_alloc_context3(codec);
    m_codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
    m_codec->sample_rate = int(kAudioRate);
    av_channel_layout_default(&m_codec->ch_layout, int(kAudioChannels));
    m_codec->bit_rate = std::int64_t(bitrateKbps) * 1000;
    m_codec->time_base = AVRational{1, int(kAudioRate)};
    m_codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(m_codec, codec, nullptr) < 0) {
        avcodec_free_context(&m_codec);
        throw std::runtime_error("Could not open the AAC encoder");
    }
    if (m_codec->frame_size != int(kAudioBlock)) {
        avcodec_free_context(&m_codec);
        throw std::runtime_error("The AAC encoder wants " + std::to_string(m_codec->frame_size) + " samples per frame");
    }

    m_frame = av_frame_alloc();
    m_frame->format = AV_SAMPLE_FMT_FLTP;
    m_frame->sample_rate = int(kAudioRate);
    av_channel_layout_copy(&m_frame->ch_layout, &m_codec->ch_layout);
    m_frame->nb_samples = int(kAudioBlock);
    av_frame_get_buffer(m_frame, 0);
    m_packet = av_packet_alloc();

    m_info.type = MediaType::Audio;
    m_info.codec = "aac";
    m_info.sampleRate = kAudioRate;
    m_info.channels = kAudioChannels;
    m_info.frameSize = kAudioBlock;
    m_info.timeBaseNum = 1;
    m_info.timeBaseDen = int(kAudioRate);
    m_info.bitrate = m_codec->bit_rate;
    m_info.extradata.assign(m_codec->extradata, m_codec->extradata + m_codec->extradata_size);
}

AacEncoder::~AacEncoder()
{
    av_packet_free(&m_packet);
    av_frame_free(&m_frame);
    avcodec_free_context(&m_codec);
}

void AacEncoder::setOrigin(double time)
{
    m_origin = time;
    m_haveOrigin = true;
}

void AacEncoder::push(const float *samples, std::uint32_t frames, double time)
{
    if (!m_haveOrigin || frames != kAudioBlock)
        return;
    const double origin = m_origin.load();
    if (time < origin)
        return;

    /* Consecutive blocks are exactly kAudioBlock apart; recompute from the
     * clock only after a real gap. */
    const std::int64_t pts = std::llround((time - origin) * kAudioRate);
    if (m_nextPts == INT64_MIN || std::llabs(pts - m_nextPts) > 2)
        m_nextPts = pts;

    av_frame_make_writable(m_frame);
    auto *left = reinterpret_cast<float *>(m_frame->data[0]);
    auto *right = reinterpret_cast<float *>(m_frame->data[1]);
    for (std::uint32_t i = 0; i < frames; ++i) {
        left[i] = samples[i * 2];
        right[i] = samples[i * 2 + 1];
    }
    m_frame->pts = m_nextPts;
    m_nextPts += kAudioBlock;
    if (avcodec_send_frame(m_codec, m_frame) >= 0)
        drain();
}

void AacEncoder::drain()
{
    while (avcodec_receive_packet(m_codec, m_packet) >= 0) {
        auto packet = std::make_shared<EncodedPacket>();
        packet->type = MediaType::Audio;
        packet->data.assign(m_packet->data, m_packet->data + m_packet->size);
        packet->pts = m_packet->pts;
        packet->dts = m_packet->dts;
        packet->duration = m_packet->duration ? m_packet->duration : kAudioBlock;
        packet->keyframe = true;
        packet->time = m_origin.load() + double(m_packet->pts) / kAudioRate;
        av_packet_unref(m_packet);
        if (m_onPacket)
            m_onPacket(packet);
    }
}

} // namespace flux::broadcaster::media
