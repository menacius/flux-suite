#pragma once

/* Faster or slower with the pitch kept (WSOLA): 10 ms steps of the output are
 * taken from the input `speed` times as far apart, each at the place nearby
 * that carries on best from the one before, and cross-faded. 48 kHz
 * interleaved stereo. */

#include <cstdint>
#include <vector>

namespace flux::broadcaster::media {

class TimeStretch {
public:
    void reset();
    /* Output samples still to come from what was taken in. */
    double pending(double speed) const { return (double(m_dropped) + double(m_in.size() / 2) - m_next) / speed; }
    /* Takes `frames` of input and appends what is ready to `out`; output
     * sample n is the input's sample n * speed. */
    void process(const float *samples, std::uint32_t frames, double speed, std::vector<float> &out);

private:
    std::vector<float> m_in; /* interleaved, from m_dropped on */
    std::vector<float> m_tail;
    std::int64_t m_dropped = 0;
    std::int64_t m_last = -1; /* where the last piece was taken */
    double m_next = 0;        /* where the next one would be */
};

} // namespace flux::broadcaster::media
