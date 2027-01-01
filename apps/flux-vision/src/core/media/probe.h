#pragma once

/* What a media file is, for the project. */

#include "../model/project.h"

namespace flux::vision {

/* Fills in a MediaItem's name, kind, size, rate, duration and info from its
 * file. False, with what is wrong, for one that cannot be read. */
bool probe_media(const QString &path, MediaItem &item, QString *error);

/* The sounds of a file: an interview may have a microphone in each. */
struct SoundStream {
    int channels = 0;
    bool main = false; /* the one heard when nothing was chosen */
    QString title, language;
    QStringList names; /* of the channels: "FL", "FR", "LFE"; empty: no names */
};
QList<SoundStream> sound_streams(const QString &path);

/* The suffixes an import dialog offers: "*.mp4", ... */
QStringList media_patterns();
bool is_still_suffix(const QString &suffix);

} // namespace flux::vision
