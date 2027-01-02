#pragma once

/* What is in a sound: how two recordings of the same event line up, who
 * speaks when, where it is quiet, where the beats of music are. */

#include "../audio/audio-cache.h"

#include <atomic>
#include <vector>

namespace flux::vision {

struct Alignment {
    double offset = 0;     /* seconds: `other` began this long after `reference` */
    double confidence = 0; /* 0..1; from kSure on it can be trusted */
};
inline constexpr double kSure = 0.35;
/* Two recordings of the same event, by their sound. */
Alignment align(const Sound &reference, const Sound &other, const std::atomic<bool> *stop = nullptr);

struct Span {
    double start = 0, end = 0;
};

/* The loudness of a sound in dB, one value for every kLevelStep seconds. */
inline constexpr double kLevelStep = 0.05;
std::vector<float> levels(const Sound &sound, double from, double length);

/* Who speaks: one microphone each (their levels on one clock). Bleed from the
 * others does not count. A result for every microphone. */
std::vector<std::vector<bool>> speaking(const std::vector<std::vector<float>> &microphones);

/* The quiet parts of at least so many seconds, `margin` kept on each side. */
std::vector<Span> quiet(const std::vector<float> &level, double least, double margin, double below = 0);

struct Beats {
    double tempo = 0;           /* in a minute; 0: none was found */
    std::vector<double> times;  /* seconds after `from` */
    std::vector<float> strength; /* 0..1, how much happens around each */
};
Beats beats(const Sound &sound, double from, double length, const std::atomic<bool> *stop = nullptr);

} // namespace flux::vision
