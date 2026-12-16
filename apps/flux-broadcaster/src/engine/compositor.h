#pragma once

/* Turns the render state into render-graph passes: one pass per scene and
 * target that is visible somewhere, plus a crossfade while a transition
 * runs. */

#include "compositor-pipelines.h"
#include "render-graph.h"
#include "scene.h"
#include "sources/source.h"

#include <functional>
#include <map>
#include <optional>

namespace flux::broadcaster::engine {

class Compositor {
public:
    using SourceLookup = std::function<Source *(SourceId)>;

    struct Targets {
        RGHandle program;
        RGHandle preview; /* invalid: no preview */
    };

    /* Once per frame, before any build: a source drawn by several canvases
     * or feeds is imported or generated once. */
    void beginFrame();

    /* Declares the passes for a canvas's program (with a running transition)
     * and preview into frame.graph, rendered straight at width x height: a
     * smaller output draws the sources at its own size instead of scaling
     * the canvas afterwards. A size of another aspect is letterboxed.
     * toneMapHdr: the canvas is for SDR (monitors, SDR outputs), so HDR
     * sources are tone mapped into SDR range; SDR sources are unchanged. */
    void buildCanvas(SourceFrameContext &frame, const RenderState &state, CanvasId canvas, const Targets &targets,
                     std::uint32_t width, std::uint32_t height, const SourceLookup &sources, bool toneMapHdr);

    /* One source fitted into the target (an ISO recording). */
    void buildSource(SourceFrameContext &frame, SourceId source, RGHandle target, std::uint32_t width,
                     std::uint32_t height, const SourceLookup &sources, bool toneMapHdr);

    /* One scene as the canvas shows it, at width x height (a thumbnail). */
    void buildScene(SourceFrameContext &frame, const RenderState &state, SceneId scene, CanvasId canvas,
                    RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                    bool toneMapHdr);

private:
    struct Draw;
    void renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene, CanvasId canvas,
                     RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                     bool toneMapHdr);
    void drawPass(SourceFrameContext &frame, const std::string &name, std::vector<Draw> draws, RGHandle target);
    const SourcePicture *picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources);

    std::map<SourceId, std::optional<SourcePicture>> m_pictures;
};

} // namespace flux::broadcaster::engine
