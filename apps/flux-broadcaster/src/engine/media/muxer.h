#pragma once

/* One output: a file or a network stream (FFmpeg avformat), fed with the
 * shared encoders' packets on its own thread.
 *
 * - It starts on a video keyframe; its timestamps count from there.
 * - A stream reconnects on its own after a network error, and continues
 *   from the next keyframe.
 * - When the network cannot keep up and more than kMaxQueueSeconds of video
 *   wait, queued video is dropped up to the next keyframe (audio is kept),
 *   and counted as dropped frames. */

#include "packet.h"

#include <atomic>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

struct AVFormatContext;

namespace flux::broadcaster::media {

struct MuxerSettings {
    std::string url;    /* file path, rtmp(s)://, srt:// or a WHIP endpoint */
    std::string format; /* FFmpeg muxer: flv, matroska, mp4, mpegts, hls, whip */
    bool network = false;
    /* Muxer options (FFmpeg names), e.g. WHIP's "authorization" or HLS's
     * "hls_time". */
    std::map<std::string, std::string> options;
};

enum class MuxerState { Connecting, Active, Reconnecting, Failed, Stopped };

struct MuxerStats {
    MuxerState state = MuxerState::Connecting;
    std::string error;
    std::int64_t bytes = 0;
    double kbps = 0;                /* over the last second */
    std::uint64_t frames = 0;       /* video frames written */
    std::uint64_t droppedFrames = 0;
    std::uint32_t reconnects = 0;
    double seconds = 0;             /* duration written */
};

class Muxer {
public:
    Muxer(MuxerSettings settings, StreamInfo video, StreamInfo audio, std::function<void()> requestKeyframe);
    /* Finishes the file (or closes the connection) and returns. */
    ~Muxer();
    /* The same, leaving stats() readable: the final state and error. */
    void finish();

    Muxer(const Muxer &) = delete;
    Muxer &operator=(const Muxer &) = delete;

    void push(const PacketPtr &packet);
    MuxerStats stats() const;
    const MuxerSettings &settings() const { return m_settings; }

    static constexpr double kMaxQueueSeconds = 3.0;

private:
    void run();
    bool open();
    void close(bool trailer);
    bool write(const PacketPtr &packet);
    bool writePacket(const EncodedPacket &packet);
    void setState(MuxerState state, std::string error = {});
    static int interrupt(void *opaque);

    MuxerSettings m_settings;
    StreamInfo m_video;
    StreamInfo m_audio;
    std::function<void()> m_requestKeyframe;

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<PacketPtr> m_queue;
    bool m_dropUntilKeyframe = false;
    std::atomic<bool> m_stopping{false};
    std::atomic<bool> m_abort{false};
    /* steady_clock ms after which network calls give up; 0: no deadline */
    std::atomic<std::int64_t> m_abortAtMs{0};
    std::thread m_thread;

    /* Writer thread */
    AVFormatContext *m_context = nullptr;
    bool m_waitKeyframe = true;
    std::deque<PacketPtr> m_heldAudio; /* audio that arrived before the first keyframe */
    bool m_haveOffset = false;
    std::int64_t m_videoOffset = 0; /* video time base */
    std::int64_t m_audioOffset = 0; /* audio time base */
    std::int64_t m_lastVideoDts = INT64_MIN;
    std::int64_t m_lastAudioDts = INT64_MIN;
    std::int64_t m_windowStart = 0;
    std::int64_t m_windowBytes = 0;

    mutable std::mutex m_statsMutex;
    MuxerStats m_stats;
};

} // namespace flux::broadcaster::media
