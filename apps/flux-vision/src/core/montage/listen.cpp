#include "listen.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numeric>

namespace flux::vision {

namespace {

using Complex = std::complex<float>;

/* In place; the size is a power of two. */
void fft(std::vector<Complex> &a, bool back)
{
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (std::size_t length = 2; length <= n; length <<= 1) {
        const double angle = 6.283185307179586 / double(length) * (back ? 1 : -1);
        std::vector<Complex> turn(length / 2);
        for (std::size_t k = 0; k < turn.size(); ++k)
            turn[k] = Complex(float(std::cos(angle * double(k))), float(std::sin(angle * double(k))));
        for (std::size_t i = 0; i < n; i += length)
            for (std::size_t k = 0; k < length / 2; ++k) {
                const Complex u = a[i + k], v = a[i + k + length / 2] * turn[k];
                a[i + k] = u + v;
                a[i + k + length / 2] = u - v;
            }
    }
}

/* Changes of loudness, `step` samples apart: what two microphones of the same
 * event have in common, whatever their level and tone. */
std::vector<float> onsets(const Sound &sound, int step)
{
    const std::int64_t count = sound.frames() / step;
    std::vector<float> out(std::size_t(count), 0.0f);
    const float *s = sound.data();
    double last = 0;
    float before = 0;
    for (std::int64_t i = 0; i < count; ++i) {
        double energy = 0;
        for (std::int64_t k = i * step; k < (i + 1) * step; ++k) {
            const float v = s[k * 2] + s[k * 2 + 1];
            const float high = v - 0.95f * before; /* less of the rumble */
            before = v;
            energy += double(high) * high;
        }
        const double level = std::log10(energy / step + 1e-7);
        /* The recording starting is not something that happened, and out of
         * dead silence everything is a jump. */
        out[std::size_t(i)] = i ? float(std::clamp(level - last, 0.0, 1.0)) : 0.0f;
        last = level;
    }
    /* What stands out of its surroundings. */
    const std::int64_t half = kSampleRate / step; /* a second */
    std::vector<double> sum(std::size_t(count) + 1, 0.0);
    for (std::int64_t i = 0; i < count; ++i)
        sum[std::size_t(i) + 1] = sum[std::size_t(i)] + out[std::size_t(i)];
    std::vector<float> flat(out.size());
    for (std::int64_t i = 0; i < count; ++i) {
        const std::int64_t a = std::max<std::int64_t>(0, i - half), b = std::min(count, i + half + 1);
        flat[std::size_t(i)] =
            out[std::size_t(i)] - float((sum[std::size_t(b)] - sum[std::size_t(a)]) / double(b - a));
    }
    return flat;
}

} // namespace

Alignment align(const Sound &reference, const Sound &other, const std::atomic<bool> *stop)
{
    Alignment result;
    constexpr int kStep = 240; /* 5 ms */
    std::vector<float> a = onsets(reference, kStep), b = onsets(other, kStep);
    if (a.size() < 100 || b.size() < 100)
        return result;
    std::size_t size = 1;
    while (size < a.size() + b.size())
        size <<= 1;
    std::vector<Complex> x(size), y(size);
    for (std::size_t i = 0; i < a.size(); ++i)
        x[i] = a[i];
    for (std::size_t i = 0; i < b.size(); ++i)
        y[i] = b[i];
    fft(x, false);
    fft(y, false);
    if (stop && *stop)
        return result;
    for (std::size_t i = 0; i < size; ++i)
        x[i] *= std::conj(y[i]);
    fft(x, true);
    /* c[lag] = sum a[i + lag] b[i]; other began `lag` steps after. */
    std::vector<double> ea(a.size() + 1, 0.0), eb(b.size() + 1, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i)
        ea[i + 1] = ea[i] + double(a[i]) * a[i];
    for (std::size_t i = 0; i < b.size(); ++i)
        eb[i + 1] = eb[i] + double(b[i]) * b[i];
    const std::int64_t na = std::int64_t(a.size()), nb = std::int64_t(b.size());
    const auto score = [&](std::int64_t lag) {
        const std::int64_t from = std::max<std::int64_t>(0, lag), to = std::min(na, nb + lag);
        if (to - from < 400) /* two seconds in common, at least */
            return 0.0;
        const double energy = (ea[std::size_t(to)] - ea[std::size_t(from)]) *
                              (eb[std::size_t(to - lag)] - eb[std::size_t(from - lag)]);
        const double c = double(x[std::size_t(lag >= 0 ? lag : lag + std::int64_t(size))].real()) / double(size);
        /* Longer in common is worth more: little of it fits by chance. */
        const double length = double(to - from);
        return energy > 0 ? c / std::sqrt(energy) * std::sqrt(length / (length + 2000.0)) : 0.0;
    };
    std::int64_t best = 0;
    double top = -1;
    for (std::int64_t lag = -nb + 1; lag < na; ++lag)
        if (const double v = score(lag); v > top) {
            top = v;
            best = lag;
        }
    /* How far it stands out of what chance gives at all the other places. */
    double square = 0;
    std::int64_t places = 0;
    for (std::int64_t lag = -nb + 1; lag < na; ++lag)
        if (std::llabs(lag - best) > 20) {
            const double v = score(lag);
            square += v * v;
            places += v != 0;
        }
    if (top <= 0)
        return result;
const double usual = std::sqrt(square / double(std::max<std::int64_t>(1, places)));
    result.confidence = usual > 0 ? std::clamp((top / usual - 6.0) / 9.0, 0.0, 1.0) : 1.0;

    /* To the sample, near enough: the sounds themselves, where the common part
     * is loudest. Two microphones apart in a room differ by milliseconds. */
    constexpr int kEvery = 4;                 /* 12 kHz */
    constexpr std::int64_t kReach = 720;      /* 15 ms each way, samples */
    constexpr std::int64_t kWindow = kSampleRate * 4;
    const std::int64_t rough = best * kStep;
    const std::int64_t from = std::max<std::int64_t>(0, rough) + kReach;
    const std::int64_t to = std::min(reference.frames(), other.frames() + rough) - kReach;
    result.offset = double(rough) / kSampleRate;
    if (to - from < kWindow)
        return result;
    std::int64_t loud = from;
    double most = -1;
    for (std::int64_t at = from; at + kWindow <= to; at += kWindow / 2) {
        double energy = 0;
        for (std::int64_t i = at; i < at + kWindow; i += 16)
            energy += std::abs(double(reference.data()[i * 2])) + std::abs(double(other.data()[(i - rough) * 2]));
        if (energy > most) {
            most = energy;
            loud = at;
        }
    }
    double peak = 0;
    std::int64_t shift = 0;
    for (std::int64_t d = -kReach; d <= kReach; d += 2) {
        double sum = 0;
        for (std::int64_t i = loud; i < loud + kWindow; i += kEvery) {
            const std::int64_t k = i - rough - d;
            sum += double(reference.data()[i * 2] + reference.data()[i * 2 + 1]) *
                   double(other.data()[k * 2] + other.data()[k * 2 + 1]);
        }
        if (std::abs(sum) > peak) { /* one of them may be upside down */
            peak = std::abs(sum);
            shift = d;
        }
    }
    result.offset = double(rough + shift) / kSampleRate;
    return result;
}

std::vector<float> levels(const Sound &sound, double from, double length)
{
    const std::int64_t step = std::llround(kLevelStep * kSampleRate);
    const std::int64_t first = std::llround(from * kSampleRate);
    std::vector<float> out(std::size_t(std::max(0.0, std::ceil(length / kLevelStep))), -100.0f);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const std::int64_t a = std::max<std::int64_t>(0, first + std::int64_t(i) * step);
        const std::int64_t b = std::min(sound.frames(), first + std::int64_t(i + 1) * step);
        double energy = 0;
        for (std::int64_t k = a; k < b; ++k) {
            const double v = 0.5 * (sound.data()[k * 2] + sound.data()[k * 2 + 1]);
            energy += v * v;
        }
        if (b > a)
            out[i] = float(std::max(-100.0, 10 * std::log10(energy / double(b - a) + 1e-10)));
    }
    return out;
}

namespace {

/* What a microphone hears when nobody speaks to it. */
float floor_of(std::vector<float> level)
{
    std::erase_if(level, [](float v) { return v <= -95; });
    if (level.empty())
        return -100;
    const std::size_t at = level.size() / 8;
    std::nth_element(level.begin(), level.begin() + std::ptrdiff_t(at), level.end());
    return level[at];
}

float loud_of(std::vector<float> level)
{
    if (level.empty())
        return -100;
    const std::size_t at = level.size() * 19 / 20;
    std::nth_element(level.begin(), level.begin() + std::ptrdiff_t(at), level.end());
    return level[at];
}

/* Holes of up to `holes` values are filled, then runs under `least` dropped. */
void tidy(std::vector<bool> &on, int holes, int least)
{
    const auto runs = [&](bool value, int limit, bool edges) {
        for (std::size_t i = 0; i < on.size();) {
            std::size_t end = i;
            while (end < on.size() && on[end] == on[i])
                ++end;
            if (on[i] == value && int(end - i) <= limit && (edges || (i > 0 && end < on.size())))
                std::fill(on.begin() + std::ptrdiff_t(i), on.begin() + std::ptrdiff_t(end), !value);
            i = end;
        }
    };
    runs(false, holes, false);
    runs(true, least, true);
}

} // namespace

std::vector<std::vector<bool>> speaking(const std::vector<std::vector<float>> &microphones)
{
    std::vector<std::vector<bool>> out;
    std::vector<float> quietest, loudest;
    std::size_t count = 0;
    for (const auto &level : microphones) {
        quietest.push_back(floor_of(level));
        loudest.push_back(loud_of(level));
        count = std::max(count, level.size());
    }
    for (std::size_t m = 0; m < microphones.size(); ++m) {
        std::vector<bool> on(count, false);
        const auto &level = microphones[m];
        /* Between its silence and its voice, whatever its gain is. */
        const float over = std::max(quietest[m] + 6.0f, quietest[m] + (loudest[m] - quietest[m]) * 0.45f);
        for (std::size_t i = 0; i < level.size(); ++i) {
            if (level[i] < over || loudest[m] - quietest[m] < 6)
                continue;
            on[i] = true;
            /* A voice in this one comes from another when it is louder there. */
            for (std::size_t o = 0; o < microphones.size(); ++o)
                if (o != m && i < microphones[o].size() &&
                    microphones[o][i] - loudest[o] > level[i] - loudest[m] + 6.0f)
                    on[i] = false;
        }
        tidy(on, int(0.6 / kLevelStep), int(0.3 / kLevelStep));
        out.push_back(std::move(on));
    }
    return out;
}

std::vector<Span> quiet(const std::vector<float> &level, double least, double margin, double below)
{
    std::vector<Span> out;
    const float low = floor_of(level), high = loud_of(level);
    const float limit = below < 0 ? float(below) : low + std::max(5.0f, (high - low) * 0.35f);
    std::vector<bool> on(level.size());
    for (std::size_t i = 0; i < level.size(); ++i)
        on[i] = level[i] > limit;
    tidy(on, 0, int(0.1 / kLevelStep));
    for (std::size_t i = 0; i < on.size();) {
        std::size_t end = i;
        while (end < on.size() && on[end] == on[i])
            ++end;
        const double a = double(i) * kLevelStep, b = double(end) * kLevelStep;
        if (!on[i] && b - a >= least) {
            const Span span{i == 0 ? 0.0 : a + margin, end == on.size() ? b : b - margin};
            if (span.end > span.start)
                out.push_back(span);
        }
        i = end;
    }
    return out;
}

Beats beats(const Sound &sound, double from, double length, const std::atomic<bool> *stop)
{
    Beats out;
    constexpr int kStep = 480; /* 10 ms */
    const std::int64_t first = std::clamp<std::int64_t>(std::llround(from * kSampleRate), 0, sound.frames());
    const std::int64_t count =
        std::min<std::int64_t>(std::llround(length * kSampleRate), sound.frames() - first) / kStep;
    if (count < 400)
        return out;
    /* Rises of loudness in three bands (drum, voice, cymbal). */
    std::array<std::vector<double>, 3> band;
    for (auto &b : band)
        b.assign(std::size_t(count), 0);
    float low = 0, mid = 0;
    const float *s = sound.data() + first * 2;
    std::vector<double> energy(std::size_t(count), 0);
    for (std::int64_t i = 0; i < count; ++i) {
        double e[3] = {};
        for (std::int64_t k = i * kStep; k < (i + 1) * kStep; ++k) {
            const float v = 0.5f * (s[k * 2] + s[k * 2 + 1]);
            low += 0.02f * (v - low);  /* 150 Hz */
            mid += 0.28f * (v - mid);  /* 2.5 kHz */
            e[0] += double(low) * low;
            e[1] += double(mid - low) * (mid - low);
            e[2] += double(v - mid) * (v - mid);
        }
        for (int b = 0; b < 3; ++b)
            band[std::size_t(b)][std::size_t(i)] = std::log10(e[b] / kStep + 1e-7);
        energy[std::size_t(i)] = (e[0] + e[1] + e[2]) / kStep;
    }
    std::vector<double> onset(std::size_t(count), 0);
    for (const auto &b : band)
        for (std::size_t i = 2; i < b.size(); ++i)
            onset[i] += std::max(0.0, b[i] - std::max(b[i - 1], b[i - 2]));
    double mean = std::accumulate(onset.begin(), onset.end(), 0.0) / double(count), spread = 0;
    for (const double v : onset)
        spread += (v - mean) * (v - mean);
    spread = std::sqrt(spread / double(count));
    if (spread < 1e-3)
        return out;
    /* A little wide, so that beats a few ms off still count. */
    std::vector<double> smooth(onset.size(), 0);
    for (std::size_t i = 2; i + 2 < onset.size(); ++i)
        smooth[i] = (onset[i] + 0.6 * (onset[i - 1] + onset[i + 1]) + 0.2 * (onset[i - 2] + onset[i + 2])) / spread;
    if (stop && *stop)
        return out;

    /* The tempo: how far the onsets repeat themselves, people liking 120. */
    double best = 0, period = 0;
    for (int lag = 30; lag <= 110; ++lag) { /* 200 to 55 in a minute */
        const auto repeat = [&](double at) {
            const std::int64_t l = std::llround(at);
            double sum = 0;
            for (std::int64_t i = l; i < count; ++i)
                sum += smooth[std::size_t(i)] * smooth[std::size_t(i - l)];
            return sum / double(count - l);
        };
        const double prior = std::exp(-0.5 * std::pow(std::log2(6000.0 / lag / 120.0) / 0.9, 2));
        const double value = (repeat(lag) + 0.5 * repeat(lag * 2)) * prior;
        if (value > best) {
            best = value;
            period = lag;
        }
    }
    if (period <= 0)
        return out;
    /* Finer than a step, from how it repeats four beats on. */
    double finer = period, top = -1;
    for (double p = period - 1; p <= period + 1; p += 0.05) {
        double sum = 0;
        for (const int times : {4, 8}) {
            const double l = p * times;
            const std::int64_t whole = std::int64_t(l);
            const double part = l - double(whole);
            for (std::int64_t i = whole + 1; i < count; ++i)
                sum += smooth[std::size_t(i)] * (smooth[std::size_t(i - whole)] * (1 - part) +
                                                 smooth[std::size_t(i - whole - 1)] * part);
        }
        if (sum > top) {
            top = sum;
            finer = p;
        }
    }
    period = finer;

    /* The chain of beats that follows both the tempo and the onsets. */
    std::vector<double> sum(smooth);
    std::vector<std::int64_t> before(smooth.size(), -1);
    for (std::int64_t i = 0; i < count; ++i) {
        double most = 0;
        for (std::int64_t k = std::max<std::int64_t>(0, i - std::int64_t(period * 2)); k <= i - std::int64_t(period / 2);
             ++k) {
            const double off = std::log(double(i - k) / period);
            const double value = sum[std::size_t(k)] - 100.0 * off * off;
            if (value > most) {
                most = value;
                before[std::size_t(i)] = k;
            }
        }
        sum[std::size_t(i)] += most;
    }
    std::int64_t at = std::max_element(sum.end() - std::min<std::ptrdiff_t>(std::ptrdiff_t(period) + 1,
                                                                            std::ptrdiff_t(sum.size())), sum.end()) -
                      sum.begin();
    std::vector<std::int64_t> chain;
    for (; at >= 0; at = before[std::size_t(at)])
        chain.push_back(at);
    std::reverse(chain.begin(), chain.end());
    const double loudest = std::max(1e-12, *std::max_element(energy.begin(), energy.end()));
    for (const std::int64_t beat : chain) {
        out.times.push_back((double(beat) + 0.5) * kStep / kSampleRate);
        double e = 0;
        int n = 0;
        for (std::int64_t i = std::max<std::int64_t>(0, beat - 50); i < std::min(count, beat + 50); ++i, ++n)
            e += energy[std::size_t(i)];
        out.strength.push_back(float(std::clamp(1.0 + std::log10(e / std::max(1, n) / loudest + 1e-9) / 2, 0.0, 1.0)));
    }
    out.tempo = 60.0 * kSampleRate / kStep / period;
    return out;
}

} // namespace flux::vision
