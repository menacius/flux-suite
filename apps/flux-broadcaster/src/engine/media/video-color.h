#pragma once

/* The colour format of an encoded output. The engine composites in linear
 * light (FP16, Rec.709 primaries, 1.0 = SDR reference white); each output
 * converts the canvas to its own format on the GPU. */

#include <string>

namespace flux::broadcaster::media {

enum class VideoColor {
    Sdr,   /* Rec.709, 8-bit (NV12) */
    Sdr10, /* Rec.709, 10-bit (P010) */
    Pq,    /* Rec.2100 PQ (HDR10), 10-bit */
    Hlg,   /* Rec.2100 HLG, 10-bit */
};

inline bool is_10bit(VideoColor color)
{
    return color != VideoColor::Sdr;
}

inline bool is_hdr(VideoColor color)
{
    return color == VideoColor::Pq || color == VideoColor::Hlg;
}

/* Stable ids, for saved settings. */
inline const char *video_color_id(VideoColor color)
{
    switch (color) {
    case VideoColor::Sdr: return "sdr";
    case VideoColor::Sdr10: return "sdr10";
    case VideoColor::Pq: return "pq";
    case VideoColor::Hlg: return "hlg";
    }
    return "sdr";
}

inline VideoColor video_color_from_id(const std::string &id)
{
    if (id == "sdr10")
        return VideoColor::Sdr10;
    if (id == "pq")
        return VideoColor::Pq;
    if (id == "hlg")
        return VideoColor::Hlg;
    return VideoColor::Sdr;
}

/* Luminance of SDR reference white in an HDR output (ITU-R BT.2408). */
inline constexpr float kSdrWhiteNits = 203.0f;

} // namespace flux::broadcaster::media
