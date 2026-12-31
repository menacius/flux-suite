#pragma once

/* Media files and network streams through FFmpeg: a file (MP4, MKV, MOV,
 * WebM, ...) or a URL (srt://, rist://, rtmp://, rtsp://, udp://, http(s) and HLS).
 *
 * A thread demuxes and decodes, on the GPU when it can (D3D11VA, on a D3D11
 * device of the engine's adapter: an NV12 BT.709 picture is copied on the
 * GPU into a texture the engine shows as it is; another is read back and
 * uploaded by QueuedVideoSource), and
 * stamps every picture and sound with the media clock time it plays at:
 * a file plays from when it opens (or is restarted), a network stream a
 * buffer's length after it arrives. A file loops or stops at its end, can
 * be paused and sought; a network stream opens again when it drops.
 *
 * A file can wait for the program: it stands ready on its first picture,
 * with the first moments decoded, and starts on the very frame the source
 * comes into the program or the transition to it ends; when it leaves, it
 * plays until the transition is over and then goes back to the start and
 * waits again. A file, or an item of a playlist, may play a section only,
 * from an In to an Out place: the section is then what the source is, its
 * position and length counted from In. The list and the sections can change
 * while it is on air: what plays goes on. A file is also read into memory
 * (unless that is off or it is too large), so playing never waits for the
 * disk. */

#include "queued-video-source.h"
#include "subtitle-overlay.h"

#include <atomic>
#include <condition_variable>

struct AVBufferRef;
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

/* When a file starts playing: when the source opens, when it comes into the
 * program (with the transition), when the transition to it reaches its
 * transition point, or when it is over. It stops when it has left (Always:
 * it does not stop). */
enum class MediaStart { Always, WithProgram, AtTransitionPoint, AfterTransition };

/* What a playlist does at the end of an item: go on and start again after
 * the last (Loop), stop after the last (Once), pick any other (Shuffle),
 * play the same item again (RepeatOne), or stand on its end until the user
 * changes it (Manual). */
enum class PlaylistMode { Loop, Once, Shuffle, RepeatOne, Manual };

/* A file (or URL) and the section of it that plays, in seconds from the
 * file's start; out 0: to its end. Network streams have no section. */
struct MediaItem {
    std::string path;
    double in = 0;
    double out = 0;
    bool operator==(const MediaItem &) const = default;
};

/* What a file has in it, without playing it. */
struct MediaFileInfo {
    bool opened = false;
    double duration = 0; /* seconds; 0: unknown */
    bool video = false, audio = false;
};
MediaFileInfo probe_media(const std::string &path);

struct MediaSettings {
    std::string path;          /* file path or URL */
    double in = 0, out = 0;    /* the section of it that plays, as MediaItem's */
    /* Two or more entries: a playlist, played in turn (instead of path);
     * `loop` then gives way to `playlistMode`. */
    std::vector<MediaItem> playlist;
    PlaylistMode playlistMode = PlaylistMode::Loop;
    bool loop = true;          /* files: start again at the end */
    bool hardware = true;      /* decode on the GPU when the codec allows */
    bool preload = true;       /* files: keep the whole file in memory */
    /* Files: every picture and sound decoded into memory once, on opening,
     * and played from there, with no decoding while it plays (OBS's Preload
     * Video to RAM; a 5 second 1080p60 video takes about 1 GB). */
    bool decodeToMemory = false;
    /* Files with both picture and sound: one of them left out (not decoded;
     * without its sound the source is not in the audio mixer). */
    bool skipVideo = false;
    bool skipAudio = false;
    MediaStart start = MediaStart::Always;
    /* Files: from the beginning each time it comes into the program. Off:
     * it goes on where it was (and a source that waits for the program is
     * held while it is out of it). */
    bool restartOnActive = true;
    /* Files: closed (and its memory freed) while neither the program nor
     * the preview shows it. */
    bool closeWhenInactive = false;
    double bufferSeconds = 0.2; /* network streams: how long after arrival a picture shows */
    SubtitleSettings subtitles; /* files with a picture */
    double speed = 1.0;    /* files: 0.1 to 4 times */
    bool keepPitch = true; /* at another speed, the sound keeps its pitch */
    /* Files: a canvas frame between two of the file's shows a mix of them. */
    FrameBlend frameBlend = FrameBlend::Off;
};

/* The sound of a media source: samples pushed by the decoder thread. */
class MediaAudioInput final : public media::AudioInput {
public:
    std::string status() const override { return "Media"; }
    void pushSamples(const float *samples, std::uint32_t frames, double time) { push(samples, frames, time); }
    void clear() { reset(); }
    void shift(double seconds) { shiftTime(seconds); }
};

class MediaSource final : public QueuedVideoSource {
public:
    /* gpu: the engine's device, for decoded pictures to stay on the GPU;
     * null: they are read back. */
    explicit MediaSource(MediaSettings settings, D3D12Context *gpu = nullptr);
    ~MediaSource() override;

    SourceKind kind() const override { return SourceKind::Media; }
    std::string status() const override;
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    /* The subtitle file in use, or why there is none. */
    SubtitleOverlay::Info subtitles() const { return m_subtitles.info(); }
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }
    void setOnAir(OnAir state, double timeSeconds) override;
    void setInUse(bool inUse) override;
    /* New settings, without a break in what plays: loop, restart, close and
     * start apply at once; hardware decoding and preload open the file again
     * where it is. A new list keeps the item playing, wherever it is in it now;
     * taken off the list while on air, it plays to its end first. A new
     * section of what plays applies at once when the place playing is inside
     * it; else on air from its next pass, off air by going to its start.
     * Any thread. */
    void apply(const MediaSettings &settings);

    /* Playback (files; a network stream only restarts). Any thread. */
    void play();
    void pause();
    /* keepPaused: a paused file goes to the start (or the place) and stays
     * paused. */
    void restart(bool keepPaused = false);
    void seek(double seconds, bool keepPaused = false);
    /* An editor's look at a file that waits for the program (a stinger's
     * video): hold() stands it on the picture at `seconds`; rest() lets it
     * wait at its start again. Neither does anything on air. Any thread. */
    void hold(double seconds);
    void rest();
    /* Playlist: the next or previous item, or item `index`. Any thread. */
    void next();
    void previous();
    void select(int index);

    /* Times are of the section that plays (the whole file without one). */
    struct State {
        double position = 0; /* seconds from the start, of what shows now */
        double duration = 0; /* 0: unknown or live */
        double in = 0;       /* where the section starts in the file */
        double fileDuration = 0; /* the whole file's; 0: unknown or live */
        double fps = 0;      /* the picture's; 0: unknown */
        bool paused = false;
        bool ended = false;
        bool live = false;   /* a network stream */
        bool hasVideo = true, hasAudio = true; /* true until it is open */
        /* What the file holds, whether or not it is played (false until it is open). */
        bool fileVideo = false, fileAudio = false;
        bool waiting = false; /* ready at the start, until the program starts it */
        double preloaded = -1; /* share of the file in memory, 0..1; -1: not kept there */
        double decoded = -1;   /* decodeToMemory: share decoded into memory, 0..1; -1: not decoded so */
        int index = 0;         /* playlist: the item playing; -1: one no longer in it */
        int count = 0;         /* playlist: how many items; 0: not a playlist */
    };
    State state() const;
    bool starting() const override;

    static bool isNetwork(const std::string &path);

private:
    enum class Command { None, Restart, Seek, Pause, Play, Wait, Close, Reload, Item };
    struct Decoder;
    class FileInMemory;
    struct GpuShare;
    struct Decoded;
    /* decodeToMemory: decodes the whole file into `out`; false when a
     * command or stop came, or it does not fit in memory. */
    bool decodeAll(Decoder &decoder, Decoded &out);
    /* Decoder thread: a D3D11VA device for FFmpeg, ours when it can be. */
    AVBufferRef *hardwareDevice();

    void run();
    /* Opens, plays to the end or until a command or stop; returns whether
     * the end of a file was reached. */
    bool playOnce(Decoder &decoder);
    void setStatus(std::string status);
    /* With m_mutex held. While waiting the file's clock stands still at
     * m_waitClock; startLocked() lets it run from `time` on. */
    double clockLocked() const;
    void waitLocked();
    void startLocked(double time);
    /* With m_mutex held: the file is to be closed, nothing shows it. */
    bool closedLocked() const { return !m_network && m_settings.closeWhenInactive && !m_inUse; }
    bool playlistLocked() const { return m_items.size() > 1; }
    /* With m_mutex held: the item to play now. */
    void openItemLocked(int index);
    /* With m_mutex held: the subtitles are those of what plays. */
    void subtitleMediaLocked();
    /* With m_mutex held, as a pass starts: the item's section as it is set now. */
    void takeSectionLocked();
    /* With m_mutex held: the files and sections as set now. */
    void changeItemsLocked(std::vector<MediaItem> items);
    /* With m_mutex held: seconds from the file's start, of what shows now, and
     * of the section's end (0: unknown). */
    double placeLocked() const;
    double endLocked() const;
    /* With m_mutex held: paused, or playing only until the picture of the
     * place a paused file was sought to has been shown. */
    bool pausedLocked() const { return m_paused || m_pauseAt > 0; }
    /* With m_mutex held: the item after the one playing, or -1 at the end of
     * a playlist that stops there. */
    int nextItemLocked();
    int previousItemLocked();

    /* With m_mutex held: times here (the section, the length, the place) are
     * in played seconds, the file's divided by this. */
    double m_speed = 1.0;
    bool m_speedChanged = false; /* opened again for it */
    void changeSpeedLocked(const MediaSettings &settings);
    void blendLocked();

    MediaSettings m_settings;
    std::atomic<bool> m_network;
    std::shared_ptr<MediaAudioInput> m_audio = std::make_shared<MediaAudioInput>();
    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    Command m_command = Command::None;
    double m_seekTo = 0;
    std::vector<MediaItem> m_items; /* the playlist, or the one file */
    int m_item = 0;         /* the item playing; detached: the one to play next */
    bool m_detached = false; /* what plays is no longer in m_items */
    /* What plays: the path is changed by the decoder thread only. */
    MediaItem m_playing;
    bool m_onAir = false;   /* in the program, coming into it or leaving it */
    int m_target = 0;       /* Command::Item: the one to play */
    bool m_advance = false; /* open m_item at once */
    std::vector<int> m_history; /* shuffled items played, for previous() */
    bool m_paused = false;
    bool m_ended = false;
    std::string m_status = "Opening";
    std::string m_info;
    double m_duration = 0;
    double m_fps = 0;
    /* Media clock time of the stream's first timestamp, and that timestamp. */
    double m_base = 0;
    double m_startPts = 0;
    double m_pausedPosition = 0;
    bool m_waiting = false;
    double m_waitClock = 0;
    bool m_started = false; /* the program has started it (m_settings.start) */
    bool m_opensHeld = sources_held(); /* waits for the program's window (g_sourcesHeld) */
    /* With m_mutex held: a file that opens now stands at its start until it is started. */
    bool waitsLocked() const
    {
        return !m_network && !m_started && (m_settings.start != MediaStart::Always || m_opensHeld);
    }
    bool m_inUse = false;
    bool m_hasVideo = true, m_hasAudio = true;
    bool m_fileVideo = false, m_fileAudio = false;
    bool m_resume = false; /* opened again where it was */
    double m_audioEnd = 0;  /* seconds from the file's start, of the sound handed over */
    bool m_keepPaused = false; /* pause again after the restart or seek asked for */
    double m_pauseAt = -1;     /* that pause is to come: when; -1: none */
    double m_pauseAtPosition = 0; /* and where in the file, seconds */
    bool m_looking = false;    /* held on a picture by hold(): not ready to start */
    double m_waitAt = 0;       /* where Command::Wait stands it, seconds from the section's start */
    bool m_held = false; /* paused for being out of the program, not by the user */
    std::shared_ptr<FileInMemory> m_memory;
    std::shared_ptr<Decoded> m_decoded; /* decodeToMemory: the file, decoded */
    double m_decodedShare = -1;
    /* Decoder thread: the D3D11 device decoded pictures are copied on. */
    D3D12Context *m_d3d12 = nullptr;
    std::unique_ptr<GpuShare> m_share;
    bool m_shareFailed = false;

    SubtitleOverlay m_subtitles;
    bool m_still = false; /* no moving picture: subtitles go by the clock */
    /* Engine thread: the line's texture, and this frame's picture with it. */
    ComPtr<ID3D12Resource> m_line;
    std::shared_ptr<const SubtitleBitmap> m_lineShown;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_lineRetired;
    RGHandle m_composed;
    std::uint64_t m_composedFrame = 0;
};

} // namespace flux::broadcaster::engine
