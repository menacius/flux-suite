#pragma once

/* A small copy of a video, every picture by itself (Motion JPEG), for editing
 * files that are heavy to read. The export never uses it. */

#include "look.h"

namespace flux::vision {

bool make_proxy(const QString &path, const QString &to, int height, double fps, double duration, const Watch &watch, QString *error);

} // namespace flux::vision
