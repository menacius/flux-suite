#include "x264-encoder.h"

#include <cstdint>

#define X264_API_IMPORTS
#include <x264.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace flux::broadcaster::media {

X264Encoder::X264Encoder(engine::D3D12Context &context, const VideoEncoderSettings &settings,
                         PacketCallback onPacket)
    : ReadbackEncoder(context, settings, std::move(onPacket))
{
    if (settings.codec != "h264")
        throw std::runtime_error("x264 encodes H.264 only: choose H.264, or a graphics card's encoder.");
    if (settings.color != VideoColor::Sdr)
        throw std::runtime_error("x264 takes 8-bit SDR only: 10-bit and HDR need a graphics card's encoder.");
    start();
}

X264Encoder::~X264Encoder()
{
    stop();
}

void X264Encoder::open()
{
    /* The quality scale of the outputs on x264's presets. */
    static const char *const presets[] = {"ultrafast", "superfast", "veryfast", "veryfast",
                                          "faster",    "fast",      "medium"};
    x264_param_t p;
    if (x264_param_default_preset(&p, presets[std::clamp(m_settings.preset, 1, 7) - 1], "zerolatency") < 0)
        throw std::runtime_error("x264 has no such preset.");
    const double fps = double(m_settings.fpsNum) / double(std::max<std::uint32_t>(1, m_settings.fpsDen));
    const int gop = std::max(1, int(std::lround(m_settings.keyframeSeconds * fps)));
    p.i_width = int(m_settings.width);
    p.i_height = int(m_settings.height);
    p.i_csp = X264_CSP_NV12;
    p.i_bitdepth = 8;
    p.i_fps_num = m_settings.fpsNum;
    p.i_fps_den = m_settings.fpsDen;
    p.i_timebase_num = m_settings.fpsDen;
    p.i_timebase_den = m_settings.fpsNum;
    p.b_vfr_input = 0;
    p.i_keyint_max = gop;
    p.i_keyint_min = gop;
    p.i_scenecut_threshold = 0;
    p.b_repeat_headers = 1;
    p.b_annexb = 1;
    p.i_log_level = X264_LOG_WARNING;
    p.vui.b_fullrange = 0;
    p.vui.i_colorprim = 1; /* BT.709 */
    p.vui.i_transfer = 1;
    p.vui.i_colmatrix = 1;
    const int bitrate = int(m_settings.bitrateKbps);
    if (m_settings.rateControl == "cqp") {
        p.rc.i_rc_method = X264_RC_CRF;
        p.rc.f_rf_constant = float(std::clamp<std::uint32_t>(m_settings.cq, 1, 51));
    } else {
        p.rc.i_rc_method = X264_RC_ABR;
        p.rc.i_bitrate = bitrate;
        const bool vbr = m_settings.rateControl == "vbr";
        p.rc.i_vbv_max_bitrate = vbr ? bitrate + bitrate / 2 : bitrate;
        p.rc.i_vbv_buffer_size = p.rc.i_vbv_max_bitrate;
        if (!vbr) {
            p.rc.b_filler = 1; /* constant, as streaming services ask */
            p.i_nal_hrd = X264_NAL_HRD_CBR;
        }
    }
    if (x264_param_apply_profile(&p, "high") < 0)
        throw std::runtime_error("x264 refused the High profile.");
    x264_t *encoder = x264_encoder_open(&p);
    if (!encoder)
        throw std::runtime_error("x264 refused the settings.");
    m_encoder = encoder;

    x264_nal_t *nals = nullptr;
    int count = 0;
    if (x264_encoder_headers(encoder, &nals, &count) < 0)
        throw std::runtime_error("x264 gave no stream headers.");
    for (int i = 0; i < count; ++i)
        if (nals[i].i_type == NAL_SPS || nals[i].i_type == NAL_PPS)
            m_info.extradata.insert(m_info.extradata.end(), nals[i].p_payload, nals[i].p_payload + nals[i].i_payload);

    m_info.type = MediaType::Video;
    m_info.codec = "h264";
    m_info.width = m_settings.width;
    m_info.height = m_settings.height;
    m_info.fpsNum = m_settings.fpsNum;
    m_info.fpsDen = m_settings.fpsDen;
    m_info.timeBaseNum = int(m_settings.fpsDen);
    m_info.timeBaseDen = int(m_settings.fpsNum);
    m_info.bitrate = m_settings.rateControl == "cqp" ? 0 : std::int64_t(m_settings.bitrateKbps) * 1000;
    m_info.color = m_settings.color;
}

void X264Encoder::encode(const Frame &frame)
{
    x264_picture_t in, out;
    x264_picture_init(&in);
    in.img.i_csp = X264_CSP_NV12;
    in.img.i_plane = 2;
    in.img.i_stride[0] = in.img.i_stride[1] = frame.planes.pitch;
    in.img.plane[0] = const_cast<std::uint8_t *>(frame.planes.y);
    in.img.plane[1] = const_cast<std::uint8_t *>(frame.planes.uv);
    in.i_pts = frame.pts;
    in.i_type = frame.keyframe ? X264_TYPE_IDR : X264_TYPE_AUTO;

    x264_nal_t *nals = nullptr;
    int count = 0;
    const int size = x264_encoder_encode(static_cast<x264_t *>(m_encoder), &nals, &count, &in, &out);
    if (size < 0)
        throw std::runtime_error("x264 failed on a picture.");
    if (size == 0)
        return;
    auto packet = std::make_shared<EncodedPacket>();
    packet->type = MediaType::Video;
    /* The NALs' payloads follow each other in memory. */
    packet->data.assign(nals[0].p_payload, nals[0].p_payload + size);
    packet->pts = out.i_pts;
    packet->dts = out.i_dts;
    packet->duration = 1;
    packet->keyframe = out.b_keyframe != 0;
    deliver(std::move(packet));
}

void X264Encoder::close()
{
    if (m_encoder)
        x264_encoder_close(static_cast<x264_t *>(m_encoder));
    m_encoder = nullptr;
}

} // namespace flux::broadcaster::media
