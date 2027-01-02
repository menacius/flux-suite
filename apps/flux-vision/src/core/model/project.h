#pragma once

/* A Flux Vision project: the media, and the sequences made of them.
 *
 * Everything is a value. The lists are Qt's shared ones, so a copy of a whole
 * project costs next to nothing: the undo history keeps copies, and the render
 * threads work on a copy while the interface edits its own.
 *
 * Time on a sequence is in whole frames of the sequence. Time in a media file
 * is in seconds. A clip's keyframes are in seconds of its media, so trimming a
 * clip leaves them on the picture they were set on. */

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>

namespace flux::vision {

struct Rate {
    int num = 25, den = 1;
    double fps() const { return den ? double(num) / den : 25.0; }
    double seconds(qint64 frames) const { return num ? double(frames) * den / num : 0.0; }
    qint64 frames(double seconds) const;      /* the nearest */
    qint64 framesFloor(double seconds) const; /* the one showing then */
    bool operator==(const Rate &) const = default;
    /* 29.97 as 30000/1001, and so on. */
    static Rate of(double fps);
};

/* ---- values that move ---- */

enum class Ease { Linear, Hold, Smooth, Start, End }; /* Start, End: slow there only */

struct Key {
    double time = 0; /* seconds of the media */
    double value = 0;
    Ease ease = Ease::Linear; /* from this one to the next */
    bool operator==(const Key &) const = default;
};

struct Param {
    double value = 0;
    QList<Key> keys; /* in order of time; empty: value, always */

    Param() = default;
    Param(double v) : value(v) {}
    bool animated() const { return !keys.isEmpty(); }
    double at(double time) const;
    void set(double time, double value); /* a key there when it is animated */
    void addKey(double time, double value, Ease ease = Ease::Smooth);
    bool removeKey(double time);
    bool operator==(const Param &) const = default;
};

struct Effect {
    qint64 id = 0;
    QString kind;
    bool enabled = true;
    QMap<QString, Param> params;
    QMap<QString, QString> text; /* "file", "path", "state" */
    bool operator==(const Effect &) const = default;
};

/* ---- media ---- */

enum class MediaKind { File, Image, Color, Bars, Adjustment, Sequence, Multicam, Title, VirtualSet, Text };
const char *media_kind_id(MediaKind kind);
MediaKind media_kind_from_id(const QString &id);

/* One camera of a multicam clip. offset: the time of the multicam clip at
 * which this file's first frame is. Of one with a timeline of its own (its
 * `sequence`), the tracks say it instead: media is empty then. */
struct Angle {
    QString media;
    QString name;
    double offset = 0;
    qint64 video = 0, audio = 0; /* its tracks there; 0: none */
    bool operator==(const Angle &) const = default;
};

struct Marker {
    qint64 id = 0;
    qint64 frame = 0;
    qint64 length = 0;
    QString name, comment, color;
    bool operator==(const Marker &) const = default;
};

struct MediaItem {
    QString id;
    QString name;
    MediaKind kind = MediaKind::File;
    QString bin; /* the folder it is in: "a/b", or empty */
    QString label;
    QString path;     /* File, Image; Title: its .fxmt or .fxmp, if it has one */
    QString sequence; /* Sequence: which one; Multicam: its timeline, if it was opened */
    QList<Angle> angles;
    int width = 0, height = 0;
    double fps = 0;
    double duration = 0; /* seconds; 0: as long as it is asked to be */
    bool video = false, audio = false;
    QString info;     /* "H.264 1920×1080 25 fps" */
    double start = 0; /* the file's own timecode, seconds; below 0: none */
    double in = -1, out = -1; /* the source monitor's marks; below 0: none */
    /* Color: "color". Title: "title" (its id in Flux Motion's store),
     * "template". VirtualSet: "set". */
    QMap<QString, QString> settings;

    bool still() const { return duration <= 0; }
    bool operator==(const MediaItem &) const = default;
};

/* ---- sequences ---- */

struct Clip {
    qint64 id = 0;
    QString media;
    QString name;   /* empty: the media's */
    QString label;
    qint64 start = 0, length = 0;
    double in = 0;  /* seconds of the media at `start` */
    double speed = 1;
    bool reverse = false; /* `in` is then the end it plays back from */
    bool enabled = true;
    qint64 link = 0; /* clips of the same link are chosen and moved together */
    int angle = 0;   /* Multicam */
    /* "x", "y", "scale", "scale_x", "rotation", "anchor_x", "anchor_y",
     * "opacity", "crop_left"..., "volume", "pan": what is not here is as
     * clip_param_default says. */
    QMap<QString, Param> params;
    QList<Effect> effects;
    /* "blend"; Title: "text.<layer>", "camera", "place.<layer>"; VirtualSet:
     * its source's settings, places as "place.<id>" (a track's id). Text:
     * "text" and how it looks (render/text-picture.h). */
    QMap<QString, QString> settings;

    qint64 end() const { return start + length; }
    double mediaTime(double frame, const Rate &rate) const
    {
        return in + (reverse ? -1.0 : 1.0) * (frame - double(start)) * rate.seconds(1) * speed;
    }
    double param(const QString &name, double time) const;
    Param paramOf(const QString &name) const;
    bool operator==(const Clip &) const = default;
};
double clip_param_default(const QString &name);

/* Which of a file's channels are heard on the left and on the right: the
 * setting "channels" of a media item, and of a clip in its place. Written
 * "0.0+0.1;1.0", each channel as its sound stream and its number there; those
 * of a side are heard together, at their mean.
 *
 * Of a sequence, the stream is an audio track's id (0: all of them) and the
 * channel its left (0) or right (1); the tracks add up, as they do in it. Of a
 * multicam clip, the streams of its first camera are 1000, 1001…, of its second
 * 2000…; below 1000, of the one that is heard. The cameras add up too. Of a
 * graphic, 0.0 and 0.1. Not set: as the file's main sound is, or the sequence. */
struct ChannelRef {
    int stream = 0, channel = 0;
    bool operator==(const ChannelRef &) const = default;
};
struct ChannelMap {
    bool set = false;
    QList<ChannelRef> sides[2];
    bool operator==(const ChannelMap &) const = default;
};
ChannelMap channel_map(const QString &text);
QString channel_text(const ChannelMap &map);

/* When a graphic of Flux Motion has to be gone, in seconds of its own clock: the
 * clip's end, or where that was before the clip was cut in two. */
inline double title_until(const Clip &clip, const Rate &rate)
{
    if (const QString set = clip.settings.value(QStringLiteral("until")); !set.isEmpty())
        return set.toDouble();
    return clip.reverse ? 0 : clip.mediaTime(double(clip.end()), rate);
}

/* On the cut between two clips of a track, or at the end of one alone. */
struct Transition {
    qint64 id = 0;
    QString kind;
    qint64 left = 0, right = 0; /* the clips; 0: none on that side */
    qint64 at = 0;              /* the cut */
    qint64 before = 0, after = 0; /* frames on each side of it */
    /* A fade of one clip, to or from nothing, whatever is beside it. */
    bool alone = false;
    /* -100..100: 0 goes evenly; more is sooner there, and for a fade out, that
     * it stays longer: the picture or the sound is fuller all along. */
    double curve = 0;
    /* How far it is, 0 to 1, when `t` of its time has passed. */
    double through(double t) const;
    QMap<QString, double> values;
    qint64 start() const { return at - before; }
    qint64 end() const { return at + after; }
    bool operator==(const Transition &) const = default;
};

struct Track {
    qint64 id = 0;
    QString name;
    bool video = true;
    bool locked = false;
    bool hidden = false; /* video: not shown */
    bool mute = false, solo = false;
    bool sync = true;    /* moves along with ripple edits elsewhere */
    bool target = true;  /* where a source is put, and what razor and keys act on */
    double volume = 0;   /* dB */
    double pan = 0;      /* -100..100 */
    int height = 0;      /* of the row; 0: the usual */
    QList<Clip> clips;   /* in order, none over another */
    QList<Transition> transitions;
    QList<Effect> effects; /* audio */

    int indexAt(qint64 frame) const;
    const Clip *clipAt(qint64 frame) const;
    const Clip *find(qint64 clip) const;
    Clip *find(qint64 clip);
    qint64 end() const { return clips.isEmpty() ? 0 : clips.last().end(); }
    bool operator==(const Track &) const = default;
};

/* Words said at a time; over everything when the sequence shows them. */
struct Caption {
    qint64 id = 0;
    qint64 start = 0, length = 0;
    QString text;
    qint64 end() const { return start + length; }
    bool operator==(const Caption &) const = default;
};

struct Sequence {
    QString id;
    QString name;
    int width = 1920, height = 1080;
    Rate rate;
    QList<Track> tracks; /* video from the bottom up, then audio from the top down */
    QList<Marker> markers;
    qint64 in = -1, out = -1;
    double volume = 0; /* the master's, dB */
    QList<Effect> effects; /* the master's */
    QList<Caption> captions; /* in order, none over another */
    QMap<QString, QString> captionLook; /* render/text-picture.h */
    bool captionsShown = true;

    const Caption *captionAt(qint64 frame) const;
    qint64 length() const;
    const Track *track(qint64 id) const;
    Track *track(qint64 id);
    const Clip *clip(qint64 id, const Track **on = nullptr) const;
    Clip *clip(qint64 id, Track **on = nullptr);
    QList<int> rows(bool video) const; /* the places in `tracks` */
    bool operator==(const Sequence &) const = default;
};

struct Project {
    QString name;
    QList<MediaItem> media;
    QStringList bins;
    QList<Sequence> sequences;
    QString current; /* the sequence open */
    qint64 nextId = 1;

    qint64 newId() { return nextId++; }
    const MediaItem *item(const QString &id) const;
    MediaItem *item(const QString &id);
    const Sequence *sequence(const QString &id) const;
    Sequence *sequence(const QString &id);
    Sequence *active() { return sequence(current); }
    const Sequence *active() const { return sequence(current); }
    /* Whether showing `inner` in `outer` would show a sequence in itself. */
    bool nests(const QString &outer, const QString &inner) const;
    /* A nested sequence, a multicam clip: as long as what is in it. */
    double durationOf(const MediaItem &item) const;

    QJsonObject toJson(const QString &folder = {}) const;
    static bool fromJson(const QJsonObject &json, Project &project, QString *error, const QString &folder = {});
    bool operator==(const Project &) const = default;
};

inline constexpr const char *kProjectSuffix = "fxvp";

/* The project as a file. Files beside it are also kept by their place next to
 * it, so a folder that is moved whole still opens. */
bool save_project(const QString &path, const Project &project, QString *error);
bool load_project(const QString &path, Project &project, QString *error);

QString new_uuid();
/* "01:02:03:04", with ; before the frames for drop frame rates. */
QString timecode(qint64 frame, const Rate &rate);
/* Of what was typed: a timecode, "+12" frames, or plain digits read from the
 * right as Premiere does. -1: not a time. */
qint64 parse_timecode(const QString &text, const Rate &rate, qint64 now);

} // namespace flux::vision
