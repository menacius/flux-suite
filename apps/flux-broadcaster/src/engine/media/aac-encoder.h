#pragma once

/* AAC-LC from the mixer's master blocks (FFmpeg's native encoder).
 *
 * Timestamps count samples from the origin the video encoder sets with its
 * first frame, so audio and video share time zero. Blocks before the origin
 * are dropped. */

#include "packet.h"

#include <atomic>
#include <cstdint>
#include <mutex>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace flux::broadcaster::media {

class AacEncoder {
public:
    /* Throws std::runtime_error. */
    AacEncoder(std::uint32_t bitrateKbps, PacketCallback onPacket);
    ~AacEncoder();

    AacEncoder(const AacEncoder &) = delete;
    AacEncoder &operator=(const AacEncoder &) = delete;

    const StreamInfo &info() const { return m_info; }

    /* Media clock time that is pts 0. */
    void setOrigin(double time);

    /* Mixer thread: interleaved stereo, kAudioBlock frames. */
    void push(const float *samples, std::uint32_t frames, double time);

private:
    void drain();

    PacketCallback m_onPacket;
    StreamInfo m_info;
    AVCodecContext *m_codec = nullptr;
    AVFrame *m_frame = nullptr;
    AVPacket *m_packet = nullptr;
    std::atomic<bool> m_haveOrigin{false};
    std::atomic<double> m_origin{0};
    std::int64_t m_nextPts = INT64_MIN;
};

} // namespace flux::broadcaster::media
