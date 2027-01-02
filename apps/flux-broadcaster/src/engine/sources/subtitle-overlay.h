#pragma once

/* A media source's subtitles: the track of the file that plays, and the
 * pictures of its lines, drawn with DirectWrite. Reading and drawing are on
 * a thread of their own, so the engine never waits: at() hands back what is
 * ready, and the next line is drawn before it is due. */

#include "subtitle-embedded.h"

#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace flux::broadcaster::engine {

struct SubtitleSettings {
    bool show = true;
    bool autoLoad = true;  /* a file beside the media file */
    std::string file;      /* a chosen one, over that (not for playlists) */
    std::string encoding = "auto";
    bool embedded = true;  /* the video's own track when there is no file */
    int track = 0;         /* a chosen one, over any file; 0: none */
    std::string font = "Arial";
    double size = 54;      /* pixels of a picture 1080 high, scaled to others */
    bool bold = false, italic = false;
    std::uint32_t color = 0xFFFFFFFF;        /* 0xAARRGGBB */
    std::uint32_t outlineColor = 0xFF000000;
    double outline = 3;    /* as size */
    bool shadow = false;
    bool box = false;      /* a panel behind each line */
    std::uint32_t boxColor = 0x99000000;
    std::string vertical = "bottom"; /* bottom, middle, top */
    std::string align = "center";    /* left, center, right */
    double marginV = 5, marginH = 5; /* percent of the picture */
    double lineSpacing = 1.0;
    double delay = 0;      /* seconds: positive shows them later */
    bool fileStyles = true; /* the file's italic, bold, underline, colours */
    bool operator==(const SubtitleSettings &) const = default;
};

/* A line's picture: BGRA with premultiplied alpha, where it goes. */
struct SubtitleBitmap {
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0, height = 0;
    int x = 0, y = 0;
};

class SubtitleOverlay {
public:
    SubtitleOverlay() = default;
    ~SubtitleOverlay();

    /* Any thread. */
    void setSettings(const SubtitleSettings &settings);
    /* The file that plays now; chosen: the settings' file applies to it.
     * fps: its picture's, for subtitles that count in frames. */
    void setMedia(const std::string &path, bool chosen, double fps);
    /* Engine thread: the line shown at a place of the file (seconds) on a
     * picture of this size; null when there is none, or not drawn yet. */
    std::shared_ptr<const SubtitleBitmap> at(double seconds, std::uint32_t width, std::uint32_t height);

    struct Info {
        std::string file, format, encoding, error;
        int lines = 0;
        std::vector<EmbeddedSubtitle> tracks; /* those inside the video */
        int track = 0;        /* the one of them in use */
        bool reading = false; /* it is still being read */
    };
    Info info() const;

private:
    void wakeLocked(); /* starts the thread when there is work for it */
    void run();

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    bool m_stop = false;
    std::atomic<bool> m_abort{false}; /* what is being read is not wanted any more */
    void publishLocked(std::shared_ptr<SubtitleTrack> track);

    SubtitleSettings m_settings;
    std::string m_media;
    bool m_chosen = true;
    double m_fps = 0;
    bool m_reload = false;

    std::shared_ptr<SubtitleTrack> m_track;
    Info m_info;
    /* Drawn lines by segment, for the size and style now; null: nothing to
     * show for it. */
    std::map<int, std::shared_ptr<const SubtitleBitmap>> m_drawn;
    std::uint64_t m_style = 0; /* counts changes that draw them again */
    std::uint32_t m_width = 0, m_height = 0;
    int m_want[2] = {-1, -1};  /* segments to draw */
};

/* Draws a text as the settings say on a picture of this size (the thread
 * needs COM); null when it cannot. */
std::shared_ptr<const SubtitleBitmap> draw_subtitle(const SubtitleCue &cue, const SubtitleSettings &settings,
                                                    std::uint32_t width, std::uint32_t height);

} // namespace flux::broadcaster::engine
