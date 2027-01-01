#pragma once

/* How a graphic of Flux Motion comes and goes, read from its file (.fxmt,
 * .fxmproj, or packed .fxmp) without Flux Motion. */

#include "../model/project.h"

namespace flux::vision {

/* On its own clock, in seconds: it comes in until `begin`, and from `end` to
 * `length` it goes. All 0: it plays once as it is, or nothing in it moves. */
struct TitleParts {
    double begin = 0, end = 0, length = 0;
    bool any() const { return length > 0; }
    bool operator==(const TitleParts &) const = default;
};
TitleParts title_parts(const QString &path);

/* The same in a clip, in frames of its sequence: where its entrance ends and
 * where its exit begins, as Flux Motion fits them (vision-frame-server.cpp,
 * title_time). Where there is none: the clip's start, its end. */
struct TitleSpan {
    double in = 0, out = 0;
};
TitleSpan title_span(const TitleParts &parts, const Clip &clip, const Rate &rate);

} // namespace flux::vision
