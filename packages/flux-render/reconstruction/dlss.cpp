/* flux-ray-reconstruction.dll: NVIDIA DLSS Ray Reconstruction and DLSS Super
 * Resolution behind the plain C interface of reconstruction-abi.h.
 *
 * This file stands alone on purpose: it uses the NVIDIA DLSS SDK, whose licence
 * does not go together with the GPL of the rest of Flux Suite. Nothing else of
 * Flux Suite is compiled into the module, and it is not part of its packages.
 *
 * NGX is not safe for use from several threads, so one lock orders all calls;
 * drawing never waits for it. */

#include "flux-render/reconstruction-abi.h"

#include <windows.h>
#include <wrl/client.h>

#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_d3d.h>
#include <nvsdk_ngx_helpers_dlssd_d3d.h>

#include <cstdio>
#include <map>
#include <mutex>
#include <string>

using Microsoft::WRL::ComPtr;

namespace {

/* Identifies Flux Suite to the driver; any fixed GUID. */
constexpr char kProject[] = "5d0f3e0a-8a54-4c0e-9f0b-6c1b7f1d2a43";

std::mutex g_mutex;
std::map<ID3D12Device *, int> g_devices; /* denoisers on each */

std::wstring own_folder()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&own_folder), &self);
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size())));
    return path.substr(0, path.find_last_of(L"\\/"));
}

std::wstring temp_folder()
{
    wchar_t path[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH + 1, path);
    return path;
}

void NVSDK_CONV ignore(const char *, NVSDK_NGX_Logging_Level, NVSDK_NGX_Feature) {}

struct Failure {
    const char *what;
    unsigned code;
};

void check(NVSDK_NGX_Result result, const char *what)
{
    if (NVSDK_NGX_FAILED(result))
        throw Failure{what, static_cast<unsigned>(result)};
}
void check_hr(HRESULT result, const char *what)
{
    if (FAILED(result))
        throw Failure{what, static_cast<unsigned>(result)};
}

/* With g_mutex. */
void enter(ID3D12Device *device)
{
    if (int &count = g_devices[device]; count > 0) {
        ++count;
        return;
    }
    const std::wstring folder = own_folder(), temp = temp_folder();
    const wchar_t *paths[] = {folder.c_str()};
    NVSDK_NGX_FeatureCommonInfo info{};
    info.PathListInfo.Path = paths;
    info.PathListInfo.Length = 1;
    info.LoggingInfo.LoggingCallback = ignore;
    info.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_OFF;
    info.LoggingInfo.DisableOtherLoggingSinks = true;
    const NVSDK_NGX_Result result = NVSDK_NGX_D3D12_Init_with_ProjectID(
        kProject, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", temp.c_str(), device, &info);
    if (NVSDK_NGX_FAILED(result)) {
        g_devices.erase(device);
        check(result, "NGX does not start (it needs an NVIDIA RTX card and a current driver)");
    }
    g_devices[device] = 1;
}

void leave(ID3D12Device *device)
{
    const auto found = g_devices.find(device);
    if (found == g_devices.end() || --found->second > 0)
        return;
    g_devices.erase(found);
    NVSDK_NGX_D3D12_Shutdown1(device);
}

struct Instance {
    ComPtr<ID3D12Device> device;
    NVSDK_NGX_Parameter *parameters = nullptr;
    NVSDK_NGX_Handle *feature = nullptr;
    FluxReconstructionDesc desc{};
    bool entered = false;

    ~Instance() /* with g_mutex */
    {
        if (feature)
            NVSDK_NGX_D3D12_ReleaseFeature(feature);
        if (parameters)
            NVSDK_NGX_D3D12_DestroyParameters(parameters);
        if (entered)
            leave(device.Get());
    }

    void make()
    {
        enter(device.Get());
        entered = true;
        check(NVSDK_NGX_D3D12_GetCapabilityParameters(&parameters), "NGX parameters");
        const bool rays = desc.kind == FLUX_RECONSTRUCTION_RAYS;
        int available = 0;
        NVSDK_NGX_Parameter_GetI(parameters,
                                 rays ? NVSDK_NGX_Parameter_SuperSamplingDenoising_Available
                                      : NVSDK_NGX_Parameter_SuperSampling_Available,
                                 &available);
        if (!available) {
            int old = 0, reason = 0;
            NVSDK_NGX_Parameter_GetI(parameters,
                                     rays ? NVSDK_NGX_Parameter_SuperSamplingDenoising_NeedsUpdatedDriver
                                          : NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver,
                                     &old);
            NVSDK_NGX_Parameter_GetI(parameters,
                                     rays ? NVSDK_NGX_Parameter_SuperSamplingDenoising_FeatureInitResult
                                          : NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult,
                                     &reason);
            throw Failure{old ? "the NVIDIA driver is too old for it" : "it does not run on this card",
                          static_cast<unsigned>(reason)};
        }

        /* Its weights are uploaded on a queue of its own. */
        ComPtr<ID3D12CommandQueue> queue;
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> list;
        ComPtr<ID3D12Fence> fence;
        const D3D12_COMMAND_QUEUE_DESC direct{};
        check_hr(device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue)), "queue");
        check_hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
                 "allocator");
        check_hr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                           IID_PPV_ARGS(&list)),
                 "command list");
        check_hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");

        /* The guide's steps: 1, 1.5, 1.7, 2 and 3 times the size. */
        const float scale = float(desc.outputHeight) / float(desc.height);
        const NVSDK_NGX_PerfQuality_Value quality = scale < 1.01f  ? NVSDK_NGX_PerfQuality_Value_DLAA
                                                    : scale < 1.6f ? NVSDK_NGX_PerfQuality_Value_MaxQuality
                                                    : scale < 1.9f ? NVSDK_NGX_PerfQuality_Value_Balanced
                                                    : scale < 2.5f ? NVSDK_NGX_PerfQuality_Value_MaxPerf
                                                                   : NVSDK_NGX_PerfQuality_Value_UltraPerformance;
        const int flags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
        NVSDK_NGX_Result made;
        if (rays) {
            NVSDK_NGX_DLSSD_Create_Params create{};
            create.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified;
            create.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed;
            create.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_Linear;
            create.InWidth = desc.width;
            create.InHeight = desc.height;
            create.InTargetWidth = desc.outputWidth;
            create.InTargetHeight = desc.outputHeight;
            create.InPerfQualityValue = quality;
            create.InFeatureCreateFlags = flags;
            made = NGX_D3D12_CREATE_DLSSD_EXT(list.Get(), 1, 1, &feature, parameters, &create);
        } else {
            NVSDK_NGX_DLSS_Create_Params create{};
            create.Feature.InWidth = desc.width;
            create.Feature.InHeight = desc.height;
            create.Feature.InTargetWidth = desc.outputWidth;
            create.Feature.InTargetHeight = desc.outputHeight;
            create.Feature.InPerfQualityValue = quality;
            create.InFeatureCreateFlags =
                flags | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
            made = NGX_D3D12_CREATE_DLSS_EXT(list.Get(), 1, 1, &feature, parameters, &create);
        }
        check_hr(list->Close(), "command list");
        ID3D12CommandList *lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        check_hr(queue->Signal(fence.Get(), 1), "signal");
        check_hr(fence->SetEventOnCompletion(1, nullptr), "wait");
        check(made, "it cannot be made");
    }
};

int installed(int kind)
{
    const std::wstring file = own_folder() + (kind == FLUX_RECONSTRUCTION_RAYS ? L"\\nvngx_dlssd.dll" : L"\\nvngx_dlss.dll");
    return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void *create(const FluxReconstructionDesc *desc, char *error, unsigned errorSize)
{
    std::lock_guard lock(g_mutex);
    auto *instance = new Instance;
    instance->device = desc->device;
    instance->desc = *desc;
    try {
        instance->make();
        return instance;
    } catch (const Failure &failure) {
        std::snprintf(error, errorSize, "%s (0x%08X)", failure.what, failure.code);
    }
    delete instance;
    return nullptr;
}

void destroy(void *instance)
{
    std::lock_guard lock(g_mutex);
    delete static_cast<Instance *>(instance);
}

int evaluate(void *opaque, ID3D12GraphicsCommandList *list, const FluxReconstructionFrame *frame)
{
    std::unique_lock lock(g_mutex, std::try_to_lock);
    if (!lock)
        return 0;
    auto *instance = static_cast<Instance *>(opaque);
    FluxReconstructionFrame f = *frame; /* the matrices are taken as not const */
    if (instance->desc.kind == FLUX_RECONSTRUCTION_SCALE) {
        NVSDK_NGX_D3D12_DLSS_Eval_Params eval{};
        eval.Feature.pInColor = f.color;
        eval.Feature.pInOutput = f.output;
        eval.pInDepth = f.depth;
        eval.pInMotionVectors = f.motion;
        eval.InJitterOffsetX = -f.jitterX;
        eval.InJitterOffsetY = -f.jitterY;
        eval.InRenderSubrectDimensions = {instance->desc.width, instance->desc.height};
        eval.InReset = f.reset;
        eval.InMVScaleX = eval.InMVScaleY = 1;
        eval.InPreExposure = eval.InExposureScale = 1;
        return NVSDK_NGX_SUCCEED(NGX_D3D12_EVALUATE_DLSS_EXT(list, instance->feature, instance->parameters, &eval));
    }
    NVSDK_NGX_D3D12_DLSSD_Eval_Params eval{};
    eval.pInColor = f.color;
    eval.pInDiffuseAlbedo = f.diffuseAlbedo;
    eval.pInSpecularAlbedo = f.specularAlbedo;
    eval.pInNormals = f.normalRoughness;
    eval.pInRoughness = f.normalRoughness;
    eval.pInDepth = f.depth;
    eval.pInMotionVectors = f.motion;
    eval.pInSpecularHitDistance = f.hitDistance;
    eval.pInOutput = f.output;
    eval.InJitterOffsetX = -f.jitterX;
    eval.InJitterOffsetY = -f.jitterY;
    eval.InRenderSubrectDimensions = {instance->desc.width, instance->desc.height};
    eval.InReset = f.reset;
    eval.InMVScaleX = eval.InMVScaleY = 1;
    eval.pInWorldToViewMatrix = f.worldToView;
    eval.pInViewToClipMatrix = f.viewToClip;
    eval.InPreExposure = eval.InExposureScale = 1;
    return NVSDK_NGX_SUCCEED(NGX_D3D12_EVALUATE_DLSSD_EXT(list, instance->feature, instance->parameters, &eval));
}

} // namespace

extern "C" __declspec(dllexport) const FluxReconstructionApi *flux_reconstruction_api(unsigned abi)
{
    static const FluxReconstructionApi api = {installed, create, destroy, evaluate};
    return abi == FLUX_RECONSTRUCTION_ABI ? &api : nullptr;
}
