#pragma once

/* Automatic editing. The parts that decide work on times only, and give a list
 * of what to show when; the parts that edit turn it into cuts of a sequence,
 * which are then clips like any others. */

#include "../model/edit.h"
#include "listen.h"

#include <QStringList>

#include <cstdint>

namespace flux::vision {

/* What is seen of a file, and whether its camera moves, is known by steps of
 * so many seconds. */
inline constexpr double kLookStep = 0.5;

/* What is shown from a time on. */
struct Pick {
    double start = 0;
    int angle = 0;
    bool operator==(const Pick &) const = default;
};

struct CameraPlan {
    enum class By {
        Speaker, /* whoever talks is shown */
        Music,   /* a cut on every so many beats */
        Pace,    /* a cut every so often, where it is quieter */
        Still,   /* as Pace, and away from a camera as soon as it moves */
    };
    By by = By::Speaker;
    double shortest = 2.5; /* seconds a picture stays, at least */
    double longest = 14;   /* and at most, when there is another to go to */
    double lead = 0.25;    /* Speaker: cuts so much before the voice begins */
    double reaction = 0.25; /* Speaker: how often a long answer is broken by a listener or a wide picture, 0..1 */
    int beatsEach = 4;     /* Music */
    /* An angle for each speaker: those that show them alone. */
    std::vector<std::vector<int>> shows;
    std::vector<int> wide; /* angles that show everybody, from afar */
    std::vector<int> close; /* those of one face */
    int favour = 0;         /* more of the close ones (1), of the wide ones (-1), or a mix */
    bool onlyClose = false; /* Still: a close one all the time, another only while those move */
    /* When each angle's camera moves, by kLookStep, from the clip's start:
     * nothing is cut to one that does. Empty: it does not matter. */
    std::vector<std::vector<bool>> moving;
    int angles = 0;
    std::uint32_t seed = 1; /* another gives another edit of the same taste */
};

/* length: seconds. speakers: speaking() of each speaker's microphone; level:
 * of the whole (Pace); beats: Music. The first one starts at 0. */
std::vector<Pick> plan_cameras(const CameraPlan &plan, double length, const std::vector<std::vector<bool>> &speakers,
                               const std::vector<float> &level, const Beats &beats);

/* Cuts a clip at the picks (their times from the clip's start on the
 * sequence) and sets the angle of a multicam clip, or the camera of a virtual
 * set or graphic (`cameras`: their ids, the angles). Returns the clips. */
edit::Ids apply_cameras(Project &project, Sequence &sequence, qint64 clip, const std::vector<Pick> &picks,
                        const QStringList &cameras = {});

/* Takes the quiet parts out: times from the sequence's start. */
int remove_quiet(Project &project, Sequence &sequence, const std::vector<Span> &quiet);

/* How good a file's picture is, twice a second: 0..1 for sharpness, light and
 * some movement, but not a shaking camera. */
std::vector<float> look(const QString &path, double duration, const std::atomic<bool> *stop = nullptr);

struct Source {
    QString media;
    double duration = 0;
    std::vector<float> look; /* may be empty */
    bool still = false;
};
struct MontageShot {
    QString media;
    double in = 0, length = 0;
};
/* The best of the sources cut to music (or to a pace): each one is shown, in
 * the order given, until there is enough. fast: 0..1. */
std::vector<MontageShot> plan_montage(const std::vector<Source> &sources, const Beats &beats, double length, double fast,
                                std::uint32_t seed);

} // namespace flux::vision
