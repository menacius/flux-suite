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
#include <string>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

class Compositor {
public:
    using SourceLookup = std::function<Source *(SourceId)>;

    struct Targets {
        RGHandle program;
        RGHandle preview; /* invalid: no preview */
    };

    /* Once per frame, before any build: a source drawn by several canvases
     * or feeds is imported or generated (and filtered) once. The state must
     * live until the frame is built. */
    void beginFrame(const RenderState &state);

    /* Declares the passes for a canvas's program (with a running transition)
     * and preview into frame.graph, rendered straight at width x height: a
     * smaller output draws the sources at its own size instead of scaling
     * the canvas afterwards. A size of another aspect is letterboxed.
     * toneMapHdr: the canvas is for SDR (monitors, SDR outputs), so HDR
     * sources are tone mapped into SDR range; SDR sources are unchanged.
     * keys false: a clean feed, without the downstream keyer. */
    void buildCanvas(SourceFrameContext &frame, const RenderState &state, CanvasId canvas, const Targets &targets,
                     std::uint32_t width, std::uint32_t height, const SourceLookup &sources, bool toneMapHdr,
                     bool keys = true);

    /* One source fitted into the target (an ISO recording). */
    void buildSource(SourceFrameContext &frame, SourceId source, RGHandle target, std::uint32_t width,
                     std::uint32_t height, const SourceLookup &sources, bool toneMapHdr);

    /* One scene as the canvas shows it, at width x height (a thumbnail). */
    void buildScene(SourceFrameContext &frame, const RenderState &state, SceneId scene, CanvasId canvas,
                    RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                    bool toneMapHdr);

private:
    struct Draw;
    struct Lut {
        ComPtr<ID3D12Resource> texture;
        std::uint32_t size = 0;
        bool uploaded = false;
        bool failed = false;
    };
    /* The picture a layer draws: the source's own, or its filtered one. */
    const SourcePicture *shown(SourceFrameContext &frame, SourceId id, const SourceLookup &sources, bool toneMapHdr);
    /* Runs filters on a picture; the result is in canvas units with
     * straight alpha (PixelLayout::Linear). */
    SourcePicture applyFilters(SourceFrameContext &frame, const SourcePicture &input,
                               const std::vector<VideoFilter> &filters, bool toneMapHdr, const std::string &name);
    Lut *lut(SourceFrameContext &frame, const std::string &path);
    /* The draws of a scene's layers, at `opacity` of their own. */
    std::vector<Draw> sceneDraws(SourceFrameContext &frame, const RenderState &state, const Scene &scene,
                                 CanvasId canvas, std::uint32_t width, std::uint32_t height,
                                 const SourceLookup &sources, bool toneMapHdr, float opacity);
    void renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene, CanvasId canvas,
                     RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                     bool toneMapHdr);
    void drawPass(SourceFrameContext &frame, const std::string &name, std::vector<Draw> draws, RGHandle target,
                  bool clear = true);
    const SourcePicture *picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources);
    /* FSR 1: the cropped picture upscaled to width x height and sharpened;
     * a picture in canvas units (PixelLayout::Linear), made once a frame. */
    const SourcePicture *upscaled(SourceFrameContext &frame, SourceId id, const SourcePicture &input,
                                  const LayerTransform &crop, std::uint32_t width, std::uint32_t height,
                                  bool toneMapHdr);

    std::map<SourceId, std::optional<SourcePicture>> m_pictures;
    std::map<std::pair<SourceId, bool>, std::optional<SourcePicture>> m_filtered;
    std::map<std::string, SourcePicture> m_upscaled;
    const RenderState *m_state = nullptr;
    std::map<std::string, Lut> m_luts;
};

} // namespace flux::broadcaster::engine
