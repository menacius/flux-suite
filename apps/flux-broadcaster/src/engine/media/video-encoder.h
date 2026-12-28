#pragma once

/* A video encoder of the outputs: it takes the program's frames as a sink
 * and hands on packets. NVENC (nvenc-encoder.h) reads them on the GPU that
 * drew them; the others read them back from it (readback-encoder.h), which
 * also serves an encoder on another GPU or on the processor. */

#include "packet.h"
#include "video-frame-sink.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {
class D3D12Context;
}

namespace flux::broadcaster::media {

struct VideoEncoderSettings {
    std::string codec = "h264";       /* h264, hevc, av1 */
    std::string rateControl = "cbr";  /* cbr, vbr, cqp */
    std::uint32_t bitrateKbps = 6000; /* cbr and vbr */
    std::uint32_t cq = 20;            /* cqp: constant quality, lower is better */
    int preset = 5;                   /* 1 (fastest) to 7 (best) */
    double keyframeSeconds = 2.0;
    std::uint32_t width = 1920, height = 1080;
    std::uint32_t fpsNum = 60, fpsDen = 1;
    /* Colour format; 10-bit and HDR need HEVC or AV1. */
    VideoColor color = VideoColor::Sdr;
    VideoFeed feed; /* what the engine renders for it */
    std::string encoder = "auto"; /* auto, nvenc, mf, x264 */
    std::uint64_t gpu = 0;        /* adapter LUID; 0: the GPU that renders */

    bool operator==(const VideoEncoderSettings &) const = default;
};

struct VideoEncoderStats {
    std::uint64_t encoded = 0;
    std::uint64_t skipped = 0; /* no free input slot: the encoder fell behind */
    /* Ticks no new picture came for (the render thread was late, or the
     * encoder had no free slot): the picture before was encoded again in
     * their place, so the stream has no gaps. */
    std::uint64_t repeated = 0;
    double encodeMs = 0;       /* submit to bitstream, smoothed */
    std::int64_t bytes = 0;
};

class VideoEncoder : public VideoFrameSink {
public:
    virtual const StreamInfo &info() const = 0;
    virtual VideoEncoderStats stats() const = 0;
    /* The next frame is encoded as a keyframe (after a reconnect). */
    virtual void requestKeyframe() = 0;
    /* What encodes, and where when it is not the rendering GPU: "NVENC",
     * "x264", "NVENC · NVIDIA GeForce RTX 2070". */
    virtual std::string name() const = 0;
};

/* The encoders this computer offers: one entry for each encoder on each GPU
 * it runs on (x264 runs on the processor: gpu 0). */
struct VideoEncoderChoice {
    std::string id;      /* nvenc, mf, x264 */
    std::string gpuName; /* "" for x264; the same name twice gets " #2" */
    std::uint64_t gpu = 0;
    std::vector<std::string> codecs; /* of h264, hevc, av1 */
};
const std::vector<VideoEncoderChoice> &video_encoder_choices();

/* The LUID of the GPU a choice's name stands for; 0 when none has it. */
std::uint64_t video_encoder_gpu(const std::string &gpuName);

/* Starts the encoder the settings ask for. "auto": NVENC, else the GPU's
 * encoder through Windows, on the rendering GPU first, else another GPU's,
 * else x264. Throws std::runtime_error. */
std::shared_ptr<VideoEncoder> create_video_encoder(engine::D3D12Context &context,
                                                   const VideoEncoderSettings &settings, PacketCallback onPacket);

} // namespace flux::broadcaster::media
