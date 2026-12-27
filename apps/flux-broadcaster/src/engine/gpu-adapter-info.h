#pragma once

/* What the GPUs in this machine can do for the broadcaster engine.
 *
 * Plain C++ with no Qt, so the engine can use it before any window exists:
 * it picks the adapter the engine and the Qt Quick preview will share. */

#include <cstdint>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

enum class GpuVendor { Unknown, Nvidia, Amd, Intel, Microsoft };

struct GpuAdapterInfo {
    std::string name;
    GpuVendor vendor = GpuVendor::Unknown;
    std::uint32_t vendor_id = 0;
    std::uint64_t dedicated_video_memory = 0;
    std::uint64_t adapter_luid = 0;
    bool software = false;

    /* D3D12 support; all false when no D3D12 device could be created. */
    bool d3d12 = false;
    std::string d3d12_feature_level;   /* "12_2", "12_1", ... */
    std::string shader_model;          /* "6.8", ... */
    int raytracing_tier = 0;           /* 0 none, 10 = 1.0, 11 = 1.1 */
    bool mesh_shaders = false;
    bool enhanced_barriers = false;

    /* Features that depend on the vendor; the SDKs that use them check again
     * at runtime, this only decides what the interface offers. */
    bool hardware_encode_likely = false; /* NVENC / AMF / Quick Sync */
    bool dlss_capable = false;           /* NVIDIA RTX (needs ray tracing tier) */
};

/* All hardware adapters, highest performance first (DXGI's order for
 * DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE). Software adapters come last. */
std::vector<GpuAdapterInfo> enumerate_gpu_adapters();

const char *gpu_vendor_name(GpuVendor vendor);

} // namespace flux::broadcaster::engine
