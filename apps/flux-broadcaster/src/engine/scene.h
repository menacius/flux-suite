#pragma once

/* What the engine renders: scenes made of layers that show sources.
 *
 * The interface owns and edits this; it hands the engine an immutable
 * snapshot (RenderState) whenever something changes, so the render thread
 * never sees a half-edited scene. */

#include "wipe-patterns.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

using SourceId = std::uint64_t;
using SceneId = std::uint64_t;
using LayerId = std::uint64_t;
/* 0 is the main canvas; other canvases (a vertical one for short-form
 * platforms) have their own ids. */
using CanvasId = std::uint64_t;
constexpr CanvasId kMainCanvas = 0;

struct Canvas {
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t fps = 60;
};

/* A further canvas: same scenes and frame rate as the main one, its own
 * size and, per scene, optionally its own layout. */
struct CanvasInfo {
    CanvasId id = 0;
    std::string name;
    std::uint32_t width = 1080;
    std::uint32_t height = 1920;
};

enum class LayerScaling { Bilinear, Point, Bicubic, Lanczos, Area, Fsr, Count };

/* Stable ids, as below; unknown ones are Bilinear. */
inline constexpr const char *kLayerScalingIds[] = {"bilinear", "point", "bicubic", "lanczos", "area", "fsr"};
inline const char *layer_scaling_id(LayerScaling scaling) { return kLayerScalingIds[static_cast<int>(scaling)]; }
inline LayerScaling layer_scaling_from_id(const std::string &id)
{
    for (int i = 0; i < static_cast<int>(LayerScaling::Count); ++i)
        if (id == kLayerScalingIds[i])
            return static_cast<LayerScaling>(i);
    return LayerScaling::Bilinear;
}

/* How a layer is mixed with what is under it, OBS's blending modes, in linear
 * light (as the canvas is). */
enum class LayerBlend { Normal, Additive, Subtract, Screen, Multiply, Lighten, Darken, Count };

/* Stable ids, for saved files and the interface; unknown ones are Normal. */
inline constexpr const char *kLayerBlendIds[] = {"normal", "additive", "subtract", "screen",
                                                 "multiply", "lighten", "darken"};
inline const char *layer_blend_id(LayerBlend blend) { return kLayerBlendIds[static_cast<int>(blend)]; }
inline LayerBlend layer_blend_from_id(const std::string &id)
{
    for (int i = 0; i < static_cast<int>(LayerBlend::Count); ++i)
        if (id == kLayerBlendIds[i])
            return static_cast<LayerBlend>(i);
    return LayerBlend::Normal;
}

/* How a source stands in its bounding box, OBS's bounding box types. */
enum class LayerBounds { None, Stretch, ScaleInner, ScaleOuter, ScaleToWidth, ScaleToHeight, MaxOnly, Count };

/* Stable ids, as above; unknown ones are None. */
inline constexpr const char *kLayerBoundsIds[] = {"none", "stretch", "scale_inner", "scale_outer",
                                                  "scale_to_width", "scale_to_height", "max_only"};
inline const char *layer_bounds_id(LayerBounds bounds) { return kLayerBoundsIds[static_cast<int>(bounds)]; }
inline LayerBounds layer_bounds_from_id(const std::string &id)
{
    for (int i = 0; i < static_cast<int>(LayerBounds::Count); ++i)
        if (id == kLayerBoundsIds[i])
            return static_cast<LayerBounds>(i);
    return LayerBounds::None;
}

struct LayerTransform {
    /* Canvas pixels; the rectangle the source is drawn into, or with
     * `bounds` the box it stands in (content_transform). */
    float x = 0, y = 0, width = 1920, height = 1080;
    float rotation = 0;    /* degrees, around the centre */
    float opacity = 1;
    /* Source pixels cut from each edge. */
    float cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
    bool flipH = false, flipV = false;
    /* Until the operator moves it, the layer fits the source inside the
     * canvas (keeping aspect) whenever the source size changes. */
    bool fit = true;
    /* The bounding box: how the source fills it, where it stands in it
     * (0..8: left to right, then top to bottom; 4 the middle), and whether
     * what is outside the box is cut off. */
    LayerBounds bounds = LayerBounds::None;
    int boundsAlign = 4;
    bool boundsCrop = false;
    /* Without a box: the size of the picture (its crop taken off) the
     * rectangle was set for, so that a source that changes size keeps its
     * scale, as in OBS; 0: not known, the rectangle stays as it is. */
    float forWidth = 0, forHeight = 0;
    /* How it is scaled: bilinear (as drawn); point, bicubic, Lanczos or area,
     * OBS's scale filtering, up and down; or FSR 1 where drawn larger than the
     * source (edge-adaptive upscale, then sharpening by fsrSharpness, 0..1). */
    LayerScaling scaling = LayerScaling::Bilinear;
    float fsrSharpness = 0.9f;
};

/* The rectangle that fits a source of the given size inside the canvas,
 * centred, keeping its aspect ratio. */
inline LayerTransform fit_to_canvas(const Canvas &canvas, std::uint32_t width, std::uint32_t height,
                                    LayerTransform base = {})
{
    if (width == 0 || height == 0)
        return base;
    const float scale = std::min(float(canvas.width) / float(width), float(canvas.height) / float(height));
    base.width = float(width) * scale;
    base.height = float(height) * scale;
    base.x = (float(canvas.width) - base.width) * 0.5f;
    base.y = (float(canvas.height) - base.height) * 0.5f;
    return base;
}

/* What the crop leaves of a source of the given size. */
inline float cropped_width(const LayerTransform &t, std::uint32_t width)
{
    return std::max(1.0f, float(width) - t.cropLeft - t.cropRight);
}
inline float cropped_height(const LayerTransform &t, std::uint32_t height)
{
    return std::max(1.0f, float(height) - t.cropTop - t.cropBottom);
}

/* The layer's rectangle (or its box) now, for a source of the given size: a
 * fitted one resolved; one without a box at the scale it was set to, its top
 * left corner in place. */
inline LayerTransform settled_transform(const Canvas &canvas, std::uint32_t width, std::uint32_t height,
                                        LayerTransform t)
{
    if (width == 0 || height == 0)
        return t;
    const float w = cropped_width(t, width), h = cropped_height(t, height);
    if (t.fit) {
        const float scale = std::min(float(canvas.width) / w, float(canvas.height) / h);
        t.width = w * scale;
        t.height = h * scale;
        t.x = (float(canvas.width) - t.width) * 0.5f;
        t.y = (float(canvas.height) - t.height) * 0.5f;
        t.bounds = LayerBounds::None;
    } else if (t.bounds == LayerBounds::None && t.forWidth > 0 && t.forHeight > 0 &&
               (std::abs(t.forWidth - w) > 0.01f || std::abs(t.forHeight - h) > 0.01f)) {
        const float a = t.rotation * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
        const float nw = t.width * w / t.forWidth, nh = t.height * h / t.forHeight;
        const float gx = (nw - t.width) * 0.5f, gy = (nh - t.height) * 0.5f;
        t.x += gx * c - gy * s - gx;
        t.y += gx * s + gy * c - gy;
        t.width = nw;
        t.height = nh;
    }
    t.fit = false;
    t.forWidth = w;
    t.forHeight = h;
    return t;
}

/* Where the source is drawn: the settled rectangle, or the source's place in
 * its box (turned about the box's middle), with what is cut off as crop. */
inline LayerTransform content_transform(const Canvas &canvas, std::uint32_t width, std::uint32_t height,
                                        const LayerTransform &transform)
{
    LayerTransform t = settled_transform(canvas, width, height, transform);
    if (width == 0 || height == 0 || t.bounds == LayerBounds::None)
        return t;
    const float w = cropped_width(t, width), h = cropped_height(t, height);
    const float across = t.width / w, down = t.height / h;
    float sx = across, sy = down;
    switch (t.bounds) {
    case LayerBounds::ScaleInner: sx = sy = std::min(across, down); break;
    case LayerBounds::ScaleOuter: sx = sy = std::max(across, down); break;
    case LayerBounds::ScaleToWidth: sx = sy = across; break;
    case LayerBounds::ScaleToHeight: sx = sy = down; break;
    case LayerBounds::MaxOnly: sx = sy = std::min(1.0f, std::min(across, down)); break;
    default: break;
    }
    const float ax = float(t.boundsAlign % 3) * 0.5f, ay = float(t.boundsAlign / 3) * 0.5f;
    float cw = w * sx, ch = h * sy;
    if (t.boundsCrop) {
        /* A flipped picture shows its other side at each edge. */
        if (cw > t.width + 0.01f) {
            const float over = (cw - t.width) / sx;
            (t.flipH ? t.cropRight : t.cropLeft) += over * ax;
            (t.flipH ? t.cropLeft : t.cropRight) += over * (1.0f - ax);
            cw = t.width;
        }
        if (ch > t.height + 0.01f) {
            const float over = (ch - t.height) / sy;
            (t.flipV ? t.cropBottom : t.cropTop) += over * ay;
            (t.flipV ? t.cropTop : t.cropBottom) += over * (1.0f - ay);
            ch = t.height;
        }
    }
    /* Its middle from the box's, turned with the box. */
    const float dx = (t.width - cw) * (ax - 0.5f), dy = (t.height - ch) * (ay - 0.5f);
    const float a = t.rotation * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
    t.x += t.width * 0.5f + dx * c - dy * s - cw * 0.5f;
    t.y += t.height * 0.5f + dx * s + dy * c - ch * 0.5f;
    t.width = cw;
    t.height = ch;
    return t;
}

/* A picture filter of a source or a scene, applied in order (as OBS's
 * effect filters): kind "color_correction", "chroma_key", "color_key",
 * "sharpen", "lut", one of VideoEffects' (video-effects.h) or a plugin's;
 * values by key (missing keys take the
 * defaults; colours are 0xRRGGBB); file is the LUT (.cube). */
struct VideoFilter {
    std::string kind;
    std::string name;
    bool enabled = true;
    std::map<std::string, double> values;
    std::string file;

    double value(const std::string &key, double fallback) const
    {
        const auto found = values.find(key);
        return found == values.end() ? fallback : found->second;
    }
    bool operator==(const VideoFilter &) const = default;
};

inline bool has_enabled(const std::vector<VideoFilter> &filters)
{
    return std::any_of(filters.begin(), filters.end(), [](const VideoFilter &f) { return f.enabled; });
}

/* The four ways a transition moves. */
enum class Direction { Left, Right, Up, Down };

/* How a layer appears or goes when it is shown or hidden (as OBS's show and
 * hide transitions). */
struct ItemTransition {
    enum class Kind { None, Fade, Slide, Swipe };
    Kind kind = Kind::None;
    Direction direction = Direction::Left;
    int ms = 300;

    bool operator==(const ItemTransition &) const = default;
};

struct Layer {
    LayerId id = 0;
    SourceId source = 0;
    /* The camera a virtual set is seen from here; empty: the one its source
     * is on. For the engine that is `view`, a source that shows the same set
     * from that camera (0: `source` itself); the rest, its sound and whether
     * it is on air, stays `source`'s. `view` is only in a RenderState. */
    std::string camera;
    SourceId view = 0;
    SourceId pictured() const { return view ? view : source; }
    /* A scene source: the scene drawn instead of the source's (the same with
     * other cameras). 0: its own. Only in a RenderState too. */
    SceneId shownScene = 0;
    bool visible = true;
    bool locked = false;
    LayerTransform transform;
    LayerBlend blend = LayerBlend::Normal;
    /* The interface's: its own eye (`visible` is that and its folder's), the
     * folder it is listed in (0: none) and its colour label ("": none). */
    bool eye = true;
    int group = 0;
    std::string color;
    ItemTransition show, hide;
    /* A transition for one change only (Scene Automations): `next` waits for
     * the change, `once` is the one running. Neither is saved. */
    std::optional<ItemTransition> next, once;
    const ItemTransition &transitionNow() const { return once ? *once : visible ? show : hide; }
    /* When `visible` last changed (engine clock); 0: not since it was made. */
    double changed = 0;

    /* How far the show or hide transition is, 0..1; 1 when none runs. */
    double itemProgress(double seconds) const
    {
        const ItemTransition &t = transitionNow();
        if (changed <= 0.0 || t.kind == ItemTransition::Kind::None || t.ms <= 0)
            return 1.0;
        return std::clamp((seconds - changed) * 1000.0 / t.ms, 0.0, 1.0);
    }
    /* Visible, or still on its way out. */
    bool drawn(double seconds) const { return visible || itemProgress(seconds) < 1.0; }
};

/* A folder of layers in the Sources list, shown, hidden, locked and moved as
 * one. Its layers are next to each other. */
struct LayerGroup {
    int id = 0;
    std::string name;
    bool visible = true;
    bool locked = false;
    bool expanded = true;
    /* Filters on the group's layers drawn together, before they join the rest
     * of the scene. */
    std::vector<VideoFilter> filters;
};

struct Scene {
    SceneId id = 0;
    std::string name;
    /* Top first, as the interface lists them; drawn last to first. */
    std::vector<Layer> layers;
    std::vector<LayerGroup> groups;
    /* Layouts of further canvases. A canvas without one shows the main
     * layout scaled to cover it (centred, edges cropped). */
    std::map<CanvasId, std::vector<Layer>> canvasLayers;
    /* Filters on the whole scene, after its layers are drawn. */
    std::vector<VideoFilter> filters;
    /* Left out of the Scenes dock's list unless it shows all scenes. */
    bool hidden = false;
    /* Marks the scene in the dock (#rrggbb); empty: none. */
    std::string color;

    /* The layers drawn on a canvas, and whether they are in that canvas's
     * own coordinates (false: main-canvas coordinates, to be mapped). */
    const std::vector<Layer> &layersFor(CanvasId canvas, bool *own = nullptr) const
    {
        if (canvas != kMainCanvas) {
            const auto found = canvasLayers.find(canvas);
            if (found != canvasLayers.end()) {
                if (own)
                    *own = true;
                return found->second;
            }
        }
        if (own)
            *own = canvas == kMainCanvas;
        return layers;
    }
};

/* The transitions, as OBS's. Cut: at once. Fade: the two scenes mix (a
 * crossfade). FadeColor: the old scene fades to a colour, then the new one
 * in. Swipe: one scene is drawn across the other. Slide: the new scene pushes
 * the old one out. LumaWipe: the new scene comes in through a pattern.
 * Stinger: a video plays over the programme and the scenes are cut under it
 * at a chosen point. */
enum class TransitionKind { Cut, Fade, FadeColor, Swipe, Slide, LumaWipe, Stinger };

const char *transition_kind_id(TransitionKind kind); /* stable, for saved files */
bool transition_kind_from_id(const std::string &id, TransitionKind &kind);

/* The luma wipe's patterns, by stable id (kWipePatterns): the index is what
 * the shader draws. */

/* The timing of OBS's transitions (plugins/obs-transitions). The time goes
 * evenly from 0 to 1; Swipe and Slide move by cubic_ease_in_out of it, Fade
 * and Luma Wipe by the time itself, Fade to Color by smoothstep on each side
 * of its point (in the shader). */
inline float cubic_ease_in_out(float t)
{
    if (t < 0.5f)
        return 4.0f * t * t * t;
    const float temp = 2.0f * t - 2.0f;
    return (t - 1.0f) * temp * temp + 1.0f;
}

/* OBS's smoothstep (transition-fade-to-color.c), from min to max. */
inline float obs_smoothstep(float min, float max, float x)
{
    const float d = max - min;
    x = d != 0.0f ? std::clamp((x - min) / d, 0.0f, 1.0f) : (x >= max ? 1.0f : 0.0f);
    return x * x * (3.0f - 2.0f * x);
}

/* How far the picture of a transition of this kind is, from its share of the
 * time: what the shader gets. Fade to Color gets the time itself. */
inline float transition_picture(TransitionKind kind, double progress)
{
    const float t = float(std::clamp(progress, 0.0, 1.0));
    return kind == TransitionKind::Swipe || kind == TransitionKind::Slide ? cubic_ease_in_out(t) : t;
}

struct ActiveTransition {
    TransitionKind kind = TransitionKind::Fade;
    SceneId from = 0;
    double startSeconds = 0;  /* engine clock */
    double durationSeconds = 0;
    /* 0 or more: held there by hand (the T-bar), instead of following the clock. */
    double manual = -1;
    Direction direction = Direction::Left;
    bool swipeIn = false;          /* Swipe: the new scene comes over the old one */
    std::uint32_t color = 0;       /* FadeColor, 0xRRGGBB */
    float colorPoint = 0.5f;       /* FadeColor: the share at which it is all colour */
    int pattern = 0;               /* LumaWipe: an index into kWipePatterns */
    float softness = 0.03f;        /* LumaWipe: the width of its edge */
    bool invert = false;           /* LumaWipe */
    SourceId media = 0;            /* Stinger: the video */
    float point = 0.5f;            /* Stinger: the share at which the scenes are cut */
    /* The sound of any kind but a cut. Own: as the kind does by itself (a
     * stinger and a fade to colour out and then in, the rest crossfaded).
     * Out to the transition point and then in; crossfaded; out to the point
     * and then cut in; or cut at the point and then faded in. */
    enum class AudioFade { Own, OutThenIn, Crossfade, OutThenCut, CutThenIn };
    AudioFade audioFade = AudioFade::Own;
    /* Stinger, as shares of its time: how long after its start the sound that
     * leaves is silent (faded until then, or cut there), and how long before
     * its video's end the sound that comes stops being silent (faded in from
     * there to the end, or cut in there). A crossfade runs between the two.
     * 0: that side is as without it, by the transition point. */
    float audioIn = 0, audioOut = 0;
    /* Stinger with a track matte (OBS's): the scenes mix by the matte's
     * brightness instead of cutting at the point (which is then the sound's
     * only). Horizontal: the stinger on the left of the video, the matte on
     * the right; Vertical: the stinger on top, the matte below; Mask: the
     * video is all matte, and no stinger is drawn. */
    enum class Matte { None, Horizontal, Vertical, Mask };
    Matte matte = Matte::None;
    bool invertMatte = false;
    /* Stinger: the share of the time its video lasts; after it (OBS's last
     * quarter of a second) the video is no longer drawn, as OBS clears it. */
    float videoEnd = 1.0f;
};

/* The level of the sound of what leaves and what comes in, by the
 * transition's AudioFade, moving as its picture does. What both scenes have
 * stays as it is, unless a stinger has a time of its own for its sound: then
 * it goes out and comes back in too. */
struct TransitionLevels {
    float out = 0, in = 1, both = 1;
};
TransitionLevels transition_levels(const ActiveTransition &transition, double progress);

/* The share of a transition at which the incoming scene takes over: a
 * stinger's transition point, a fade to colour's full colour, a cut's start,
 * halfway for the rest. */
double transition_point(const ActiveTransition &transition);

/* The downstream keyer: a scene's layers, or one source fitted to the canvas,
 * drawn over the program after its transition. Not on the preview. */
struct DownstreamKey {
    SceneId scene = 0;   /* one of the two */
    SourceId source = 0;
    /* Its opacity fades from `from` to `to`, starting at `start` (engine clock). */
    float from = 0, to = 0;
    double start = 0, seconds = 0;
    /* How it comes and goes, from the same two numbers (Kind::None: a cut).
     * ms 0: the keyer's own time. */
    ItemTransition transition{ItemTransition::Kind::Fade, Direction::Left, 0};
    /* Above the Transitions layer of the keyer: drawn over the transition.
     * Below it, the key is part of the scenes the transition goes between. */
    bool overTransition = true;

    float level(double time) const
    {
        if (seconds <= 0.0)
            return to;
        const float t = float(std::clamp((time - start) / seconds, 0.0, 1.0));
        return from + (to - from) * t;
    }
};

struct RenderState {
    Canvas canvas;
    std::vector<CanvasInfo> canvases; /* besides the main one */
    /* The canvas the interface's program and preview monitors show. */
    CanvasId viewCanvas = kMainCanvas;
    std::vector<Scene> scenes;
    std::vector<DownstreamKey> keys; /* bottom first */
    /* Filters of sources, wherever they are drawn. */
    std::map<SourceId, std::vector<VideoFilter>> sourceFilters;
    /* Graphics with a 9:16 design: the hidden source drawing it, which
     * canvases taller than wide draw in the graphic's place. */
    std::map<SourceId, SourceId> tallViews;
    SceneId program = 0;
    SceneId preview = 0;
    /* Scenes still loading when the collection opened: black until ready. */
    std::set<SceneId> held;
    bool previewEnabled = true; /* studio mode */
    /* Program fades from this scene to `program` while active. */
    bool transitionActive = false;
    ActiveTransition transition;
    /* Videos of stinger transitions, kept open so they start at once. */
    std::vector<SourceId> stingers;
    /* Fade to black, over the program and its keys: from `blackFrom` to
     * `blackTo`, starting at `blackStart`. */
    float blackFrom = 0, blackTo = 0;
    double blackStart = 0, blackSeconds = 0;

    float black(double time) const
    {
        if (blackSeconds <= 0.0)
            return blackTo;
        const float t = float(std::clamp((time - blackStart) / blackSeconds, 0.0, 1.0));
        return blackFrom + (blackTo - blackFrom) * t;
    }
    /* The scene the preview goes to when the transition is over (the swap);
     * its sound fades in the preview meanwhile. `preview`: no change. */
    SceneId previewAfter = 0;

    /* The share of the time of the running transition gone by; 1 without one. */
    double transitionProgress(double seconds) const
    {
        if (!transitionActive)
            return 1.0;
        if (transition.manual >= 0.0)
            return std::min(transition.manual, 1.0);
        if (transition.durationSeconds <= 0.0)
            return 1.0;
        return std::clamp((seconds - transition.startSeconds) / transition.durationSeconds, 0.0, 1.0);
    }

    /* Size of a canvas (the main one when the id is unknown); fps is shared. */
    Canvas canvasSize(CanvasId id) const
    {
        for (const CanvasInfo &info : canvases)
            if (info.id == id)
                return Canvas{info.width, info.height, canvas.fps};
        return canvas;
    }
    bool hasCanvas(CanvasId id) const
    {
        return id == kMainCanvas ||
               std::any_of(canvases.begin(), canvases.end(), [id](const CanvasInfo &c) { return c.id == id; });
    }

    const Scene *find(SceneId id) const
    {
        for (const Scene &scene : scenes)
            if (scene.id == id)
                return &scene;
        return nullptr;
    }
    /* What the program and preview draw for a scene. */
    const Scene *drawn(SceneId id) const { return held.count(id) ? nullptr : find(id); }
};

} // namespace flux::broadcaster::engine
