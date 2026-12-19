#pragma once

/* What the engine renders: scenes made of layers that show sources.
 *
 * The interface owns and edits this; it hands the engine an immutable
 * snapshot (RenderState) whenever something changes, so the render thread
 * never sees a half-edited scene. */

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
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

enum class LayerScaling { Bilinear, Fsr };

struct LayerTransform {
    /* Canvas pixels; the rectangle the source is drawn into. */
    float x = 0, y = 0, width = 1920, height = 1080;
    float rotation = 0;    /* degrees, around the centre */
    float opacity = 1;
    /* Source pixels cut from each edge. */
    float cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
    /* Until the operator moves it, the layer fits the source inside the
     * canvas (keeping aspect) whenever the source size changes. */
    bool fit = true;
    /* How it is scaled up when drawn larger than the source: bilinear, or
     * FSR 1 (edge-adaptive upscale, then sharpening by fsrSharpness, 0..1). */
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

/* A picture filter of a source or a scene, applied in order (as OBS's
 * effect filters): kind "color_correction", "chroma_key", "color_key",
 * "sharpen", "blur" or "lut"; values by key (missing keys take the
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

struct Layer {
    LayerId id = 0;
    SourceId source = 0;
    bool visible = true;
    bool locked = false;
    LayerTransform transform;
};

struct Scene {
    SceneId id = 0;
    std::string name;
    /* Top first, as the interface lists them; drawn last to first. */
    std::vector<Layer> layers;
    /* Layouts of further canvases. A canvas without one shows the main
     * layout scaled to cover it (centred, edges cropped). */
    std::map<CanvasId, std::vector<Layer>> canvasLayers;
    /* Filters on the whole scene, after its layers are drawn. */
    std::vector<VideoFilter> filters;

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

/* Fade: the two scenes mix (a crossfade). FadeBlack: the old scene fades to
 * black, then the new one in. Wipe: the new scene uncovers from the left.
 * Slide: the new scene pushes the old one out to the left. */
enum class TransitionKind { Cut, Fade, FadeBlack, Wipe, Slide };

const char *transition_kind_id(TransitionKind kind); /* stable, for saved files */
bool transition_kind_from_id(const std::string &id, TransitionKind &kind);

/* How far a transition's picture is, 0 to 1, from its share of the time. */
inline float transition_mix(double progress)
{
    const float t = float(std::clamp(progress, 0.0, 1.0));
    return t * t * (3.0f - 2.0f * t); /* eases in and out */
}

/* The level of the sound of what leaves and what comes in, with the picture:
 * fading to black fades one out and then the other in; the rest crossfade at
 * equal power, which keeps the loudness of two different sounds steady. */
struct TransitionLevels {
    float out = 0, in = 1;
};
TransitionLevels transition_levels(TransitionKind kind, double progress);

struct ActiveTransition {
    TransitionKind kind = TransitionKind::Fade;
    SceneId from = 0;
    double startSeconds = 0;  /* engine clock */
    double durationSeconds = 0;
};

struct RenderState {
    Canvas canvas;
    std::vector<CanvasInfo> canvases; /* besides the main one */
    /* The canvas the interface's program and preview monitors show. */
    CanvasId viewCanvas = kMainCanvas;
    std::vector<Scene> scenes;
    /* Filters of sources, wherever they are drawn. */
    std::map<SourceId, std::vector<VideoFilter>> sourceFilters;
    SceneId program = 0;
    SceneId preview = 0;
    bool previewEnabled = true; /* studio mode */
    /* Program fades from this scene to `program` while active. */
    bool transitionActive = false;
    ActiveTransition transition;
    /* The scene the preview goes to when the transition is over (the swap);
     * its sound fades in the preview meanwhile. `preview`: no change. */
    SceneId previewAfter = 0;

    /* The share of the time of the running transition gone by; 1 without one. */
    double transitionProgress(double seconds) const
    {
        if (!transitionActive || transition.durationSeconds <= 0.0)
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
};

} // namespace flux::broadcaster::engine
