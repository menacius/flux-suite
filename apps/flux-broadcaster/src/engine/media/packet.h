#pragma once

/* Encoded packets and stream descriptions, shared by encoders and muxers.
 * One encoder feeds any number of outputs: a packet is immutable and passed
 * by shared pointer. */

#include "video-color.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::media {

enum class MediaType { Video, Audio };

struct StreamInfo {
    MediaType type = MediaType::Video;
    std::string codec; /* "h264", "hevc", "av1", "aac" */
    /* Timestamps of the stream's packets are in timeBaseNum / timeBaseDen seconds. */
    int timeBaseNum = 1;
    int timeBaseDen = 1;
    std::int64_t bitrate = 0; /* bits per second */
    /* Video */
    std::uint32_t width = 0, height = 0;
    std::uint32_t fpsNum = 0, fpsDen = 1;
    VideoColor color = VideoColor::Sdr;
    /* Audio */
    std::string title; /* shown where an output carries several */
    std::uint32_t sampleRate = 0, channels = 0;
    std::uint32_t frameSize = 0; /* samples per packet */
    /* Codec configuration: SPS/PPS (Annex B), AV1 sequence header OBU or
     * AudioSpecificConfig. */
    std::vector<std::uint8_t> extradata;
};

struct EncodedPacket {
    MediaType type = MediaType::Video;
    std::vector<std::uint8_t> data;
    std::int64_t pts = 0; /* in the stream's time base */
    std::int64_t dts = 0;
    std::int64_t duration = 0;
    bool keyframe = false;
    /* Audio: which of the output's audio streams, from 0. */
    int track = 0;
    /* Media clock time of the packet's first sample, for sync and stats. */
    double time = 0;
};

using PacketPtr = std::shared_ptr<const EncodedPacket>;
using PacketCallback = std::function<void(const PacketPtr &)>;

} // namespace flux::broadcaster::media
