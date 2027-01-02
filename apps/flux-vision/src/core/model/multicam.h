#pragma once

/* A multicam clip as a timeline. One that was opened has a sequence of its
 * own: every camera is a video track of it, its sound an audio track, and
 * what is done there (moved, cut, coloured, a camera more) is what the clip
 * shows wherever it is used. One that was not is only a list of files and when
 * each began. */

#include "edit.h"

namespace flux::vision {

/* Gives it its timeline, if it has none; the sequence's id. */
QString open_multicam(Project &project, const QString &media);

/* After an edit: the cameras follow the tracks. A track that got clips is one
 * more, a track that is gone is one less, and every clip keeps the camera it
 * had, whatever number that is now. */
void update_multicams(Project &project);

/* What a camera (or its sound) has at a second of the multicam clip. */
struct AngleAt {
    const MediaItem *media = nullptr; /* null: nothing there */
    double time = 0;                  /* seconds of that media */
    double speed = 1;
    bool plain = false; /* nothing was done to it: the media's own picture will do */
};
AngleAt angle_at(const Project &project, const MediaItem &multicam, int angle, double seconds, bool video);
/* Whether there is a picture, or a sound, at all. */
bool angle_has(const Project &project, const MediaItem &multicam, int angle, bool video);
/* The camera of a clip: what it shows, or on an audio track what is heard. */
int angle_of(const Clip &clip, bool video);

/* Channels chosen of a multicam clip, by camera: as its file has them. Those
 * of no camera in particular are the one's that is `heard`. */
inline constexpr int kCameraStreams = 1000;
QMap<int, ChannelMap> channels_by_camera(const ChannelMap &map, int heard);
/* Whether any is of a camera in particular. */
bool names_cameras(const ChannelMap &map);

/* Every shot becomes clips of its camera's files. `clips`: these alone; empty:
 * all. How many there were. */
int flatten_multicams(Project &project, Sequence &sequence, const edit::Ids &clips);

} // namespace flux::vision
