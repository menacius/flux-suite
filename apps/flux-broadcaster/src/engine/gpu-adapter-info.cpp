#include "gpu-adapter-info.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#endif

namespace flux::broadcaster::engine {

namespace {

GpuVendor vendor_from_id(std::uint32_t id)
{
    switch (id) {
    case 0x10DE: return GpuVendor::Nvidia;
    case 0x1002: return GpuVendor::Amd;
    case 0x8086: return GpuVendor::Intel;
    case 0x1414: return GpuVendor::Microsoft;
    default: return GpuVendor::Unknown;
    }
}

#ifdef _WIN32
std::string narrow(const wchar_t *text)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string result(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    return result;
}

const char *feature_level_name(D3D_FEATURE_LEVEL level)
{
    switch (level) {
    case D3D_FEATURE_LEVEL_12_2: return "12_2";
    case D3D_FEATURE_LEVEL_12_1: return "12_1";
    case D3D_FEATURE_LEVEL_12_0: return "12_0";
    case D3D_FEATURE_LEVEL_11_1: return "11_1";
    default: return "11_0";
    }
}

void query_d3d12(IDXGIAdapter1 *adapter, GpuAdapterInfo &info)
{
    using Microsoft::WRL::ComPtr;

    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        return;
    info.d3d12 = true;

    const D3D_FEATURE_LEVEL requested[] = {
        D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
    };
    D3D12_FEATURE_DATA_FEATURE_LEVELS levels{};
    levels.NumFeatureLevels = static_cast<UINT>(std::size(requested));
    levels.pFeatureLevelsRequested = requested;
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels))))
        info.d3d12_feature_level = feature_level_name(levels.MaxSupportedFeatureLevel);

    /* Ask for the newest shader model the SDK knows; the runtime lowers it. */
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_HIGHEST_SHADER_MODEL};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model)))) {
        const int value = static_cast<int>(model.HighestShaderModel);
        info.shader_model = std::to_string(value >> 4) + "." + std::to_string(value & 0xF);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))))
        info.raytracing_tier = static_cast<int>(options5.RaytracingTier);

    D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))))
        info.mesh_shaders = options7.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED;

    D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))))
        info.enhanced_barriers = options12.EnhancedBarriersSupported != FALSE;
}
#endif

} // namespace

const char *gpu_vendor_name(GpuVendor vendor)
{
    switch (vendor) {
    case GpuVendor::Nvidia: return "NVIDIA";
    case GpuVendor::Amd: return "AMD";
    case GpuVendor::Intel: return "Intel";
    case GpuVendor::Microsoft: return "Microsoft";
    default: return "Unknown";
    }
}

std::vector<GpuAdapterInfo> enumerate_gpu_adapters()
{
    std::vector<GpuAdapterInfo> adapters;
#ifdef _WIN32
    using Microsoft::WRL::ComPtr;

    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
        return adapters;

    std::vector<GpuAdapterInfo> software;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT index = 0;
         factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                             IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++index) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;

        GpuAdapterInfo info;
        info.name = narrow(desc.Description);
        info.vendor_id = desc.VendorId;
        info.vendor = vendor_from_id(desc.VendorId);
        info.dedicated_video_memory = desc.DedicatedVideoMemory;
        info.adapter_luid = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(desc.AdapterLuid.HighPart)) << 32) |
                            desc.AdapterLuid.LowPart;
        info.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        query_d3d12(adapter.Get(), info);

        info.hardware_encode_likely =
            !info.software && (info.vendor == GpuVendor::Nvidia || info.vendor == GpuVendor::Amd ||
                               info.vendor == GpuVendor::Intel);
        info.dlss_capable = info.vendor == GpuVendor::Nvidia && info.raytracing_tier >= 10;

        (info.software ? software : adapters).push_back(std::move(info));
    }
    adapters.insert(adapters.end(), software.begin(), software.end());
#endif
    return adapters;
}

} // namespace flux::broadcaster::engine
