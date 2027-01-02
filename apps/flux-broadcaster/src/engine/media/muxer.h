#pragma once

/* One output: a file or a network stream (FFmpeg avformat), fed with the
 * shared encoders' packets on its own thread.
 *
 * - It starts on a video keyframe; its timestamps count from there.
 * - It carries one video stream and one or more audio streams.
 * - A file can be split by length or size: the next one starts at the first
 *   keyframe past the limit, with no sample lost between the two.
 * - A stream can be delayed: nothing is sent, and no connection is made,
 *   until the first packet is that old.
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
#include <vector>

struct AVFormatContext;

namespace flux::broadcaster::media {

struct MuxerSettings {
    std::string url;    /* file path, rtmp(s)://, srt://, rist:// or a WHIP endpoint */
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
    double delaySeconds = 0;     /* every packet is sent this much later */
    /* Files only: a new file past this length or size (0: no limit). Both
     * calls come on the muxer's thread. */
    double splitSeconds = 0;
    std::int64_t splitBytes = 0;
    std::function<std::string()> nextUrl;                /* the next file's */
    std::function<void(const std::string &)> fileDone;   /* a file is complete */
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
    double delayLeft = 0;           /* a delayed stream's, before it sends */
    std::string file;               /* the one being written (split files) */
};

class Muxer {
public:
    Muxer(MuxerSettings settings, StreamInfo video, std::vector<StreamInfo> audio,
          std::function<void()> requestKeyframe);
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
    /* push() past the delay. m_mutex held. */
    void deliver(const PacketPtr &packet);
    bool splitting() const { return m_settings.splitSeconds > 0 || m_settings.splitBytes > 0; }
    bool writeSplitting(const PacketPtr &packet);
    bool flushSplitAudio(std::int64_t before);
    bool writeVideo(const PacketPtr &packet);
    /* The next file, from the keyframe at the head of the held video. */
    bool rotate();
    void completeFile();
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
    std::vector<StreamInfo> m_audio;
    std::function<void()> m_requestKeyframe;

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<PacketPtr> m_queue;
    std::deque<PacketPtr> m_delayed; /* not old enough yet */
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
    std::int64_t m_videoEnd = INT64_MIN;
    std::vector<std::int64_t> m_audioEnd;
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
    std::vector<std::int64_t> m_lastAudioDts;
    std::string m_url;                   /* the file or address in use */
    std::deque<PacketPtr> m_splitAudio;  /* ahead of the video written */
    /* A cut under way: the video from its keyframe waits until the audio of
     * every track has got that far. */
    std::deque<PacketPtr> m_cutVideo;
    std::uint32_t m_cutReached = 0; /* bit n: audio stream n has */
    std::int64_t m_videoLast = INT64_MIN; /* latest pts written */
    std::int64_t m_fileBytes = 0;
    double m_secondsBefore = 0;           /* in the files before this one */
    std::int64_t m_windowStart = 0;
    std::int64_t m_windowBytes = 0;
    int m_retries = 0; /* attempts since the last connection */

    mutable std::mutex m_statsMutex;
    MuxerStats m_stats;
};

} // namespace flux::broadcaster::media
