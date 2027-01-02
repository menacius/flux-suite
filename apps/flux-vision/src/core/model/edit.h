#pragma once

/* The edits a sequence takes, as Premiere's: overwrite and insert, razor,
 * trims (normal, ripple, roll), slip, slide, rate stretch, lift and extract.
 *
 * Each one leaves the sequence whole: the clips of a track in order and none
 * over another, and every transition on the cut it belongs to. Locked tracks
 * are never touched. An edit that has no room does as much of it as there is,
 * and says how much. */

#include "project.h"

#include <QSet>

#include <optional>

namespace flux::vision::edit {

using Ids = QSet<qint64>;

enum class Edge { Start, End };
enum class Trim { Normal, Ripple, Roll };

/* How far, in frames, the media of a clip goes on before its start and after
 * its end. Stills go on for ever (kEndless). */
inline constexpr qint64 kEndless = qint64(1) << 40;
struct Handles {
    qint64 before = kEndless, after = kEndless;
};
Handles handles(const Project &project, const Sequence &sequence, const Clip &clip);

/* The clips with those they are linked to. */
Ids linked(const Sequence &sequence, const Ids &clips);

/* Empties a part of a track, cutting the clips across its ends. */
void clear(Project &project, Sequence &sequence, Track &track, qint64 from, qint64 to);
/* Room at a place: on the tracks that follow ripple edits, and `tracks`. */
void open_gap(Project &project, Sequence &sequence, qint64 at, qint64 length, const Ids &tracks);
/* Takes the time from..to away. `tracks`: those whose content goes; empty:
 * every one that follows ripple edits. */
void extract(Project &project, Sequence &sequence, qint64 from, qint64 to);
/* The gap of a track there closes, on every track that follows. */
bool close_gap(Project &project, Sequence &sequence, qint64 track, qint64 at);

/* Clips placed on their tracks (their start and length set): over what is
 * there, or making room for themselves at the first one's start. */
struct Placed {
    qint64 track = 0;
    Clip clip;
};
Ids place(Project &project, Sequence &sequence, QList<Placed> clips, bool insert);
/* The next audio track under that one with nothing from start to end; a new
 * one when there is none. */
qint64 free_row_after(Project &project, Sequence &sequence, qint64 track, qint64 start, qint64 end);

/* Cuts at a frame: the clips given, or those of `tracks`. The right halves of
 * linked clips are linked to each other. Returns the new clips. */
Ids razor(Project &project, Sequence &sequence, qint64 frame, const Ids &clips);
/* Whether it would cut this track there. */
bool razors(const Track &track, qint64 frame, const Ids &clips);

/* Moves clips in time and across tracks (by rows, up is positive for video and
 * down for audio). Returns whether anything moved. */
bool move(Project &project, Sequence &sequence, const Ids &clips, qint64 by, int videoRows, int audioRows,
          bool insert);
void remove(Project &project, Sequence &sequence, const Ids &clips, bool ripple);

/* Moves an edge; `by` below 0 is earlier. Returns how far it went. */
qint64 trim(Project &project, Sequence &sequence, qint64 clip, Edge edge, qint64 by, Trim mode, bool withLinked);
/* What is shown in the clip moves, not the clip: by later in the media. */
qint64 slip(Project &project, Sequence &sequence, const Ids &clips, qint64 by);
/* The clip moves between its neighbours, which make up for it. */
qint64 slide(Project &project, Sequence &sequence, qint64 clip, qint64 by);
/* The edge moves and the clip plays faster or slower to fit. */
qint64 stretch(Project &project, Sequence &sequence, qint64 clip, Edge edge, qint64 by, bool withLinked);
void set_speed(Project &project, Sequence &sequence, const Ids &clips, double speed, bool reverse, bool ripple);

/* On a cut of the track near `at` (within `reach` frames). align: 0 across the
 * cut, 1 starting there, -1 ending there. Returns the transition, 0: none. */
qint64 add_transition(Project &project, Sequence &sequence, qint64 track, qint64 at, const QString &kind,
                      qint64 length, int align, qint64 reach);
/* Its length changes by moving one end; the other stays, or both do. */
void resize_transition(Sequence &sequence, qint64 transition, qint64 before, qint64 after);

/* What a clip fades in or out with, all by itself: none when nothing is there,
 * or when the cut there has a transition between two clips (`shared`). */
const Transition *fade_of(const Track &track, qint64 clip, Edge edge, bool *shared = nullptr);
/* Sets it, 0 takes it away; `kind` is for a new one; its curve stays when none
 * is given. Returns how long it came
 * to be: the two fades of a clip never meet. */
qint64 set_fade(Project &project, Sequence &sequence, qint64 clip, Edge edge, qint64 length, const QString &kind,
                std::optional<double> curve = {});

/* The clip right beside a fade's own, on its other side; 0: none. */
qint64 beside_fade(const Track &track, const Transition &fade);
/* A fade becomes a transition with the clip beside it, together with that
 * one's own fade there; and a transition the two fades it stands for. Each
 * keeps what it is and its length. Returns whether it could. */
bool join_fade(Sequence &sequence, qint64 transition);
bool part_transition(Project &project, Sequence &sequence, qint64 transition);

/* Sorts the tracks and puts the transitions back on their cuts. */
void settle(Sequence &sequence);

/* Cuts, clip edges, markers and the ends of the in and out range. */
QList<qint64> snap_points(const Sequence &sequence, const Ids &leaveOut);

/* A new sequence with so many empty tracks. */
Sequence make_sequence(Project &project, const QString &name, int width, int height, Rate rate, int video, int audio);
qint64 add_track(Project &project, Sequence &sequence, bool video);
/* "V1" at the bottom, "A1" at the top of the audio. */
void name_tracks(Sequence &sequence);

} // namespace flux::vision::edit
