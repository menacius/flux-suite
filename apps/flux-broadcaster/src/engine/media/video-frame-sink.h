#pragma once

/* What the render thread hands encoded outputs: each program frame,
 * converted to NV12 on the GPU into a texture the sink owns. */

#include <d3d12.h>

#include <cstdint>

namespace flux::broadcaster::media {

class VideoFrameSink {
public:
    virtual ~VideoFrameSink() = default;

    /* Render thread, once per tick. Returns the NV12 texture (canvas size,
     * D3D12_RESOURCE_STATE_COMMON, render-target capable) to convert this
     * frame into, or nullptr to skip the frame. time is the nominal media
     * clock time of the tick. */
    virtual ID3D12Resource *beginFrame(double time) = 0;

    /* Render thread, after submission: the texture from beginFrame() is
     * complete when fence reaches value. A null fence means the frame was
     * not drawn after all. */
    virtual void endFrame(ID3D12Fence *fence, std::uint64_t value) = 0;
};

} // namespace flux::broadcaster::media
