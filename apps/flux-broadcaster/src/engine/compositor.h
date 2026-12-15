#pragma once

/* Turns the render state into render-graph passes: one pass per scene that
 * is visible somewhere, plus a crossfade while a transition runs. */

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
        RGHandle preview; /* invalid when studio mode is off */
    };

    /* Declares this frame's passes into frame.graph. */
    void build(SourceFrameContext &frame, const RenderState &state, const SourceLookup &sources,
               const Targets &targets);

private:
    void renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene, RGHandle target,
                     const SourceLookup &sources);
    const SourcePicture *picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources);

    /* Pictures of this frame, so a source shown in two scenes is imported
     * or generated once. */
    std::map<SourceId, std::optional<SourcePicture>> m_pictures;
};

} // namespace flux::broadcaster::engine
