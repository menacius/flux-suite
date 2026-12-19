#pragma once

/* Loudness of the master mix as EBU R 128 / ITU-R BS.1770-4 measures it:
 * K-weighted mean square of both channels, over 400 ms (momentary), 3 s
 * (short term) and the whole programme with the two-stage gate
 * (integrated), in LUFS. */

#include <cstdint>
#include <deque>
#include <vector>

namespace flux::broadcaster::media {

struct Loudness {
    double momentary = -70.0;
    double shortTerm = -70.0;
    double integrated = -70.0;
};

class LoudnessMeter {
public:
    LoudnessMeter();
    /* Interleaved stereo, 48 kHz. */
    void add(const float *samples, std::uint32_t frames);
    Loudness value() const { return m_value; }
    void resetIntegrated();

private:
    struct Stage {
        double b0, b1, b2, a1, a2;
        double z1[2] = {}, z2[2] = {};
        double run(int channel, double x);
    };
    void finishBlock();

    Stage m_shelf, m_highPass;
    /* Sum of squares of the current 100 ms step, and the last 30 steps. */
    double m_stepSum = 0.0;
    std::uint32_t m_stepFrames = 0;
    std::deque<double> m_steps;
    /* Mean squares of the 400 ms gating blocks (75 % overlap) seen so far. */
    std::vector<double> m_blocks;
    Loudness m_value;
};

} // namespace flux::broadcaster::media
