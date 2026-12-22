#pragma once

/* A Direct3D 11 device on the engine's adapter, for APIs that only speak
 * D3D11 (Windows Graphics Capture). Textures cross to D3D12 through shared
 * NT handles, and the two devices synchronise with shared fences, all on the
 * GPU: no CPU copies and no CPU waits. */

#include "d3d12-context.h"

#include <d3d11_4.h>

#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace flux::broadcaster::engine {

class D3D11Bridge {
public:
    /* video: a device that also decodes (D3D11VA, for FFmpeg). */
    explicit D3D11Bridge(D3D12Context &context, bool video = false);
    D3D11Bridge(const D3D11Bridge &) = delete;
    D3D11Bridge &operator=(const D3D11Bridge &) = delete;

    ID3D11Device5 *device() const { return m_device.Get(); }
    /* Immediate context; multithread-protected, so capture callbacks on
     * any thread may use it. */
    ID3D11DeviceContext4 *context() const { return m_context.Get(); }
    const winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice &winrtDevice() const { return m_winrtDevice; }

    /* The engine's frame fence, opened on the D3D11 device: D3D11 work can
     * wait until the engine has finished reading a texture. */
    ID3D11Fence *engineFrameFence() const { return m_engineFence.Get(); }

    /* Before D3D11 writes a texture the engine may still read: until the
     * engine's frame fence reaches value. Waited for on the calling thread,
     * not queued on the GPU: a D3D11 queue held on a D3D12 fence that is
     * not yet signalled stalled a USB capture card's sound (a Cam Link 4K's,
     * 50 ms every 2 s) on NVIDIA. FLUX_BROADCASTER_GPU_WAIT=1 queues it on
     * the GPU as before, for comparing. */
    void waitForEngine(std::uint64_t value);

    /* A D3D12 fence shared with D3D11 (created by the caller's needs). */
    struct SharedFence {
        ComPtr<ID3D12Fence> d3d12;
        ComPtr<ID3D11Fence> d3d11;
    };
    SharedFence createSharedFence();

    /* A D3D12 texture also opened on the D3D11 device. */
    struct SharedTexture {
        ComPtr<ID3D12Resource> d3d12;
        ComPtr<ID3D11Texture2D> d3d11;
    };
    SharedTexture createSharedTexture(std::uint32_t width, std::uint32_t height, DXGI_FORMAT format,
                                      const wchar_t *name,
                                      UINT bindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);

private:
    D3D12Context &m_d3d12;
    ComPtr<ID3D11Device5> m_device;
    ComPtr<ID3D11DeviceContext4> m_context;
    ComPtr<ID3D11Fence> m_engineFence;
    bool m_gpuWait = false;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice m_winrtDevice{nullptr};
};

} // namespace flux::broadcaster::engine
