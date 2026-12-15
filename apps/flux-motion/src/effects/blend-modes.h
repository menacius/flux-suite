#pragma once

/* One source for the compositing modes shared by layers, adjustment layers and
 * effects: menu order and grouping, shader math and the CPU equivalent. The
 * numeric ids are serialized, so new modes are only ever appended to the enum;
 * the menu order below is independent of them. */

#include "layer-effects.h"

#include <algorithm>
#include <cmath>
#include <string>

enum class BlendModeGroup {
    Normal,
    Darken,
    Lighten,
    Contrast,
    Comparative,
    Component,
    Alpha,
};

struct BlendModeInfo {
    EffectBlendMode mode;
    BlendModeGroup group;
    const char *label_key;
    const char *short_key;
};

inline constexpr BlendModeInfo kBlendModes[] = {
    {EffectBlendMode::Normal, BlendModeGroup::Normal, "OBSTitles.Normal", "OBSTitles.BlendShortNormal"},
    {EffectBlendMode::Dissolve, BlendModeGroup::Normal, "OBSTitles.BlendModeDissolve", "OBSTitles.BlendShortDissolve"},

    {EffectBlendMode::Darken, BlendModeGroup::Darken, "OBSTitles.BlendModeDarken", "OBSTitles.BlendShortDarken"},
    {EffectBlendMode::Multiply, BlendModeGroup::Darken, "OBSTitles.BlendModeMultiply", "OBSTitles.BlendShortMultiply"},
    {EffectBlendMode::ColorBurn, BlendModeGroup::Darken, "OBSTitles.BlendModeColorBurn", "OBSTitles.BlendShortColorBurn"},
    {EffectBlendMode::LinearBurn, BlendModeGroup::Darken, "OBSTitles.BlendModeLinearBurn", "OBSTitles.BlendShortLinearBurn"},
    {EffectBlendMode::DarkerColor, BlendModeGroup::Darken, "OBSTitles.BlendModeDarkerColor", "OBSTitles.BlendShortDarkerColor"},

    {EffectBlendMode::Lighten, BlendModeGroup::Lighten, "OBSTitles.BlendModeLighten", "OBSTitles.BlendShortLighten"},
    {EffectBlendMode::Screen, BlendModeGroup::Lighten, "OBSTitles.BlendModeScreen", "OBSTitles.BlendShortScreen"},
    {EffectBlendMode::ColorDodge, BlendModeGroup::Lighten, "OBSTitles.BlendModeColorDodge", "OBSTitles.BlendShortColorDodge"},
    {EffectBlendMode::Additive, BlendModeGroup::Lighten, "OBSTitles.BlendModeAdditive", "OBSTitles.BlendShortAdditive"},
    {EffectBlendMode::LighterColor, BlendModeGroup::Lighten, "OBSTitles.BlendModeLighterColor", "OBSTitles.BlendShortLighterColor"},

    {EffectBlendMode::Overlay, BlendModeGroup::Contrast, "OBSTitles.BlendModeOverlay", "OBSTitles.BlendShortOverlay"},
    {EffectBlendMode::SoftLight, BlendModeGroup::Contrast, "OBSTitles.BlendModeSoftLight", "OBSTitles.BlendShortSoftLight"},
    {EffectBlendMode::HardLight, BlendModeGroup::Contrast, "OBSTitles.BlendModeHardLight", "OBSTitles.BlendShortHardLight"},
    {EffectBlendMode::VividLight, BlendModeGroup::Contrast, "OBSTitles.BlendModeVividLight", "OBSTitles.BlendShortVividLight"},
    {EffectBlendMode::LinearLight, BlendModeGroup::Contrast, "OBSTitles.BlendModeLinearLight", "OBSTitles.BlendShortLinearLight"},
    {EffectBlendMode::PinLight, BlendModeGroup::Contrast, "OBSTitles.BlendModePinLight", "OBSTitles.BlendShortPinLight"},
    {EffectBlendMode::HardMix, BlendModeGroup::Contrast, "OBSTitles.BlendModeHardMix", "OBSTitles.BlendShortHardMix"},

    {EffectBlendMode::Difference, BlendModeGroup::Comparative, "OBSTitles.BlendModeDifference", "OBSTitles.BlendShortDifference"},
    {EffectBlendMode::Exclusion, BlendModeGroup::Comparative, "OBSTitles.BlendModeExclusion", "OBSTitles.BlendShortExclusion"},
    {EffectBlendMode::Subtract, BlendModeGroup::Comparative, "OBSTitles.BlendModeSubtract", "OBSTitles.BlendShortSubtract"},
    {EffectBlendMode::Divide, BlendModeGroup::Comparative, "OBSTitles.BlendModeDivide", "OBSTitles.BlendShortDivide"},

    {EffectBlendMode::Hue, BlendModeGroup::Component, "OBSTitles.BlendModeHue", "OBSTitles.BlendShortHue"},
    {EffectBlendMode::Saturation, BlendModeGroup::Component, "OBSTitles.BlendModeSaturation", "OBSTitles.BlendShortSaturation"},
    {EffectBlendMode::Color, BlendModeGroup::Component, "OBSTitles.BlendModeColor", "OBSTitles.BlendShortColor"},
    {EffectBlendMode::Luminosity, BlendModeGroup::Component, "OBSTitles.BlendModeLuminosity", "OBSTitles.BlendShortLuminosity"},

    {EffectBlendMode::StencilAlpha, BlendModeGroup::Alpha, "OBSTitles.BlendModeStencilAlpha", "OBSTitles.BlendShortStencilAlpha"},
    {EffectBlendMode::StencilLuma, BlendModeGroup::Alpha, "OBSTitles.BlendModeStencilLuma", "OBSTitles.BlendShortStencilLuma"},
    {EffectBlendMode::SilhouetteAlpha, BlendModeGroup::Alpha, "OBSTitles.BlendModeSilhouetteAlpha", "OBSTitles.BlendShortSilhouetteAlpha"},
    {EffectBlendMode::SilhouetteLuma, BlendModeGroup::Alpha, "OBSTitles.BlendModeSilhouetteLuma", "OBSTitles.BlendShortSilhouetteLuma"},
    {EffectBlendMode::AlphaAdd, BlendModeGroup::Alpha, "OBSTitles.BlendModeAlphaAdd", "OBSTitles.BlendShortAlphaAdd"},
};

inline const char *blend_mode_group_label_key(BlendModeGroup group)
{
    switch (group) {
    case BlendModeGroup::Darken: return "OBSTitles.BlendGroupDarken";
    case BlendModeGroup::Lighten: return "OBSTitles.BlendGroupLighten";
    case BlendModeGroup::Contrast: return "OBSTitles.BlendGroupContrast";
    case BlendModeGroup::Comparative: return "OBSTitles.BlendGroupComparative";
    case BlendModeGroup::Component: return "OBSTitles.BlendGroupComponent";
    case BlendModeGroup::Alpha: return "OBSTitles.BlendGroupAlpha";
    case BlendModeGroup::Normal: break;
    }
    return "OBSTitles.BlendGroupNormal";
}

/* Stencil, silhouette and alpha-add edit the coverage of what is below them. */
inline bool blend_mode_is_alpha_operator(EffectBlendMode mode)
{
    return mode >= EffectBlendMode::StencilAlpha && mode <= EffectBlendMode::AlphaAdd;
}

/* How an effect takes a compositing mode.
 *  None:   its pixels sit outside or behind the artwork, so a mode inside the
 *          layer could not show.
 *  Shader: the effect paints a colour and blends it itself.
 *  Mix:    the effected result is blended with the effect's input. */
enum class EffectBlendSupport { None, Shader, Mix };

inline EffectBlendSupport effect_blend_support(LayerEffectType type)
{
    switch (type) {
    case LayerEffectType::BackgroundColor:
    case LayerEffectType::Outline:
    case LayerEffectType::DropShadow:
    case LayerEffectType::LongShadow:
    case LayerEffectType::Glow:
    case LayerEffectType::MotionBlur:
    case LayerEffectType::TrimPaths:
        return EffectBlendSupport::None;
    case LayerEffectType::ColorOverlay:
    case LayerEffectType::InnerGlow:
    case LayerEffectType::InnerShadow:
    case LayerEffectType::LensFlare:
    case LayerEffectType::Vignette:
    case LayerEffectType::FourColorGradient:
        return EffectBlendSupport::Shader;
    default:
        return EffectBlendSupport::Mix;
    }
}

/* ── CPU math (compatibility compositor) ───────────────────────── */

inline double fxm_blend_channel(double b, double s, EffectBlendMode mode)
{
    const auto burn = [](double base, double src) {
        return base >= 1.0 ? 1.0 : src <= 0.0 ? 0.0 : 1.0 - std::min(1.0, (1.0 - base) / src);
    };
    const auto dodge = [](double base, double src) {
        return base <= 0.0 ? 0.0 : src >= 1.0 ? 1.0 : std::min(1.0, base / (1.0 - src));
    };
    switch (mode) {
    case EffectBlendMode::Multiply: return b * s;
    case EffectBlendMode::Additive: return std::min(1.0, b + s);
    case EffectBlendMode::Screen: return 1.0 - (1.0 - b) * (1.0 - s);
    case EffectBlendMode::Overlay:
        return b < 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s);
    case EffectBlendMode::Darken: return std::min(b, s);
    case EffectBlendMode::ColorBurn: return burn(b, s);
    case EffectBlendMode::LinearBurn: return std::max(0.0, b + s - 1.0);
    case EffectBlendMode::Lighten: return std::max(b, s);
    case EffectBlendMode::ColorDodge: return dodge(b, s);
    case EffectBlendMode::SoftLight: {
        if (s <= 0.5)
            return b - (1.0 - 2.0 * s) * b * (1.0 - b);
        const double d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : std::sqrt(b);
        return b + (2.0 * s - 1.0) * (d - b);
    }
    case EffectBlendMode::HardLight:
        return s <= 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s);
    case EffectBlendMode::VividLight:
        return s <= 0.5 ? burn(b, 2.0 * s) : dodge(b, 2.0 * s - 1.0);
    case EffectBlendMode::LinearLight: return std::clamp(b + 2.0 * s - 1.0, 0.0, 1.0);
    case EffectBlendMode::PinLight:
        return s <= 0.5 ? std::min(b, 2.0 * s) : std::max(b, 2.0 * s - 1.0);
    case EffectBlendMode::HardMix: return b + s >= 1.0 ? 1.0 : 0.0;
    case EffectBlendMode::Difference: return std::abs(b - s);
    case EffectBlendMode::Exclusion: return b + s - 2.0 * b * s;
    case EffectBlendMode::Subtract: return std::max(0.0, b - s);
    case EffectBlendMode::Divide: return b <= 0.0 ? 0.0 : s <= 0.0 ? 1.0 : std::min(1.0, b / s);
    default: return s;
    }
}

inline void fxm_blend_rgb(const double (&b)[3], const double (&s)[3], EffectBlendMode mode,
                          double (&out)[3])
{
    const auto lum = [](const double (&c)[3]) { return 0.30 * c[0] + 0.59 * c[1] + 0.11 * c[2]; };
    const auto sat = [](const double (&c)[3]) {
        return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]});
    };
    const auto set_lum = [&lum, &out](const double (&c)[3], double l) {
        const double delta = l - lum(c);
        for (int i = 0; i < 3; ++i) out[i] = c[i] + delta;
        const double y = lum(out);
        const double low = std::min({out[0], out[1], out[2]});
        const double high = std::max({out[0], out[1], out[2]});
        for (int i = 0; i < 3; ++i) {
            if (low < 0.0) out[i] = y + (out[i] - y) * y / std::max(y - low, 1e-6);
            if (high > 1.0) out[i] = y + (out[i] - y) * (1.0 - y) / std::max(high - y, 1e-6);
            out[i] = std::clamp(out[i], 0.0, 1.0);
        }
    };
    const auto set_sat = [](const double (&c)[3], double amount, double (&result)[3]) {
        const double low = std::min({c[0], c[1], c[2]});
        const double high = std::max({c[0], c[1], c[2]});
        for (int i = 0; i < 3; ++i)
            result[i] = high > low ? (c[i] - low) * amount / (high - low) : 0.0;
    };
    double tmp[3];
    switch (mode) {
    case EffectBlendMode::Hue: set_sat(s, sat(b), tmp); set_lum(tmp, lum(b)); return;
    case EffectBlendMode::Saturation: set_sat(b, sat(s), tmp); set_lum(tmp, lum(b)); return;
    case EffectBlendMode::Color: set_lum(s, lum(b)); return;
    case EffectBlendMode::Luminosity: set_lum(b, lum(s)); return;
    case EffectBlendMode::DarkerColor:
    case EffectBlendMode::LighterColor: {
        const bool source = mode == EffectBlendMode::DarkerColor ? lum(s) < lum(b) : lum(s) > lum(b);
        for (int i = 0; i < 3; ++i) out[i] = source ? s[i] : b[i];
        return;
    }
    default:
        for (int i = 0; i < 3; ++i) out[i] = fxm_blend_channel(b[i], s[i], mode);
        return;
    }
}

/* ── Shader math ───────────────────────────────────────────────── */

/* Replaces this line in shader sources that composite with a mode. */
inline constexpr const char *kFxmBlendMarker = "//FXM_BLEND_MODES";

inline constexpr const char *kFxmBlendHlsl = R"FXMBLEND(
float fxm_lum(float3 c) { return dot(c, float3(0.30, 0.59, 0.11)); }
float fxm_sat(float3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
float3 fxm_set_lum(float3 c, float l)
{
    c = c + (l - fxm_lum(c));
    float y = fxm_lum(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = y + ((c - y) * y) / max(y - n, 0.000001);
    if (x > 1.0) c = y + ((c - y) * (1.0 - y)) / max(x - y, 0.000001);
    return clamp(c, 0.0, 1.0);
}
float3 fxm_set_sat(float3 c, float s)
{
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    return x > n ? (c - n) * (s / (x - n)) : float3(0.0, 0.0, 0.0);
}
float fxm_burn(float b, float s)
{
    if (b >= 1.0) return 1.0;
    if (s <= 0.0) return 0.0;
    return 1.0 - min(1.0, (1.0 - b) / s);
}
float fxm_dodge(float b, float s)
{
    if (b <= 0.0) return 0.0;
    if (s >= 1.0) return 1.0;
    return min(1.0, b / (1.0 - s));
}
float fxm_soft(float b, float s)
{
    if (s <= 0.5) return b - (1.0 - 2.0 * s) * b * (1.0 - b);
    float d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : sqrt(b);
    return b + (2.0 * s - 1.0) * (d - b);
}
float fxm_hard(float b, float s) { return s <= 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s); }
float fxm_vivid(float b, float s) { return s <= 0.5 ? fxm_burn(b, 2.0 * s) : fxm_dodge(b, 2.0 * s - 1.0); }
float fxm_pin(float b, float s) { return s <= 0.5 ? min(b, 2.0 * s) : max(b, 2.0 * s - 1.0); }
float fxm_divide(float b, float s)
{
    if (b <= 0.0) return 0.0;
    if (s <= 0.0) return 1.0;
    return min(1.0, b / s);
}
float3 fxm_blend(float3 b, float3 s, int mode)
{
    if (mode == 1) return b * s;
    if (mode == 2) return min(b + s, float3(1.0, 1.0, 1.0));
    if (mode == 3) return 1.0 - (1.0 - b) * (1.0 - s);
    if (mode == 4) return lerp(2.0 * b * s, 1.0 - 2.0 * (1.0 - b) * (1.0 - s), step(float3(0.5, 0.5, 0.5), b));
    if (mode == 5) return fxm_set_lum(s, fxm_lum(b));
    if (mode == 7) return min(b, s);
    if (mode == 8) return float3(fxm_burn(b.r, s.r), fxm_burn(b.g, s.g), fxm_burn(b.b, s.b));
    if (mode == 9) return max(b + s - 1.0, float3(0.0, 0.0, 0.0));
    if (mode == 10) return fxm_lum(s) < fxm_lum(b) ? s : b;
    if (mode == 11) return max(b, s);
    if (mode == 12) return float3(fxm_dodge(b.r, s.r), fxm_dodge(b.g, s.g), fxm_dodge(b.b, s.b));
    if (mode == 13) return fxm_lum(s) > fxm_lum(b) ? s : b;
    if (mode == 14) return float3(fxm_soft(b.r, s.r), fxm_soft(b.g, s.g), fxm_soft(b.b, s.b));
    if (mode == 15) return float3(fxm_hard(b.r, s.r), fxm_hard(b.g, s.g), fxm_hard(b.b, s.b));
    if (mode == 16) return float3(fxm_vivid(b.r, s.r), fxm_vivid(b.g, s.g), fxm_vivid(b.b, s.b));
    if (mode == 17) return clamp(b + 2.0 * s - 1.0, 0.0, 1.0);
    if (mode == 18) return float3(fxm_pin(b.r, s.r), fxm_pin(b.g, s.g), fxm_pin(b.b, s.b));
    if (mode == 19) return step(float3(1.0, 1.0, 1.0), b + s);
    if (mode == 20) return abs(b - s);
    if (mode == 21) return b + s - 2.0 * b * s;
    if (mode == 22) return max(b - s, float3(0.0, 0.0, 0.0));
    if (mode == 23) return float3(fxm_divide(b.r, s.r), fxm_divide(b.g, s.g), fxm_divide(b.b, s.b));
    if (mode == 24) return fxm_set_lum(fxm_set_sat(s, fxm_sat(b)), fxm_lum(b));
    if (mode == 25) return fxm_set_lum(fxm_set_sat(b, fxm_sat(s)), fxm_lum(b));
    if (mode == 26) return fxm_set_lum(b, fxm_lum(s));
    return s;
}
float fxm_noise(float2 uv)
{
    float2 cell = floor(uv * 2048.0);
    return frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
}
/* Paints a colour over straight-alpha artwork with a compositing mode. */
float3 fxm_composite(float3 base, float3 source, float amount, int mode, float2 uv)
{
    if (mode == 6)
        return fxm_noise(uv) < amount ? source : base;
    return lerp(base, fxm_blend(base, source, mode), amount);
}
)FXMBLEND";

inline std::string fxm_shader_with_blend_modes(std::string source)
{
    const std::size_t marker = source.find(kFxmBlendMarker);
    if (marker != std::string::npos)
        source.replace(marker, std::string(kFxmBlendMarker).size(), kFxmBlendHlsl);
    return source;
}
