#pragma once

/* How loud a sound is, as broadcasters count it (ITU-R BS.1770, gated). */

#include <cstddef>

namespace flux::vision {

/* Interleaved stereo at 48 kHz. LUFS; below -70: silence. */
double loudness_of(const float *samples, std::size_t frames);
/* dBFS of the highest sample. */
double peak_of(const float *samples, std::size_t frames);

} // namespace flux::vision
