#pragma once

/* One output: a file or a network stream (FFmpeg avformat), fed with the
 * shared encoders' packets on its own thread.
 *
 * - It starts on a video keyframe; its timestamps count from there.
 * - A stream reconnects on its own after a network error (unless told not
 *   to), and continues from the next keyframe.
 * - When the network cannot keep up and more than kMaxQueueSeconds of video
 *   wait, queued video is dropped up to the next keyframe (audio is kept),
 *   and counted as dropped frames.
 * - A file can be paused: what was captured between pause() and resume() is
 *   left out, and the file goes on from the next keyframe with no gap in its
 *   timestamps. The encoders keep running, so other outputs are not touched. */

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
    /* Network only. */
    bool reconnect = true;       /* off: a lost connection ends the output */
    double retrySeconds = 2;     /* waited before each new attempt */
    int maxRetries = 0;          /* attempts in a row; 0: no limit */
    double timeoutSeconds = 10;  /* silence after which the connection is lost */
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
    /* Network only: the video waiting to be sent, as a share of
     * kMaxQueueSeconds (0: keeping up, 1: frames are dropped). */
    double congestion = 0;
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
    /* Files only: leaves out what comes from now until resume(). */
    void pause();
    void resume();
    /* Network only: drops the connection and opens it again. */
    void reconnect();
    MuxerStats stats() const;
    const MuxerSettings &settings() const { return m_settings; }

    static constexpr double kMaxQueueSeconds = 3.0;

private:
    /* push() past the pause: queues the packet, or not. m_mutex held. */
    void accept(const PacketPtr &packet);
    void queue(const PacketPtr &packet);
    void run();
    bool open();
    /* Waits before the next attempt; false when there is to be none. */
    bool waitRetry();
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

    /* Pause (m_mutex). Times are the media clock's, as EncodedPacket::time. */
    enum class Pause { None, Paused, Resuming };
    Pause m_pause = Pause::None;
    double m_pausedAt = 0, m_resumedAt = 0;
    bool m_videoCut = false; /* video is cut in decode order */
    std::deque<PacketPtr> m_resumeAudio; /* waiting for the keyframe */
    /* What was left out so far, taken off the timestamps that follow. */
    std::int64_t m_videoShift = 0, m_audioShift = 0;
    /* End of the last video queued (encoder's time line) and of the last
     * audio (the file's). */
    std::int64_t m_videoEnd = INT64_MIN, m_audioEnd = INT64_MIN;
    std::atomic<bool> m_stopping{false};
    std::atomic<bool> m_abort{false};
    std::atomic<bool> m_restart{false}; /* reconnect() asked */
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
    int m_retries = 0; /* attempts since the last connection */

    mutable std::mutex m_statsMutex;
    MuxerStats m_stats;
};

} // namespace flux::broadcaster::media
