#pragma once

/* One clock for video and audio: QueryPerformanceCounter, in seconds since
 * the process's media epoch. The render thread stamps each frame with the
 * nominal time of its tick and audio capture stamps each packet with the
 * QPC position the device reports, so both meet on this time line. */

#include <cstdint>

namespace flux::broadcaster::media {

std::int64_t qpc_now();
std::int64_t qpc_frequency();

/* Seconds since the epoch for a QPC value. */
double seconds_from_qpc(std::int64_t ticks);
/* QPC value for seconds since the epoch. */
std::int64_t qpc_from_seconds(double seconds);
double now_seconds();
/* The same moment in QPC seconds, for another process: it has its own epoch. */
double shared_seconds(double seconds);

} // namespace flux::broadcaster::media
