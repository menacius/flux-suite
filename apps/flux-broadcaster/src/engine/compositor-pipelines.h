#pragma once

/* Root signature and pipeline states for the compositor shaders
 * (shaders/compositor.hlsl). */

#include "d3d12/d3d12-context.h"

#include <array>

namespace flux::broadcaster::engine {

/* Matches cbuffer Draw in compositor.hlsl. */
struct DrawConstants {
    float row0[4];
    float row1[4];
    float uvRect[4];
    float params[4]; /* opacity, time, mix, target aspect */
};
static_assert(sizeof(DrawConstants) == 64);

enum class Pipeline {
    LayerRgba,     /* straight alpha */
    LayerRgbx,     /* source alpha ignored */
    LayerNv12,
    TestPattern,
    Copy,
    Crossfade,
    Count
};

class CompositorPipelines {
public:
    /* Every pipeline renders to targetFormat. */
    CompositorPipelines(ID3D12Device *device, DXGI_FORMAT targetFormat);

    ID3D12RootSignature *rootSignature() const { return m_root.Get(); }
    ID3D12PipelineState *get(Pipeline pipeline) const { return m_pipelines[static_cast<int>(pipeline)].Get(); }

    /* Root parameter 0: DrawConstants; 1: SRV table (t0, t1). */
    static constexpr UINT kConstantsParameter = 0;
    static constexpr UINT kTextureTableParameter = 1;

private:
    ComPtr<ID3D12RootSignature> m_root;
    std::array<ComPtr<ID3D12PipelineState>, static_cast<int>(Pipeline::Count)> m_pipelines;
};

} // namespace flux::broadcaster::engine
