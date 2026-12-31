#pragma once

/* What a media file is, for the project. */

#include "../model/project.h"

namespace flux::vision {

/* Fills in a MediaItem's name, kind, size, rate, duration and info from its
 * file. False, with what is wrong, for one that cannot be read. */
bool probe_media(const QString &path, MediaItem &item, QString *error);

/* The suffixes an import dialog offers: "*.mp4", ... */
QStringList media_patterns();
bool is_still_suffix(const QString &suffix);

} // namespace flux::vision
