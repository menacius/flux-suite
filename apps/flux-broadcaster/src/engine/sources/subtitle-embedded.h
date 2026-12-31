#pragma once

/* The subtitle tracks inside a video (MKV, MP4, TS, ...): text ones and
 * picture ones (PGS, DVD, DVB, XSUB). The file is opened a second time and
 * read through for them, a few packets at a call, so the thread that reads
 * can draw lines in between. Closed captions within the picture's own stream
 * are not read. */

#include "subtitles.h"

#include <atomic>

namespace flux::broadcaster::engine {

struct EmbeddedSubtitle {
    int number = 0; /* among the file's subtitle tracks, from 1 */
    int stream = -1;
    std::string language, title, format; /* ISO 639 code, may be empty */
    bool picture = false, forced = false, preferred = false;
};

class EmbeddedSubtitles {
public:
    EmbeddedSubtitles() = default;
    ~EmbeddedSubtitles();
    EmbeddedSubtitles(const EmbeddedSubtitles &) = delete;
    EmbeddedSubtitles &operator=(const EmbeddedSubtitles &) = delete;

    /* False when the file cannot be opened. abort: stops a read that waits. */
    bool open(const std::string &path, const std::atomic<bool> *abort);
    const std::vector<EmbeddedSubtitle> &tracks() const { return m_tracks; }
    /* The one to show by itself: Greek, else the file's default, else the
     * first; 0 when there is none. */
    int automatic() const;
    /* Starts on a track (its number); false when it cannot be decoded. */
    bool choose(int number);
    /* Reads on; false once the file is through. */
    bool read(int packets);
    /* What has been read so far, as a track. */
    std::shared_ptr<SubtitleTrack> track() const;
    void close();

private:
    struct State;
    void decode();

    State *m_state = nullptr;
    std::vector<EmbeddedSubtitle> m_tracks;
    std::vector<SubtitleCue> m_cues;
    std::string m_format;
    bool m_picture = false;
};

} // namespace flux::broadcaster::engine
