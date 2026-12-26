/* AMD FSR 3.1 (FidelityFX SDK, MIT licence) behind the functions of
 * reconstruction-abi.h. Its DLL is loaded when an upscaler is wanted: the
 * program starts and draws without it. */

#include "reconstruction.h"

#include <windows.h>
#include <wrl/client.h>

#if FLUX_RENDER_FSR
#include <ffx_api/dx12/ffx_api_dx12.h>
#include <ffx_api/ffx_api_loader.h>
#include <ffx_api/ffx_upscale.h>

#include <cfloat>
#include <cstdio>
#include <mutex>

namespace flux::render {

namespace {

std::mutex g_mutex; /* one thing at a time; drawing never waits for it */

const ffxFunctions *functions()
{
    static const ffxFunctions *const found = []() -> const ffxFunctions * {
        const HMODULE module = load_beside(L"amd_fidelityfx_dx12.dll");
        if (!module)
            return nullptr;
        static ffxFunctions f{};
        ffxLoadFunctions(&f, module);
        return f.CreateContext && f.DestroyContext && f.Dispatch ? &f : nullptr;
    }();
    return found;
}

struct Instance {
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    ffxContext context = nullptr;
    FluxReconstructionDesc desc{};
};

int installed(int kind) { return kind == FLUX_RECONSTRUCTION_SCALE && functions(); }

void *create(const FluxReconstructionDesc *desc, char *error, unsigned errorSize)
{
    const ffxFunctions *ffx = functions();
    if (!installed(desc->kind)) {
        std::snprintf(error, errorSize, "amd_fidelityfx_dx12.dll is missing");
        return nullptr;
    }
    auto *instance = new Instance;
    instance->device = desc->device;
    instance->desc = *desc;
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = desc->device;
    ffxCreateContextDescUpscale upscale{};
    upscale.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    upscale.header.pNext = &backend.header;
    upscale.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE |
                    FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE;
    upscale.maxRenderSize = {desc->width, desc->height};
    upscale.maxUpscaleSize = {desc->outputWidth, desc->outputHeight};
    std::lock_guard lock(g_mutex);
    const ffxReturnCode_t made = ffx->CreateContext(&instance->context, &upscale.header, nullptr);
    if (made == FFX_API_RETURN_OK)
        return instance;
    std::snprintf(error, errorSize, "FSR cannot be made (%u)", unsigned(made));
    delete instance;
    return nullptr;
}

void destroy(void *opaque)
{
    auto *instance = static_cast<Instance *>(opaque);
    std::lock_guard lock(g_mutex);
    functions()->DestroyContext(&instance->context, nullptr);
    delete instance;
}

int evaluate(void *opaque, ID3D12GraphicsCommandList *list, const FluxReconstructionFrame *frame)
{
    std::unique_lock lock(g_mutex, std::try_to_lock);
    if (!lock)
        return 0;
    auto *instance = static_cast<Instance *>(opaque);
    const FluxReconstructionDesc &desc = instance->desc;
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = list;
    d.color = ffxApiGetResourceDX12(frame->color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = ffxApiGetResourceDX12(frame->depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = ffxApiGetResourceDX12(frame->motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = ffxApiGetResourceDX12(frame->output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset = {-frame->jitterX, -frame->jitterY};
    d.motionVectorScale = {1, 1};
    d.renderSize = {desc.width, desc.height};
    d.upscaleSize = {desc.outputWidth, desc.outputHeight};
    d.frameTimeDelta = 1000.0f / 60;
    d.preExposure = 1;
    d.reset = frame->reset != 0;
    d.cameraNear = FLT_MAX; /* inverted: the planes change places */
    d.cameraFar = frame->nearPlane;
    d.cameraFovAngleVertical = frame->verticalFov;
    d.viewSpaceToMetersFactor = 1;
    return functions()->Dispatch(&instance->context, &d.header) == FFX_API_RETURN_OK;
}

} // namespace

const FluxReconstructionApi *fsr_api()
{
    static const FluxReconstructionApi api = {installed, create, destroy, evaluate};
    return &api;
}

} // namespace flux::render

#else

namespace flux::render {
const FluxReconstructionApi *fsr_api() { return nullptr; }
} // namespace flux::render

#endif
