#pragma once

/* Subtitles. Text files: SubRip (.srt), WebVTT (.vtt), Advanced SubStation
 * (.ass, .ssa), MicroDVD, SubViewer and MPL2 (.sub, .mpl, .txt), TMPlayer
 * (.txt) and SAMI (.smi). Picture subtitles (VobSub, PGS) are read only as
 * tracks inside a video (subtitle-embedded.h), not as files of their own.
 *
 * Of a file's own styling only italic, bold, underline and colour are kept;
 * its positions and fonts give way to the source's settings. */

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

/* A stretch of a text with a style of its own. */
struct SubtitleSpan {
    std::uint32_t start = 0, length = 0; /* in UTF-16 units of the text */
    bool italic = false, bold = false, underline = false;
    std::uint32_t color = 0; /* 0xAARRGGBB; 0: the settings' */
    bool operator==(const SubtitleSpan &) const = default;
};

/* A picture subtitle's line: rectangles on a canvas of its own. */
struct SubtitlePicture {
    struct Rect {
        int x = 0, y = 0, width = 0, height = 0;
        std::vector<std::uint8_t> runs;     /* (count 1..255, colour index) */
        std::vector<std::uint32_t> palette; /* 0xAARRGGBB, straight alpha */
    };
    int width = 0, height = 0; /* the canvas the rectangles are placed on */
    std::vector<Rect> rects;
};

struct SubtitleCue {
    double start = 0, end = 0; /* seconds of the video */
    std::wstring text;         /* lines apart by \n */
    std::vector<SubtitleSpan> spans;
    std::shared_ptr<const SubtitlePicture> picture; /* in place of the text */
};

struct SubtitleTrack {
    /* In time order, none over another: cues shown together are one. */
    std::vector<SubtitleCue> segments;
    std::string format;   /* "SubRip", "WebVTT", ... */
    std::string encoding; /* what it was read as: "UTF-8", "Windows-1253", ... */

    /* The segment shown at a time, or -1; next: the first one after it (the
     * number of segments when there is none). */
    int at(double seconds, int *next = nullptr) const;
};

/* encoding: "auto", "utf-8", "utf-16le", "utf-16be" or a Windows code page
 * ("1253"). Auto: what the byte order mark says, else UTF-8 when the file is
 * valid UTF-8, else Windows' code page (Greek for text that is not Latin on
 * a Western Windows). fps: the video's, for files that count in frames.
 * Null with `error` set when the file cannot be read or has no cue. */
std::shared_ptr<SubtitleTrack> load_subtitles(const std::string &path, const std::string &encoding, double fps,
                                              std::string &error);

/* The same from bytes; name: the file's, for its extension. */
std::shared_ptr<SubtitleTrack> parse_subtitles(const std::string &bytes, const std::string &name,
                                               const std::string &encoding, double fps, std::string &error);

/* A line in SubStation's markup, as the text of a cue (FFmpeg hands every
 * text track over like this). */
SubtitleCue ass_cue(const std::wstring &body, double start, double end);

/* Cues as the segments of a track: in order, none over another. */
std::vector<SubtitleCue> subtitle_segments(std::vector<SubtitleCue> cues);

/* The subtitle file beside a media file: the same name, or with a language
 * after it (film.el.srt); Greek first. Empty when there is none. */
std::string find_subtitle_file(const std::string &mediaPath);

} // namespace flux::broadcaster::engine
