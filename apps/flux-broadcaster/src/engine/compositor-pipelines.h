#pragma once

/* Root signature and pipeline states for the compositor shaders
 * (shaders/compositor.hlsl). */

#include "d3d12/d3d12-context.h"

#include <array>

namespace flux::broadcaster::engine {

/* Canvases and everything composited: linear light, Rec.709 primaries,
 * 1.0 = SDR reference white. */
inline constexpr DXGI_FORMAT kCanvasFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
/* Sources drawn by the engine (test pattern, colour) and the monitors the
 * interface shows: 8-bit sRGB. */
inline constexpr DXGI_FORMAT kSdrFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

/* Matches cbuffer Draw in compositor.hlsl. */
struct DrawConstants {
    float row0[4];
    float row1[4];
    float uvRect[4];
    float params[4]; /* opacity, time, mix, target aspect */
    float color[4];  /* encoder input: transfer (0 SDR, 1 PQ, 2 HLG), 10-bit, SDR white nits */
};
static_assert(sizeof(DrawConstants) == 80);

enum class Pipeline {
    LayerRgba,     /* straight alpha */
    LayerRgbaPremultiplied,
    LayerRgbx,     /* source alpha ignored */
    LayerNv12,
    LayerScRgb,    /* linear FP16, scaled */
    LayerLinear,   /* a filtered picture: canvas units, straight alpha */
    /* A source's picture into canvas units with its alpha (no blending),
     * the start of its filters. */
    DecodeRgba,
    DecodeRgbaPremultiplied,
    DecodeRgbx,
    DecodeNv12,
    DecodeScRgb,
    Unpremultiply, /* a premultiplied picture (a group of layers) to straight alpha */
    Filter,        /* one filter pass (compositor.hlsl ps_filter) */
    FsrEasu,       /* FSR 1 upscale: linear picture to perceptual, premultiplied */
    FsrRcas,       /* FSR 1 sharpen: back to a linear picture */
    TestPattern,
    ConvertUyvy,   /* a UYVY frame (packed pixel pairs) to 8-bit sRGB, 1:1 */
    Copy,
    Downscale,     /* an opaque canvas picture to a smaller size (area mean) */
    Crossfade,
    Monitor,       /* canvas to 8-bit sRGB for the interface */
    Luma,          /* encoder input, plane 0 of NV12 (R8) */
    Chroma,        /* encoder input, plane 1 of NV12 (R8G8) */
    Luma10,        /* plane 0 of P010 (R16) */
    Chroma10,      /* plane 1 of P010 (R16G16) */
    Count
};

class CompositorPipelines {
public:
    /* Layers, copies and transitions render to kCanvasFormat; the test
     * pattern and monitors to kSdrFormat; Luma and Chroma to the planes of
     * the encoder input. */
    explicit CompositorPipelines(ID3D12Device *device);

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
