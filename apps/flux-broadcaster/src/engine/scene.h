#pragma once

/* What the engine renders: scenes made of layers that show sources.
 *
 * The interface owns and edits this; it hands the engine an immutable
 * snapshot (RenderState) whenever something changes, so the render thread
 * never sees a half-edited scene. */

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

using SourceId = std::uint64_t;
using SceneId = std::uint64_t;
using LayerId = std::uint64_t;

struct Canvas {
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t fps = 60;
};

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
};

enum class TransitionKind { Cut, Fade };

struct ActiveTransition {
    SceneId from = 0;
    double startSeconds = 0;  /* engine clock */
    double durationSeconds = 0;
};

struct RenderState {
    Canvas canvas;
    std::vector<Scene> scenes;
    SceneId program = 0;
    SceneId preview = 0;
    bool previewEnabled = true; /* studio mode */
    /* Program fades from this scene to `program` while active. */
    bool transitionActive = false;
    ActiveTransition transition;

    const Scene *find(SceneId id) const
    {
        for (const Scene &scene : scenes)
            if (scene.id == id)
                return &scene;
        return nullptr;
    }
};

} // namespace flux::broadcaster::engine
