#include "gpu-status.h"

#include "engine/gpu-adapter-info.h"
#include "flux-render/renderer.h"

using namespace flux::broadcaster::engine;

bool GpuStatus::reconstructionInstalled() const { return flux::render::Renderer::reconstructionInstalled(); }

bool GpuStatus::dlssInstalled() const
{
    return flux::render::Renderer::upscalerInstalled(flux::render::Upscaler::Dlss);
}

bool GpuStatus::fsrInstalled() const
{
    return flux::render::Renderer::upscalerInstalled(flux::render::Upscaler::Fsr);
}

GpuStatus::GpuStatus(QObject *parent) : QObject(parent)
{
    const std::vector<GpuAdapterInfo> all = enumerate_gpu_adapters();
    for (const GpuAdapterInfo &info : all)
        m_adapters.append(QString::fromStdString(info.name));

    if (all.empty()) {
        m_adapterName = tr("No GPU found");
        return;
    }

    /* The first adapter is the one DXGI ranks highest for performance; the
     * engine and the preview use it. */
    const GpuAdapterInfo &gpu = all.front();
    m_adapterName = QString::fromStdString(gpu.name);
    m_vendor = QString::fromLatin1(gpu_vendor_name(gpu.vendor));
    m_videoMemory = QStringLiteral("%1 GB").arg(
        static_cast<double>(gpu.dedicated_video_memory) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1);
    m_featureLevel = QString::fromStdString(gpu.d3d12_feature_level);
    m_shaderModel = QString::fromStdString(gpu.shader_model);

    m_rtx = gpu.dlss_capable;
    if (gpu.d3d12)
        m_capabilities << QStringLiteral("DX12");
    if (gpu.raytracing_tier >= 10)
        m_capabilities << QStringLiteral("DXR %1.%2").arg(gpu.raytracing_tier / 10).arg(gpu.raytracing_tier % 10);
    if (gpu.mesh_shaders)
        m_capabilities << QStringLiteral("Mesh shaders");
    if (gpu.enhanced_barriers)
        m_capabilities << QStringLiteral("Enhanced barriers");
    if (gpu.dlss_capable)
        m_capabilities << QStringLiteral("DLSS");
    if (gpu.hardware_encode_likely) {
        switch (gpu.vendor) {
        case GpuVendor::Nvidia: m_capabilities << QStringLiteral("NVENC"); break;
        case GpuVendor::Amd: m_capabilities << QStringLiteral("AMF"); break;
        case GpuVendor::Intel: m_capabilities << QStringLiteral("Quick Sync"); break;
        default: break;
        }
    }
}
