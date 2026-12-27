#pragma once

/* How well a live source delivers its pictures: the rate it really gives
 * against the rate it claims, pictures lost on the way, and how evenly they
 * arrive. A capture card that claims 25 fps and gives 20.4 (a USB port with
 * too little bandwidth, a signal that is not what the mode says) shows in
 * the program as judder that no later stage can repair; this makes it
 * visible where the source is listed, and in the log, as it happens.
 *
 * The producer calls frame() with the arrival time of each picture; any
 * thread asks health(). A window of the last few seconds is judged, so a
 * fault shows within seconds and goes away as soon as the source recovers. */

#include "source.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

/* A title's virtual set is drawn without the ray tracer, many times as heavy
 * for the GPU, because of one of its layers. `reason` as the title server
 * gives it (RayTracingObstacle::Reason); one this version does not know is
 * told without the reason. */
inline std::string ray_tracing_problem(int reason, const std::string &layer)
{
    const std::string name = "\"" + layer + "\"";
    switch (reason) {
    case 0: return {};
    case 1: return "No ray tracing: " + name + " has a matte";
    case 2: return "No ray tracing: " + name + " has an effect";
    case 3: return "No ray tracing: " + name + " is partly transparent";
    case 4: return "No ray tracing: " + name + " does not stand upright";
    case 5: return "No ray tracing: " + name + " is a kind of layer it cannot draw";
    case 6: return "No ray tracing: too many scene masks, texts and live screens";
    case 7: return "No ray tracing: the shape of an object changes every frame";
    default: return "No ray tracing";
    }
}

class FrameHealth {
public:
    /* Any thread. What the source is called in the log, the rate its mode
     * claims (0: unknown, judged against its own median), and what to check
     * when the rate falls short ("USB port, cable or signal"). */
    void configure(std::string label, double nominalFps, std::string hint)
    {
        std::lock_guard lock(m_mutex);
        m_label = std::move(label);
        m_nominal = nominalFps;
        m_hint = std::move(hint);
    }
    void setNominal(double fps)
    {
        std::lock_guard lock(m_mutex);
        m_nominal = fps;
    }

    /* A picture arrived at `time` (seconds, the media clock). */
    void frame(double time)
    {
        std::lock_guard lock(m_mutex);
        if (!m_times.empty() && time < m_times.back())
            m_times.clear();
        m_times.push_back(time);
        while (m_times.size() > 2 && time - m_times.front() > kWindow)
            m_times.pop_front();
        if (m_times.size() > 4096)
            m_times.pop_front();
        /* One look a second: a change of level is logged once. */
        if (time - m_lastLook >= 1.0) {
            m_lastLook = time;
            const SourceHealth now = evaluate(time);
            if (now.level != m_logged) {
                m_logged = now.level;
                if (now.level != HealthLevel::Ok)
                    std::fprintf(stderr, "[health] %s: %s\n", m_label.c_str(), now.message.c_str());
                else
                    std::fprintf(stderr, "[health] %s: delivering normally again\n", m_label.c_str());
            }
        }
    }

    /* Forget what was measured (the source was opened again). */
    void reset()
    {
        std::lock_guard lock(m_mutex);
        m_times.clear();
        m_lastLook = 0;
        m_logged = HealthLevel::Ok;
    }

    /* `now`: the clock the times of frame() are on. */
    SourceHealth health(double now) const
    {
        std::lock_guard lock(m_mutex);
        return evaluate(now);
    }

private:
    static constexpr double kWindow = 5.0;   /* seconds judged */
    static constexpr double kSettle = 1.5;   /* seconds of pictures before judging */

    static std::string number(double value)
    {
        char text[32];
        std::snprintf(text, sizeof text, "%.1f", value);
        std::string result = text;
        if (result.size() > 2 && result.compare(result.size() - 2, 2, ".0") == 0)
            result.resize(result.size() - 2);
        return result;
    }

    SourceHealth evaluate(double now) const
    {
        if (m_times.size() < 3)
            return {};
        const double span = m_times.back() - m_times.front();
        std::vector<double> gaps;
        gaps.reserve(m_times.size());
        for (std::size_t i = 1; i < m_times.size(); ++i)
            gaps.push_back(m_times[i] - m_times[i - 1]);
        std::vector<double> sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted[sorted.size() / 2];
        if (median <= 0)
            return {};

        /* Pictures stopped coming. */
        const double expected = m_nominal > 1 ? 1.0 / m_nominal : median;
        const double silence = now - m_times.back();
        if (silence > std::max(1.0, 5 * expected))
            return {HealthLevel::Bad, "No new pictures for " + number(silence) + " s"};
        if (span < kSettle)
            return {};

        const double rate = double(gaps.size()) / span;
        if (m_nominal > 1) {
            const double ratio = rate / m_nominal;
            if (ratio < 0.95) {
                std::string text = number(rate) + " of " + number(m_nominal) + " fps";
                if (!m_hint.empty())
                    text += ": check " + m_hint;
                return {ratio < 0.85 ? HealthLevel::Bad : HealthLevel::Warn, text};
            }
        }

        /* Gaps of more than one period: pictures lost. */
        int lost = 0;
        for (const double gap : gaps)
            if (gap > 1.5 * median)
                lost += std::max(1, int(std::lround(gap / median)) - 1);
        const double lostShare = double(lost) / double(lost + int(gaps.size()) + 1);
        if (lostShare > 0.05)
            return {lostShare > 0.15 ? HealthLevel::Bad : HealthLevel::Warn,
                    "Dropping pictures (" + std::to_string(lost) + " in " + number(span) + " s)"};

        /* Pictures that come in bunches. */
        double sum = 0;
        for (const double gap : gaps)
            sum += gap;
        const double mean = sum / double(gaps.size());
        double variance = 0;
        for (const double gap : gaps)
            variance += (gap - mean) * (gap - mean);
        const double deviation = std::sqrt(variance / double(gaps.size()));
        if (deviation > 0.3 * mean)
            return {HealthLevel::Warn, "Uneven delivery (±" + number(deviation * 1000) + " ms)"};
        return {};
    }

    mutable std::mutex m_mutex;
    std::deque<double> m_times;
    std::string m_label, m_hint;
    double m_nominal = 0;
    double m_lastLook = 0;
    HealthLevel m_logged = HealthLevel::Ok;
};

} // namespace flux::broadcaster::engine
