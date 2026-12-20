#pragma once

/* The rules of the projector timers (from the OBS Overtime plugin): how a
 * time reads, when a periodic warning is on, and which media source is timed. */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace flux::broadcaster::timers {

/* HH:MM:SS; below zero reads as zero. */
inline std::string duration(double seconds)
{
    const auto total = static_cast<long long>(std::max(0.0, seconds));
    char text[32];
    std::snprintf(text, sizeof(text), "%02lld:%02lld:%02lld", total / 3600, (total % 3600) / 60, total % 60);
    return text;
}

/* At each interval of the running time, for the warning's length. */
inline bool periodic_warning(double elapsed, int interval, int length)
{
    if (elapsed < 1 || interval <= 0 || length <= 0)
        return false;
    return static_cast<long long>(elapsed) % interval < std::min(length, interval);
}

/* A media source whose settings say the projector timers count it. */
struct MediaSource {
    std::string name;
    bool program = false;
    bool preview = false;
    bool playing = false;
    double position = 0; /* seconds */
    double duration = 0; /* 0: unknown or live */
};

/* The source timed, in the collection's order: on the program and playing,
 * else on the program, else cued in the preview; -1 when none. onlyPlaying:
 * only the first of those counts. */
inline int timed_source(const std::vector<MediaSource> &sources, bool onlyPlaying)
{
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (sources[i].program && sources[i].playing)
            return int(i);
    if (onlyPlaying)
        return -1;
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (sources[i].program)
            return int(i);
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (sources[i].preview)
            return int(i);
    return -1;
}

} // namespace flux::broadcaster::timers
