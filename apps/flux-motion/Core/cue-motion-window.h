/* The part of a cue persistence handover in which something actually moves.
 *
 * Held layers are frozen during a cue change, so the time the timeline spends
 * on their animation is dead air. Playback only runs from the first to the last
 * moment at which a changing layer moves, read from the authored times. */
#pragma once

#include <algorithm>

namespace fxm::cue_motion {

constexpr double kEpsilon = 1e-6;
/* Long enough to reach the frame after a layer appears or disappears. */
constexpr double kStepSeconds = 0.04;

struct Window {
    double from = 0.0; /* phase range on the title clock */
    double to = 0.0;
    double first = 0.0;
    double last = 0.0;
    bool moves = false;

    Window(double range_from, double range_to)
        : from(range_from), to(std::max(range_from, range_to)) {}

    void include(double begin, double end)
    {
        if (!(end > from + kEpsilon && begin < to - kEpsilon))
            return;
        begin = std::max(begin, from);
        end = std::min(end, to);
        first = moves ? std::min(first, begin) : begin;
        last = moves ? std::max(last, end) : end;
        moves = true;
    }
    /* A jump in the picture: a layer edge or a discrete keyframe. */
    void include_step(double time)
    {
        if (time > from + kEpsilon && time < to - kEpsilon)
            include(time, time + kStepSeconds);
    }
    /* Motion without a readable start and end: play the whole phase. */
    void include_all() { include(from, to); }

    /* With nothing moving the phase is empty and is left at once. */
    double start() const { return moves ? first : from; }
    double end() const { return moves ? last : from; }
};

} // namespace fxm::cue_motion
