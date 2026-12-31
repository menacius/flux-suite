#pragma once

/* Turns the render state into render-graph passes: one pass per scene and
 * target that is visible somewhere, plus a crossfade while a transition
 * runs. */

#include "compositor-pipelines.h"
#include "render-graph.h"
#include "scene.h"
#include "sources/source.h"
#include "video-effects.h"
#include "sources/virtual-set-source.h"

#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

class Compositor {
public:
    using SourceLookup = std::function<Source *(SourceId)>;

    /* The source whose addToGraph took longest this frame, for the log of
     * a late frame. */
    struct SlowestSource {
        SourceId id = 0;
        SourceKind kind = SourceKind::TestPattern;
        double ms = 0;
    };
    const SlowestSource &slowestSource() const { return m_slowest; }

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
                     std::uint32_t height, const SourceLookup &sources, bool toneMapHdr,
                     float clearAlpha = 1.0f);

    /* One scene as the canvas shows it, at width x height (a thumbnail). */
    void buildScene(SourceFrameContext &frame, const RenderState &state, SceneId scene, CanvasId canvas,
                    RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                    bool toneMapHdr,
                    float clearAlpha = 1.0f);

private:
    struct Draw;
    /* A scene drawn inline in another: its canvas placed by a uniform scale
     * and offset into the target, its layers clipped to where it is. */
    struct Inset {
        float scale = 1, dx = 0, dy = 0;
        D3D12_RECT clip{};
    };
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
                               const std::vector<VideoFilter> &filters, bool toneMapHdr, const std::string &name,
                               const std::string &owner);
    /* A plugin's video filter: its regions drawn over the picture, which it
     * is also given when it wants one. Returns the result (or `from`). */
    /* desc: of the picture; super resolution enlarges it. */
    RGHandle applyNvidiaFilter(SourceFrameContext &frame, const VideoFilter &filter, RGHandle from,
                               RGTextureDesc &desc, const std::string &name, const std::string &key);
    RGHandle applyPluginFilter(SourceFrameContext &frame, const VideoFilter &filter, RGHandle from,
                               const RGTextureDesc &desc, const std::string &name, const std::string &owner);
    Lut *lut(SourceFrameContext &frame, const std::string &path);
    /* The picture a "dynamic_mask" filter looks through, in canvas units;
     * invalid when there is none. */
    RGHandle maskPicture(SourceFrameContext &frame, SourceId id, bool toneMapHdr);
    struct LumaTexture {
        ComPtr<ID3D12Resource> texture;
        bool failed = false;
    };
    /* A luma wipe's image (luma-wipes.h) on the GPU, uploaded once; nullptr
     * for the older patterns, drawn by formula. */
    ID3D12Resource *lumaWipe(SourceFrameContext &frame, int pattern);
    /* The draws of a scene's layers, at `opacity` of their own; inset: the
     * scene inline in another (its main canvas placed so in the target). */
    std::vector<Draw> sceneDraws(SourceFrameContext &frame, const RenderState &state, const Scene &scene,
                                 CanvasId canvas, std::uint32_t width, std::uint32_t height,
                                 const SourceLookup &sources, bool toneMapHdr, float opacity,
                                 const Inset *inset = nullptr);
    void renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene, CanvasId canvas,
                     RGHandle target, std::uint32_t width, std::uint32_t height, const SourceLookup &sources,
                     bool toneMapHdr,
                     float clearAlpha = 1.0f);
    void drawPass(SourceFrameContext &frame, const std::string &name, std::vector<Draw> draws, RGHandle target,
                  bool clear = true, float clearAlpha = 1.0f);
    /* The layers of a group drawn together, filtered, as one picture. */
    Draw groupDraw(SourceFrameContext &frame, std::vector<Draw> draws, const std::vector<VideoFilter> &filters,
                   std::uint32_t width, std::uint32_t height, bool toneMapHdr, const std::string &name,
                   const std::string &owner);
    const SourcePicture *picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources,
                                 bool toneMapHdr = false);
    /* A scene shown inside a virtual set, drawn at the canvas's size. */
    VirtualSetSource::Input setInput(SourceFrameContext &frame, SceneId scene, const SourceLookup &sources,
                                     bool toneMapHdr);
    /* A scene source: the scene's layers drawn as one picture of the canvas,
     * into a texture of width x height (the canvas's size, or smaller where
     * it shows smaller); the picture's size is the canvas's. Once a frame
     * for each size. */
    const SourcePicture *scenePicture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources,
                                      bool toneMapHdr, std::uint32_t width, std::uint32_t height,
                                      SceneId instead = 0); /* another scene in its place */
    /* FSR 1: the cropped picture upscaled to width x height and sharpened;
     * a picture in canvas units (PixelLayout::Linear), made once a frame. */
    const SourcePicture *upscaled(SourceFrameContext &frame, SourceId id, const SourcePicture &input,
                                  const LayerTransform &crop, std::uint32_t width, std::uint32_t height,
                                  bool toneMapHdr);

    std::map<SourceId, std::optional<SourcePicture>> m_pictures;
    SlowestSource m_slowest;
    std::map<std::tuple<SourceId, SceneId, bool, std::uint32_t, std::uint32_t>, std::optional<SourcePicture>>
        m_scenePictures;
    std::set<SceneId> m_building; /* scenes being drawn as sources: a scene in itself is not drawn */
    std::map<std::pair<SourceId, bool>, std::optional<SourcePicture>> m_filtered;
    std::map<std::string, SourcePicture> m_upscaled;
    const RenderState *m_state = nullptr;
    const SourceLookup *m_lookup = nullptr; /* of the build in progress */
    std::set<SourceId> m_masking;
    std::map<std::string, Lut> m_luts;
    /* Made in the background from the first frame on: the first effect of a
     * live programme does not wait for the driver to compile them all. */
    std::unique_ptr<VideoEffects> m_effects;
    std::future<std::unique_ptr<VideoEffects>> m_effectsMaking;
    std::map<int, LumaTexture> m_lumaWipes;
};

} // namespace flux::broadcaster::engine
