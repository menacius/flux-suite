#include "flux-bridge.h"

#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cstdio>
#include <mutex>
#include <stdexcept>

namespace fxm::raytrace {

using Microsoft::WRL::ComPtr;

namespace {

constexpr std::uint32_t kFrames = 3;
constexpr std::uint32_t kCards = 8;

void check(HRESULT result, const char *what)
{
    if (FAILED(result)) {
        char text[96];
        std::snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(result));
        throw std::runtime_error(text);
    }
}

void barrier(ID3D12GraphicsCommandList *list, ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
             D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = resource;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    list->ResourceBarrier(1, &b);
}

/* The process's D3D12 side, while any bridge or loaded set needs it. */
struct Device {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    LUID adapter{};

    static std::shared_ptr<Device> of(IDXGIAdapter *adapter)
    {
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        static std::weak_ptr<Device> shared;
        DXGI_ADAPTER_DESC desc{};
        check(adapter->GetDesc(&desc), "adapter description");
        std::shared_ptr<Device> found = shared.lock();
        if (found && found->adapter.LowPart == desc.AdapterLuid.LowPart &&
            found->adapter.HighPart == desc.AdapterLuid.HighPart &&
            SUCCEEDED(found->device->GetDeviceRemovedReason()))
            return found;
        found = std::make_shared<Device>();
        found->adapter = desc.AdapterLuid;
        check(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&found->device)),
              "D3D12CreateDevice");
        D3D12_COMMAND_QUEUE_DESC queue{};
        check(found->device->CreateCommandQueue(&queue, IID_PPV_ARGS(&found->queue)), "queue");
        shared = found;
        return found;
    }
};

/* One texture, open on both devices. */
struct Shared {
    ComPtr<ID3D12Resource> d3d12;
    ComPtr<ID3D11Texture2D> d3d11;
    std::uint32_t width = 0, height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

} // namespace

struct Bridge::Impl {
    ComPtr<ID3D11Device5> host;
    ComPtr<ID3D11DeviceContext4> context;
    std::shared_ptr<Device> shared;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    std::array<ComPtr<ID3D12CommandAllocator>, kFrames> allocators;
    std::array<std::uint64_t, kFrames> allocatorDone{};
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D11Fence> hostFence;
    std::uint64_t value = 0;
    std::uint32_t frame = 0;
    HANDLE event = nullptr;
    std::unique_ptr<flux::render::Renderer> renderer;
    Shared output;
    std::array<Shared, kCards> cards;
    std::uint32_t width = 0, height = 0;

    ~Impl()
    {
        if (queue && fence)
            idle();
        renderer.reset();
        if (event)
            CloseHandle(event);
    }

    void wait(std::uint64_t until)
    {
        if (fence->GetCompletedValue() >= until)
            return;
        check(fence->SetEventOnCompletion(until, event), "fence event");
        if (WaitForSingleObject(event, 5000) != WAIT_OBJECT_0)
            throw std::runtime_error("the ray tracing GPU work timed out");
    }

    void idle()
    {
        try {
            check(queue->Signal(fence.Get(), ++value), "fence signal");
            wait(value);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "Flux ray tracing: %s\n", e.what());
        }
    }

    void share(Shared &shared, std::uint32_t w, std::uint32_t h, DXGI_FORMAT format)
    {
        if (shared.d3d12 && shared.width == w && shared.height == h && shared.format == format)
            return;
        idle();
        shared = {};
        D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = w;
        desc.Height = h;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        /* Direct3D 11 opens only textures it could have made itself. */
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON,
                                              nullptr, IID_PPV_ARGS(&shared.d3d12)),
              "shared texture");
        HANDLE handle = nullptr;
        check(device->CreateSharedHandle(shared.d3d12.Get(), nullptr, GENERIC_ALL, nullptr, &handle),
              "shared handle");
        const HRESULT opened = host->OpenSharedResource1(handle, IID_PPV_ARGS(&shared.d3d11));
        CloseHandle(handle);
        check(opened, "OpenSharedResource1");
        shared.width = w;
        shared.height = h;
        shared.format = format;
    }

    ID3D12GraphicsCommandList *begin()
    {
        frame = (frame + 1) % kFrames;
        wait(allocatorDone[frame]);
        check(allocators[frame]->Reset(), "allocator reset");
        check(list->Reset(allocators[frame].Get(), nullptr), "list reset");
        return list.Get();
    }

    void submit()
    {
        check(list->Close(), "list close");
        ID3D12CommandList *lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
    }
};

std::unique_ptr<Bridge> Bridge::create(ID3D11Device *host, std::uint32_t width, std::uint32_t height)
{
    try {
        auto impl = std::make_unique<Impl>();
        check(host->QueryInterface(IID_PPV_ARGS(&impl->host)), "ID3D11Device5");
        ComPtr<ID3D11DeviceContext> context;
        host->GetImmediateContext(&context);
        check(context.As(&impl->context), "ID3D11DeviceContext4");

        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        check(host->QueryInterface(IID_PPV_ARGS(&dxgi)), "IDXGIDevice");
        check(dxgi->GetAdapter(&adapter), "adapter");
        impl->shared = Device::of(adapter.Get());
        impl->device = impl->shared->device;
        impl->queue = impl->shared->queue;
        if (!flux::render::Renderer::supported(impl->device.Get()))
            return nullptr;

        for (auto &allocator : impl->allocators)
            check(impl->device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
                  "allocator");
        check(impl->device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, impl->allocators[0].Get(), nullptr,
                                              IID_PPV_ARGS(&impl->list)),
              "command list");
        check(impl->list->Close(), "list close");
        impl->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        check(impl->device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&impl->fence)), "fence");
        HANDLE handle = nullptr;
        check(impl->device->CreateSharedHandle(impl->fence.Get(), nullptr, GENERIC_ALL, nullptr, &handle),
              "fence handle");
        const HRESULT opened = impl->host->OpenSharedFence(handle, IID_PPV_ARGS(&impl->hostFence));
        CloseHandle(handle);
        check(opened, "OpenSharedFence");

        impl->renderer = std::make_unique<flux::render::Renderer>(impl->device.Get());
        impl->renderer->resize(width, height);
        impl->width = width;
        impl->height = height;
        impl->share(impl->output, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);

        std::unique_ptr<Bridge> bridge(new Bridge());
        bridge->m = std::move(impl);
        return bridge;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Flux ray tracing is not available: %s\n", e.what());
        return nullptr;
    }
}

Bridge::~Bridge() = default;

bool Bridge::reconstructing() const { return m->renderer->reconstructing(); }
bool Bridge::converged(const flux::render::Settings &settings) const { return m->renderer->converged(settings); }
bool Bridge::ready(const flux::render::Settings &settings) const { return m->renderer->ready(settings); }
bool Bridge::upscaling() const { return m->renderer->upscaling() != flux::render::Upscaler::None; }

std::shared_ptr<flux::render::GpuScene> Bridge::load(const flux::render::Scene &scene,
                                                     const flux::render::GpuScene *from)
{
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    const D3D12_COMMAND_QUEUE_DESC desc{};
    check(m->device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "loading queue");
    check(m->device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "allocator");
    check(m->device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                       IID_PPV_ARGS(&list)),
          "command list");
    check(m->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");
    std::shared_ptr<flux::render::GpuScene> loaded =
        from ? flux::render::GpuScene::restyle(m->device.Get(), list.Get(), *from, scene)
             : flux::render::GpuScene::build(m->device.Get(), list.Get(), scene);
    check(list->Close(), "list close");
    ID3D12CommandList *lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    check(queue->Signal(fence.Get(), 1), "fence signal");
    check(fence->SetEventOnCompletion(1, nullptr), "fence wait"); /* returns when it is done */
    check(m->device->GetDeviceRemovedReason(), "the graphics device");
    loaded->releaseUploads();
    return loaded;
}

void Bridge::setScene(std::shared_ptr<flux::render::GpuScene> scene)
{
    m->idle(); /* the one before it may go with this */
    m->renderer->setScene(std::move(scene));
}

void Bridge::setPoses(const std::vector<flux::render::Pose> &poses) { m->renderer->setPoses(poses); }
void Bridge::setLights(const std::vector<flux::render::Light> &lights, flux::render::Float3 environment)
{
    m->renderer->setLights(lights, environment);
}
bool Bridge::setMaterials(const flux::render::Scene &scene) { return m->renderer->setMaterials(scene); }
bool Bridge::changing() const { return m->renderer->changing(); }

bool Bridge::render(const flux::render::Camera &camera, const flux::render::Settings &settings,
                    const std::vector<BridgeCard> &cards, ID3D11Texture2D *destination)
{
    try {
        std::vector<flux::render::Card> placed;
        std::vector<Shared *> used; /* the picture of each placed card, or null */
        for (const BridgeCard &card : cards) {
            if ((!card.picture && card.card.surface.empty()) || placed.size() >= kCards)
                continue;
            if (!card.picture) {
                placed.push_back(card.card);
                used.push_back(nullptr);
                continue;
            }
            D3D11_TEXTURE2D_DESC desc{};
            card.picture->GetDesc(&desc);
            const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                              desc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                              desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            const bool rgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                              desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ||
                              desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            if (!bgra && !rgba)
                return false;
            const std::uint32_t slot = static_cast<std::uint32_t>(placed.size());
            m->share(m->cards[slot], desc.Width, desc.Height,
                     bgra ? DXGI_FORMAT_B8G8R8A8_TYPELESS : DXGI_FORMAT_R8G8B8A8_TYPELESS);
            m->context->CopySubresourceRegion(m->cards[slot].d3d11.Get(), 0, 0, 0, 0, card.picture, 0, nullptr);
            placed.push_back(card.card);
            used.push_back(&m->cards[slot]);
        }
        /* The pictures are copied before Direct3D 12 reads them. */
        check(m->context->Signal(m->hostFence.Get(), ++m->value), "host signal");
        m->context->Flush();
        check(m->queue->Wait(m->fence.Get(), m->value), "queue wait");

        ID3D12GraphicsCommandList *list = m->begin();
        for (std::uint32_t i = 0; i < kCards; ++i) {
            Shared *shared = i < used.size() ? used[i] : nullptr;
            if (shared)
                barrier(list, shared->d3d12.Get(), D3D12_RESOURCE_STATE_COMMON,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            /* The host's pictures are sRGB-encoded: sampled as linear light. */
            m->renderer->setCardTexture(i, shared ? shared->d3d12.Get() : nullptr,
                                        shared && shared->format == DXGI_FORMAT_B8G8R8A8_TYPELESS
                                            ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB
                                            : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        }
        m->renderer->setCards(placed);
        m->renderer->render(list, camera, settings);
        for (const Shared *shared : used)
            if (shared)
                barrier(list, shared->d3d12.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COMMON);
        ID3D12Resource *result = m->renderer->output();
        barrier(list, result, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        barrier(list, m->output.d3d12.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(m->output.d3d12.Get(), result);
        barrier(list, m->output.d3d12.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
        barrier(list, result, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        m->submit();
        check(m->queue->Signal(m->fence.Get(), ++m->value), "queue signal");
        m->allocatorDone[m->frame] = m->value;

        check(m->context->Wait(m->hostFence.Get(), m->value), "host wait");
        m->context->CopyResource(destination, m->output.d3d11.Get());
        return true;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Flux ray tracing: %s\n", e.what());
        return false;
    }
}

} // namespace fxm::raytrace
