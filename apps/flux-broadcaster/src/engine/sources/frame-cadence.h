#pragma once

/* Turns the jittery capture times of a live source into the even grid the
 * source really runs at.
 *
 * A capture card or a network stream stamps its pictures with the moment the
 * driver or the sender saw them: a 25 fps source arrives 40 ms apart give or
 * take a few milliseconds (USB scheduling, sender clocks, whole-millisecond
 * container stamps). The engine shows, at each tick, the newest picture whose
 * time has come, so a picture stamped 1 ms late slips past one tick and the
 * viewer sees a 2-3-2-4-3 judder instead of the even 2-3-2-3 of the source's
 * rate against the canvas's.
 *
 * This is a second-order loop (a phase-locked loop on the frame period): it
 * follows the stamps' average phase and rate, ignores their jitter, counts
 * frames the source dropped (a gap of two periods is one lost picture, not a
 * slow one) and starts again when the stamps no longer fit the grid (a
 * stall, a restarted sender, a seek). Times it returns increase strictly and
 * stay within a fraction of a period of the stamps.
 *
 * Not thread-safe: one instance per producer, used from one thread (or under
 * the caller's lock). */

#include <algorithm>
#include <cmath>

namespace flux::broadcaster::engine {

class FrameCadence {
public:
    /* The regular time for a picture stamped `raw`, in seconds. */
    double regularize(double raw)
    {
        if (m_count == 0)
            return start(raw);

        /* Backwards, or further ahead than a stall that makes sense: not the
         * same stream any more. */
        if (m_count > kWarmup) {
            if (raw < m_time - 0.5 * m_period || raw - m_time > kMaxGap)
                return start(raw);
        } else if (raw <= m_last || raw - m_last > kMaxGap) {
            return start(raw);
        }

        ++m_count;
        if (m_count <= kWarmup) {
            /* The period from the first frames: the stamps' span over the
             * frames between them. The grid then starts at the first stamp. */
            m_last = raw;
            m_period = (raw - m_first) / double(m_count - 1);
            m_time = m_first + double(m_count - 1) * m_period;
            return m_time;
        }

        /* How many periods since the last picture: more than one when the
         * source dropped pictures. */
        const double periods = std::max(1.0, std::round((raw - m_time) / m_period));
        const double predicted = m_time + periods * m_period;
        const double error = raw - predicted;

        if (std::abs(error) > kOffGrid * m_period) {
            /* Does not fit the grid. A few in a row is a new phase. */
            if (++m_misses >= kMisses)
                return start(raw);
        } else {
            m_misses = 0;
        }

        m_period = std::max(1e-4, m_period + kRate * error / periods);
        m_time = predicted + kPhase * error;
        /* Strictly increasing whatever the gains do. */
        m_time = std::max(m_time, m_previous + 1e-6);
        m_previous = m_time;
        return m_time;
    }

    /* Forget the stream (the next stamp starts a new grid). */
    void reset() { m_count = 0; }

    /* The period it has settled on, seconds; 0 until it has. */
    double period() const { return m_count > kWarmup ? m_period : 0.0; }

private:
    static constexpr int kWarmup = 16;
    static constexpr int kMisses = 4;
    static constexpr double kMaxGap = 1.0;  /* seconds */
    static constexpr double kOffGrid = 0.3; /* of a period */
    static constexpr double kPhase = 0.08;
    static constexpr double kRate = 0.003;

    double start(double raw)
    {
        m_count = 1;
        m_misses = 0;
        m_first = raw;
        m_last = raw;
        m_time = raw;
        m_previous = raw;
        m_period = 0;
        return raw;
    }

    int m_count = 0;
    int m_misses = 0;
    double m_first = 0;
    double m_last = 0;
    double m_time = 0;
    double m_previous = 0;
    double m_period = 0;
};

/* Which picture of a live source a tick shows, held steady at the edge.
 *
 * The rule is "the newest picture that is due". When a source runs at the
 * canvas's own rate and its pictures fall due right at the ticks, a fraction
 * of a millisecond decides between two of them, tick after tick, and the
 * viewer sees repeated and skipped pictures. So the edge moves out of the way:
 * once the pictures shown are nearly a period old, one has to be a hold() old
 * to be shown (the same ones are, only no longer at an edge), and once they
 * are fresh again it goes back. It costs no picture and at most hold() of
 * delay.
 *
 * age: the tick's time minus the time the picture was due. */
class FramePicker {
public:
    /* The least age of a picture this tick, for a source of this period. */
    double leastAge(double period) const { return m_held ? hold(period) : 0.0; }

    /* The age of the picture the tick shows. */
    void shown(double age, double period)
    {
        if (!m_held && age >= period - 0.5 * hold(period))
            m_held = true;
        else if (m_held && age < 1.5 * hold(period))
            m_held = false;
    }

    static double hold(double period) { return 0.25 * period; }

private:
    bool m_held = false;
};

} // namespace flux::broadcaster::engine
