#pragma once

/* Audio from the mixer's master blocks: AAC-LC (FFmpeg's native encoder)
 * or Opus (libopus, for WebRTC).
 *
 * Timestamps count samples from the origin the video encoder sets with its
 * first frame, so audio and video share time zero. Blocks before the origin
 * are dropped. The mixer's blocks are re-cut to the codec's frame size
 * (AAC 1024, Opus 960). */

#include "packet.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace flux::broadcaster::media {

class AudioEncoder {
public:
    /* codec: "aac" or "opus". Throws std::runtime_error. */
    /* track: which audio stream of its outputs the packets are. */
    AudioEncoder(const std::string &codec, std::uint32_t bitrateKbps, PacketCallback onPacket, int track = 0);
    ~AudioEncoder();

    AudioEncoder(const AudioEncoder &) = delete;
    AudioEncoder &operator=(const AudioEncoder &) = delete;

    const StreamInfo &info() const { return m_info; }

    /* Media clock time that is pts 0. */
    void setOrigin(double time);

    /* Mixer thread: interleaved stereo. */
    void push(const float *samples, std::uint32_t frames, double time);

private:
    void encodeFrame();
    void drain();

    PacketCallback m_onPacket;
    int m_track = 0;
    StreamInfo m_info;
    AVCodecContext *m_codec = nullptr;
    AVFrame *m_frame = nullptr;
    AVPacket *m_packet = nullptr;
    bool m_planar = true;
    std::uint32_t m_frameSize = 0;
    std::atomic<bool> m_haveOrigin{false};
    std::atomic<double> m_origin{0};
    /* Interleaved samples waiting for a whole codec frame; m_pendingPts is
     * the pts of the first of them. */
    std::vector<float> m_pending;
    std::int64_t m_pendingPts = INT64_MIN;
};

} // namespace flux::broadcaster::media
