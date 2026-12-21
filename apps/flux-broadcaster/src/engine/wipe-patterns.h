#pragma once

/* The luma wipe's patterns: for a point of the picture (u, v from 0 to 1,
 * v downwards), when (0 to 1) the new scene reaches it. The shader
 * (compositor.hlsl, wipe_luma) draws the same patterns on the GPU; this copy
 * draws the transition editor's preview. Keep the two the same.
 *
 * The first twelve are the patterns this app began with (kept so saved
 * transitions look as they did); the rest, with Clock and Iris, are the
 * patterns OBS's Luma Wipe offers, by the same names, drawn by formula. */

#include <algorithm>
#include <cmath>

namespace flux::broadcaster::engine {

inline constexpr const char *kWipePatterns[] = {
    "left_to_right", "right_to_left", "top_to_bottom", "bottom_to_top", "diagonal", "iris", "box", "clock",
    "barn_doors", "blinds", "checkers", "dissolve",
    "barndoor_botleft", "barndoor_h", "barndoor_topleft", "barndoor_v", "blinds_h", "box_botleft", "box_botright",
    "box_topleft", "box_topright", "burst", "checkerboard_small", "circles", "cloud", "curtain", "fan", "fractal",
    "linear_h", "linear_topleft", "linear_topright", "linear_v", "parallel_zigzag_h", "parallel_zigzag_v", "sinus9",
    "spiral", "square", "squares", "stripes_h", "stripes_v", "watercolor", "zigzag_h", "zigzag_v"};

namespace wipe {

inline float frac(float x) { return x - std::floor(x); }
inline float sat(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float tri(float x) { return std::fabs(frac(x) * 2.0f - 1.0f); }
inline float hash(float x, float y) { return frac(std::sin(x * 12.9898f + y * 78.233f) * 43758.5453f); }
inline float vnoise(float x, float y)
{
    const float ix = std::floor(x), iy = std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash(ix, iy), b = hash(ix + 1, iy), c = hash(ix, iy + 1), d = hash(ix + 1, iy + 1);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}
inline float fbm(float x, float y, int octaves)
{
    float sum = 0, amp = 0.5f, total = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += vnoise(x, y) * amp;
        total += amp;
        x *= 2.0f;
        y *= 2.0f;
        amp *= 0.5f;
    }
    return sum / total;
}
inline float ridged(float x, float y, int octaves)
{
    float sum = 0, amp = 0.5f, total = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += (1.0f - std::fabs(vnoise(x, y) * 2.0f - 1.0f)) * amp;
        total += amp;
        x *= 2.0f;
        y *= 2.0f;
        amp *= 0.5f;
    }
    return sum / total;
}

} // namespace wipe

inline float wipe_luma(float u, float v, int pattern, float aspect)
{
    using namespace wipe;
    const float dx = u - 0.5f, dy = v - 0.5f;
    const float radius = std::sqrt(dx * aspect * dx * aspect + dy * dy) / (0.5f * std::sqrt(aspect * aspect + 1.0f));
    const float angle = frac(std::atan2(dx, -dy) / 6.28318531f + 1.0f);
    float at = u;
    switch (pattern) {
    case 1: at = 1.0f - u; break;
    case 2: at = v; break;
    case 3: at = 1.0f - v; break;
    case 4: at = (u + v) * 0.5f; break;
    case 5: at = radius; break;
    case 6: at = std::max(std::fabs(dx), std::fabs(dy)) * 2.0f; break;
    case 7: at = angle; break;
    case 8: at = std::fabs(dx) * 2.0f; break;
    case 9: at = frac(v * 10.0f); break;
    case 10: {
        const float across = std::round(8.0f * aspect);
        const float cx = std::floor(u * across), cy = std::floor(v * 8.0f);
        at = frac((cx + cy) * 0.5f) + frac(u * across) * 0.5f;
        break;
    }
    case 11: at = hash(std::floor(u * 180.0f * aspect), std::floor(v * 180.0f)); break;
    case 12: at = std::fabs(u + v - 1.0f); break;
    case 13: at = std::fabs(dy) * 2.0f; break;
    case 14: at = std::fabs(u - v); break;
    case 15: at = std::fabs(dx) * 2.0f; break;
    case 16: at = frac(v * 8.0f); break;
    case 17: at = std::max(u, 1.0f - v); break;
    case 18: at = std::max(1.0f - u, 1.0f - v); break;
    case 19: at = std::max(u, v); break;
    case 20: at = std::max(1.0f - u, v); break;
    case 21: at = radius * (0.55f + 0.45f * std::fabs(std::sin(angle * 6.28318531f * 3.0f))); break;
    case 22: {
        const float across = std::round(16.0f * aspect);
        const float cx = std::floor(u * across), cy = std::floor(v * 16.0f);
        at = frac((cx + cy) * 0.5f) + frac(u * across) * 0.5f;
        break;
    }
    case 23: {
        const float gx = frac(u * 6.0f * aspect) - 0.5f, gy = frac(v * 6.0f) - 0.5f;
        at = std::sqrt(gx * gx + gy * gy) * 1.41421356f;
        break;
    }
    case 24: at = sat((fbm(u * aspect * 3.0f, v * 3.0f, 4) - 0.3f) / 0.4f); break;
    case 25: at = sat(std::fabs(dx) * 1.8f + 0.1f * (0.5f + 0.5f * std::sin(u * 50.0f))); break;
    case 26: at = frac(angle * 4.0f); break;
    case 27: at = sat(1.0f - (ridged(u * aspect * 3.0f, v * 3.0f, 5) - 0.4f) / 0.5f); break;
    case 28: at = u; break;
    case 29: at = (u + v) * 0.5f; break;
    case 30: at = ((1.0f - u) + v) * 0.5f; break;
    case 31: at = v; break;
    case 32: at = sat(u * 0.85f + 0.15f * tri(v * 8.0f)); break;
    case 33: at = sat(v * 0.85f + 0.15f * tri(u * aspect * 8.0f)); break;
    case 34: at = sat(u * 0.7f + 0.3f * (0.5f + 0.5f * std::sin(v * 9.0f * 6.28318531f))); break;
    case 35: at = frac(angle + radius * 2.0f); break;
    case 36: at = std::max(std::fabs(dx) * aspect, std::fabs(dy)) / (0.5f * std::max(aspect, 1.0f)); break;
    case 37: {
        const float gx = frac(u * 6.0f * aspect) - 0.5f, gy = frac(v * 6.0f) - 0.5f;
        at = std::max(std::fabs(gx), std::fabs(gy)) * 2.0f;
        break;
    }
    case 38: at = std::fmod(std::floor(v * 12.0f), 2.0f) < 0.5f ? u : 1.0f - u; break;
    case 39: at = std::fmod(std::floor(u * 12.0f * aspect), 2.0f) < 0.5f ? v : 1.0f - v; break;
    case 40: at = sat((fbm(u * aspect * 1.5f, v * 1.5f, 3) - 0.25f) / 0.5f); break;
    case 41: {
        const float row = std::floor(v * 10.0f);
        at = (row + (std::fmod(row, 2.0f) < 0.5f ? u : 1.0f - u)) / 10.0f;
        break;
    }
    case 42: {
        const float col = std::floor(u * 10.0f);
        at = (col + (std::fmod(col, 2.0f) < 0.5f ? v : 1.0f - v)) / 10.0f;
        break;
    }
    default: break;
    }
    return sat(at);
}

} // namespace flux::broadcaster::engine
