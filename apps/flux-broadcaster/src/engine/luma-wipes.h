#pragma once

/* The Luma Wipe's images: OBS Studio's luma_wipes (resources/luma_wipes),
 * built into the program (cmake/embed-luma-wipes.cmake). An image's value at
 * a point (0 to 1) is when the new scene reaches it, as in OBS. */

#include <cstddef>
#include <cstdint>
#include <vector>

namespace flux::broadcaster::engine {

struct EmbeddedLumaWipe {
    const char *name; /* the file name in OBS's luma_wipes */
    const unsigned char *data;
    std::size_t size;
};
extern const EmbeddedLumaWipe kEmbeddedLumaWipes[];
extern const std::size_t kEmbeddedLumaWipeCount;

struct LumaWipeImage {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> luma; /* width x height, a byte each, rows top first */

    /* Sampled as OBS samples it: bilinear, clamped at the edges, u and v
     * from 0 to 1 over the whole picture. */
    float sample(float u, float v) const;
};

/* The decoded image of a pattern (an index into kWipePatterns), decoded once
 * and kept; nullptr for the older patterns, drawn by formula, or if it cannot
 * be read. Safe from any thread. */
const LumaWipeImage *luma_wipe_image(int pattern);

} // namespace flux::broadcaster::engine
