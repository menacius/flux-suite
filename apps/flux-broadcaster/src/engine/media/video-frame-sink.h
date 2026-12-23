#pragma once

/* What the render thread hands encoded outputs: each frame of a feed (a
 * canvas, or one source on its own), rendered at the sink's size and
 * converted on the GPU to the sink's colour format (NV12 or P010) into a
 * texture the sink owns. */

#include "video-color.h"

#include <d3d12.h>

#include <cstdint>

namespace flux::broadcaster::media {

struct VideoFeed {
    enum class Kind { Canvas, Source, Preview, Scene };
    Kind kind = Kind::Canvas;
    std::uint64_t id = 0; /* canvas id (0: main; also for Preview), source id or scene id */
    bool clean = false;   /* a canvas without the downstream keyer's pictures */

    bool operator==(const VideoFeed &) const = default;
    auto operator<=>(const VideoFeed &) const = default;
};

class VideoFrameSink {
public:
    virtual ~VideoFrameSink() = default;

    virtual VideoFeed feed() const = 0;

    /* The colour format of the texture: NV12 for VideoColor::Sdr, P010
     * otherwise. */
    virtual VideoColor color() const = 0;

    /* Render thread, once per tick. Returns the NV12/P010 texture (any even size,
     * D3D12_RESOURCE_STATE_COMMON, render-target capable) to render this
     * frame into, or nullptr to skip the frame. time is the nominal media
     * clock time of the tick. */
    virtual ID3D12Resource *beginFrame(double time) = 0;

    /* Render thread, after submission: the texture from beginFrame() is
     * complete when fence reaches value. A null fence means the frame was
     * not drawn after all. */
    virtual void endFrame(ID3D12Fence *fence, std::uint64_t value) = 0;
};

} // namespace flux::broadcaster::media
