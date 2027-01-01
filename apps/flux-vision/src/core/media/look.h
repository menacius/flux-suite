#pragma once

/* What the program sees in a video by itself: where its shots change, and
 * where in the picture something goes on. */

#include <QString>

#include <atomic>
#include <functional>
#include <vector>

namespace flux::vision {

struct Watch {
    std::function<void(double)> progress; /* 0..1 */
    const std::atomic<bool> *stop = nullptr;
    void say(double at) const { if (progress) progress(at); }
    bool stopped() const { return stop && *stop; }
};

/* The first pictures of new shots, in seconds of the file, between two times.
 * sensitivity: 0 (only what is plain) to 1. */
std::vector<double> find_cuts(const QString &path, double from, double to, double fps, double sensitivity, const Watch &watch);

/* Where the eye goes, 0..1 across and down, some times a second. */
struct Interest {
    double time = 0, x = 0.5, y = 0.5;
};
std::vector<Interest> find_interest(const QString &path, double from, double to, const Watch &watch);

} // namespace flux::vision
