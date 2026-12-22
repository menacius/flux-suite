#include "d3d11-bridge.h"

#include <windows.graphics.directx.direct3d11.interop.h>

#include <cstdlib>

namespace flux::broadcaster::engine {

namespace {

/* Closes an NT handle when it goes out of scope. */
struct HandleCloser {
    HANDLE handle = nullptr;
    ~HandleCloser()
    {
        if (handle)
            CloseHandle(handle);
    }
};

} // namespace

D3D11Bridge::D3D11Bridge(D3D12Context &context, bool video) : m_d3d12(context)
{
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> immediate;
    throw_if_failed(D3D11CreateDevice(context.adapter(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                      D3D11_CREATE_DEVICE_BGRA_SUPPORT | (video ? D3D11_CREATE_DEVICE_VIDEO_SUPPORT : 0u),
                                      levels, 2, D3D11_SDK_VERSION, &device,
                                      nullptr, &immediate),
                    "D3D11CreateDevice");
    throw_if_failed(device.As(&m_device), "ID3D11Device5");
    throw_if_failed(immediate.As(&m_context), "ID3D11DeviceContext4");

    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(m_context.As(&multithread)))
        multithread->SetMultithreadProtected(TRUE);

    HandleCloser fenceHandle;
    throw_if_failed(context.device()->CreateSharedHandle(context.frameFence(), nullptr, GENERIC_ALL, nullptr,
                                                         &fenceHandle.handle),
                    "CreateSharedHandle (frame fence)");
    throw_if_failed(m_device->OpenSharedFence(fenceHandle.handle, IID_PPV_ARGS(&m_engineFence)),
                    "OpenSharedFence (frame fence)");

    char *gpuWait = nullptr;
    std::size_t gpuWaitLength = 0;
    if (_dupenv_s(&gpuWait, &gpuWaitLength, "FLUX_BROADCASTER_GPU_WAIT") == 0 && gpuWait && *gpuWait && *gpuWait != '0')
        m_gpuWait = true;
    std::free(gpuWait);

    ComPtr<IDXGIDevice> dxgiDevice;
    throw_if_failed(m_device.As(&dxgiDevice), "IDXGIDevice");
    winrt::com_ptr<::IInspectable> inspectable;
    throw_if_failed(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectable.put()),
                    "CreateDirect3D11DeviceFromDXGIDevice");
    m_winrtDevice = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
}

D3D11Bridge::SharedFence D3D11Bridge::createSharedFence()
{
    SharedFence fence;
    throw_if_failed(m_d3d12.device()->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&fence.d3d12)),
                    "CreateFence (shared)");
    HandleCloser handle;
    throw_if_failed(m_d3d12.device()->CreateSharedHandle(fence.d3d12.Get(), nullptr, GENERIC_ALL, nullptr,
                                                         &handle.handle),
                    "CreateSharedHandle (fence)");
    throw_if_failed(m_device->OpenSharedFence(handle.handle, IID_PPV_ARGS(&fence.d3d11)), "OpenSharedFence");
    return fence;
}

D3D11Bridge::SharedTexture D3D11Bridge::createSharedTexture(std::uint32_t width, std::uint32_t height,
                                                            DXGI_FORMAT format, const wchar_t *name, UINT bindFlags)
{
    /* Created on the D3D11 side with an NT handle and opened in D3D12: D3D11
     * cannot open every D3D12 texture, the other direction always works. */
    SharedTexture texture;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = bindFlags;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    throw_if_failed(m_device->CreateTexture2D(&desc, nullptr, &texture.d3d11), "CreateTexture2D (shared)");

    ComPtr<IDXGIResource1> resource;
    throw_if_failed(texture.d3d11.As(&resource), "IDXGIResource1");
    HandleCloser handle;
    throw_if_failed(resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                 nullptr, &handle.handle),
                    "CreateSharedHandle (texture)");
    throw_if_failed(m_d3d12.device()->OpenSharedHandle(handle.handle, IID_PPV_ARGS(&texture.d3d12)),
                    "OpenSharedHandle (texture)");
    if (name)
        texture.d3d12->SetName(name);
    return texture;
}

void D3D11Bridge::waitForEngine(std::uint64_t value)
{
    if (!value || m_engineFence->GetCompletedValue() >= value)
        return;
    if (!m_gpuWait) {
        if (HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
            /* Bounded: an engine that stopped drawing must not hold the
             * caller; the GPU wait below then keeps the order. */
            const bool done = SUCCEEDED(m_engineFence->SetEventOnCompletion(value, event)) &&
                              WaitForSingleObject(event, 500) == WAIT_OBJECT_0;
            CloseHandle(event);
            if (done)
                return;
        }
    }
    m_context->Wait(m_engineFence.Get(), value);
}

} // namespace flux::broadcaster::engine
