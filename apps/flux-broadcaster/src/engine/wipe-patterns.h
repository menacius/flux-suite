#pragma once

/* The luma wipe's patterns, by stable id (saved in transitions). Those of
 * OBS's Luma Wipe are OBS's own images (resources/luma_wipes, built in:
 * luma-wipes.h), drawn as OBS draws them. The older patterns this app began
 * with are kept, drawn by formula, so saved transitions look as they did:
 * wipe_luma for the transition editor's preview, and the same formulas in
 * the shader (compositor.hlsl, wipe_luma). Keep the two the same. */

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace flux::broadcaster::engine {

inline constexpr const char *kWipePatterns[] = {
    "left_to_right", "right_to_left", "top_to_bottom", "bottom_to_top", "diagonal", "iris", "box", "clock",
    "barn_doors", "blinds", "checkers", "dissolve",
    "barndoor_botleft", "barndoor_h", "barndoor_topleft", "barndoor_v", "blinds_h", "box_botleft", "box_botright",
    "box_topleft", "box_topright", "burst", "checkerboard_small", "circles", "cloud", "curtain", "fan", "fractal",
    "linear_h", "linear_topleft", "linear_topright", "linear_v", "parallel_zigzag_h", "parallel_zigzag_v", "sinus9",
    "spiral", "square", "squares", "stripes_h", "stripes_v", "watercolor", "zigzag_h", "zigzag_v", "stripes"};

inline constexpr int kWipePatternCount = int(std::size(kWipePatterns));

/* OBS's default image (linear-h.png). */
inline constexpr const char *kDefaultWipePattern = "linear_h";

inline int wipe_pattern_index(const char *id)
{
    for (int i = 0; i < kWipePatternCount; ++i)
        if (std::strcmp(id, kWipePatterns[i]) == 0)
            return i;
    return -1;
}

/* The file name of the OBS image of a pattern (as in OBS's luma_wipes), or
 * nullptr for one of the older patterns, drawn by wipe_luma. */
inline const char *wipe_pattern_image(int pattern)
{
    static constexpr struct {
        const char *id, *file;
    } kImages[] = {
        {"barndoor_botleft", "barndoor-botleft.png"},
        {"barndoor_h", "barndoor-h.png"},
        {"barndoor_topleft", "barndoor-topleft.png"},
        {"barndoor_v", "barndoor-v.png"},
        {"blinds_h", "blinds-h.png"},
        {"box_botleft", "box-botleft.png"},
        {"box_botright", "box-botright.png"},
        {"box_topleft", "box-topleft.png"},
        {"box_topright", "box-topright.png"},
        {"burst", "burst.png"},
        {"checkerboard_small", "checkerboard-small.png"},
        {"circles", "circles.png"},
        {"clock", "clock.png"},
        {"cloud", "cloud.png"},
        {"curtain", "curtain.png"},
        {"fan", "fan.png"},
        {"fractal", "fractal.png"},
        {"iris", "iris.png"},
        {"linear_h", "linear-h.png"},
        {"linear_topleft", "linear-topleft.png"},
        {"linear_topright", "linear-topright.png"},
        {"linear_v", "linear-v.png"},
        {"parallel_zigzag_h", "parallel-zigzag-h.png"},
        {"parallel_zigzag_v", "parallel-zigzag-v.png"},
        {"sinus9", "sinus9.png"},
        {"spiral", "spiral.png"},
        {"square", "square.png"},
        {"squares", "squares.png"},
        {"stripes", "stripes.png"},
        {"stripes_h", "strips-h.png"}, /* OBS's Strips Horizontal */
        {"stripes_v", "strips-v.png"}, /* OBS's Strips Vertical */
        {"watercolor", "watercolor.png"},
        {"zigzag_h", "zigzag-h.png"},
        {"zigzag_v", "zigzag-v.png"},
    };
    if (pattern < 0 || pattern >= kWipePatternCount)
        return nullptr;
    for (const auto &image : kImages)
        if (std::strcmp(image.id, kWipePatterns[pattern]) == 0)
            return image.file;
    return nullptr;
}

namespace wipe {

inline float frac(float x) { return x - std::floor(x); }
inline float hash(float x, float y) { return frac(std::sin(x * 12.9898f + y * 78.233f) * 43758.5453f); }

} // namespace wipe

/* An older pattern: for a point of the picture (u, v from 0 to 1, v
 * downwards), when (0 to 1) the new scene reaches it. */
inline float wipe_luma(float u, float v, int pattern, float aspect)
{
    using namespace wipe;
    const float dx = u - 0.5f, dy = v - 0.5f;
    float at = u;
    switch (pattern) {
    case 1: at = 1.0f - u; break;
    case 2: at = v; break;
    case 3: at = 1.0f - v; break;
    case 4: at = (u + v) * 0.5f; break;
    case 6: at = std::max(std::fabs(dx), std::fabs(dy)) * 2.0f; break;
    case 8: at = std::fabs(dx) * 2.0f; break;
    case 9: at = frac(v * 10.0f); break;
    case 10: {
        const float across = std::round(8.0f * aspect);
        const float cx = std::floor(u * across), cy = std::floor(v * 8.0f);
        at = frac((cx + cy) * 0.5f) + frac(u * across) * 0.5f;
        break;
    }
    case 11: at = hash(std::floor(u * 180.0f * aspect), std::floor(v * 180.0f)); break;
    default: break;
    }
    return std::clamp(at, 0.0f, 1.0f);
}

} // namespace flux::broadcaster::engine
