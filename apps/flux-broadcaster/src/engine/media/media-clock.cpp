#include "media-clock.h"

#include <windows.h>

namespace flux::broadcaster::media {

namespace {

struct Epoch {
    std::int64_t start = 0;
    std::int64_t frequency = 1;
    Epoch()
    {
        LARGE_INTEGER value;
        QueryPerformanceFrequency(&value);
        frequency = value.QuadPart;
        QueryPerformanceCounter(&value);
        start = value.QuadPart;
    }
};

const Epoch &epoch()
{
    static const Epoch instance;
    return instance;
}

} // namespace

std::int64_t qpc_now()
{
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

std::int64_t qpc_frequency()
{
    return epoch().frequency;
}

double seconds_from_qpc(std::int64_t ticks)
{
    return double(ticks - epoch().start) / double(epoch().frequency);
}

double shared_seconds(double seconds)
{
    return double(qpc_from_seconds(seconds)) / double(epoch().frequency);
}

std::int64_t qpc_from_seconds(double seconds)
{
    return epoch().start + std::int64_t(seconds * double(epoch().frequency));
}

double now_seconds()
{
    return seconds_from_qpc(qpc_now());
}

} // namespace flux::broadcaster::media
