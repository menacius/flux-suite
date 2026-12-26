#pragma once

/* What Flux Render and an external denoiser or upscaler agree on: plain C, so
 * that the NVIDIA module (flux-ray-reconstruction.dll) shares no code with the
 * application. It is optional: without it, or where it cannot run, Flux Render
 * uses its own means. AMD FSR (src/fsr.cpp) is behind the same functions.
 *
 * All functions may be called from any thread; the module orders them. */

#include <d3d12.h>

#define FLUX_RECONSTRUCTION_ABI 2
#define FLUX_RECONSTRUCTION_MODULE L"flux-ray-reconstruction.dll"
#define FLUX_RECONSTRUCTION_ENTRY "flux_reconstruction_api"

/* What one of them does. */
#define FLUX_RECONSTRUCTION_RAYS 0  /* denoises the samples, and upscales */
#define FLUX_RECONSTRUCTION_SCALE 1 /* takes a denoised picture, and upscales */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FluxReconstructionDesc {
    ID3D12Device *device;
    int kind;
    unsigned width, height; /* of the samples: the upper left part of the textures */
    unsigned outputWidth, outputHeight;
} FluxReconstructionDesc;

typedef struct FluxReconstructionFrame {
    /* Read, in NON_PIXEL_SHADER_RESOURCE state. */
    ID3D12Resource *color;           /* linear light, of this frame's places in the pixels */
    ID3D12Resource *motion;          /* pixels, to the previous frame */
    ID3D12Resource *depth;           /* RAYS: along the view axis; SCALE: nearPlane / that */
    /* RAYS only. */
    ID3D12Resource *diffuseAlbedo;
    ID3D12Resource *specularAlbedo;
    ID3D12Resource *normalRoughness; /* world space; w: roughness */
    ID3D12Resource *hitDistance;     /* of the reflected ray */
    /* Written, in UNORDERED_ACCESS state. */
    ID3D12Resource *output;
    float jitterX, jitterY;          /* of the samples, in pixels from the centre */
    float worldToView[16];           /* row vectors */
    float viewToClip[16];
    float verticalFov;               /* radians */
    float nearPlane;
    int reset;                       /* nothing of the frames before holds */
} FluxReconstructionFrame;

typedef struct FluxReconstructionApi {
    /* Are the files for this kind there? */
    int (*installed)(int kind);
    /* Makes one: takes a while and waits for the GPU, on a queue of its own.
     * Null on failure, with the reason in `error`. */
    void *(*create)(const FluxReconstructionDesc *desc, char *error, unsigned errorSize);
    /* Once the GPU is done with it. */
    void (*destroy)(void *instance);
    /* Records one frame. The list's descriptor heaps, root signature and
     * pipeline are lost. 0: not this time (another is being made, or failure). */
    int (*evaluate)(void *instance, ID3D12GraphicsCommandList *list, const FluxReconstructionFrame *frame);
} FluxReconstructionApi;

/* Null for a version the module does not speak. */
typedef const FluxReconstructionApi *(*FluxReconstructionEntry)(unsigned abi);

#ifdef __cplusplus
}
#endif
