/* flux-render-preview <virtual-sets folder> <out folder> [adapter index] [set]
 *
 * Renders every camera of a built-in set headless, writes PNG files and prints
 * what each kind of frame costs on the GPU. */

#include "flux-render/camera-motion.h"
#include "flux-render/loaders.h"
#include "flux-render/renderer.h"
#include "flux-render/sets.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace flux::render;

namespace {

constexpr std::uint32_t kWidth = 1920, kHeight = 1080;

void check(HRESULT hr, const char *what)
{
    if (FAILED(hr))
        throw std::runtime_error(what);
}

struct Gpu {
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12QueryHeap> queries;
    ComPtr<ID3D12Resource> timing;
    UINT64 value = 0, frequency = 1;
    unsigned debugMessages = 0;

    explicit Gpu(unsigned index)
    {
        ComPtr<IDXGIFactory6> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "factory");
        check(factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                  IID_PPV_ARGS(&adapter)),
              "adapter");
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        std::printf("Adapter: %ls\n", desc.Description);
        if (std::getenv("FLUX_RENDER_DEBUG")) {
            ComPtr<ID3D12Debug> debug;
            if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
                debug->EnableDebugLayer();
        }
        check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)), "device");
        D3D12_COMMAND_QUEUE_DESC q{};
        check(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "queue");
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
              "allocator");
        check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                        IID_PPV_ARGS(&list)),
              "list");
        check(list->Close(), "close");
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");
        D3D12_QUERY_HEAP_DESC qh{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
        check(device->CreateQueryHeap(&qh, IID_PPV_ARGS(&queries)), "queries");
        timing = readback(16);
        queue->GetTimestampFrequency(&frequency);
    }

    ComPtr<ID3D12Resource> readback(UINT64 size)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = size;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> buffer;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr, IID_PPV_ARGS(&buffer)),
              "readback");
        return buffer;
    }

    /* Records, submits, waits; returns the GPU milliseconds of the work. */
    double run(const std::function<void(ID3D12GraphicsCommandList *)> &record)
    {
        check(allocator->Reset(), "reset");
        check(list->Reset(allocator.Get(), nullptr), "reset list");
        list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        record(list.Get());
        list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        list->ResolveQueryData(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, timing.Get(), 0);
        check(list->Close(), "close");
        ID3D12CommandList *lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        check(queue->Signal(fence.Get(), ++value), "signal");
        check(fence->SetEventOnCompletion(value, nullptr), "wait");
        check(device->GetDeviceRemovedReason(), "device removed");
        /* FLUX_RENDER_DEBUG: what the debug layer said about this work. */
        ComPtr<ID3D12InfoQueue> info;
        if (SUCCEEDED(device.As(&info))) {
            for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i) {
                SIZE_T size = 0;
                info->GetMessage(i, nullptr, &size);
                std::vector<char> bytes(size);
                auto *message = reinterpret_cast<D3D12_MESSAGE *>(bytes.data());
                if (SUCCEEDED(info->GetMessage(i, message, &size)) &&
                    message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING) {
                    ++debugMessages;
                    if (debugMessages <= 10)
                        std::printf("D3D12: %s\n", message->pDescription);
                }
            }
            info->ClearStoredMessages();
        }
        UINT64 *stamps = nullptr;
        check(timing->Map(0, nullptr, reinterpret_cast<void **>(&stamps)), "map timing");
        const double ms = double(stamps[1] - stamps[0]) * 1000.0 / double(frequency);
        timing->Unmap(0, nullptr);
        return ms;
    }
};

float half_to_float(std::uint16_t h)
{
    const int exponent = (h >> 10) & 31;
    const int mantissa = h & 1023;
    const float v = exponent == 0 ? std::ldexp(float(mantissa), -24)
                                  : std::ldexp(float(mantissa + 1024), exponent - 25);
    return (h & 0x8000) ? -v : v;
}

/* A picture's colours, linear light, three numbers a pixel. */
std::vector<float> read(Gpu &gpu, ID3D12Resource *texture)
{
    const D3D12_RESOURCE_DESC desc = texture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 total = 0;
    gpu.device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &total);
    ComPtr<ID3D12Resource> buffer = gpu.readback(total);
    gpu.run([&](ID3D12GraphicsCommandList *list) {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition.pResource = texture;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = buffer.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = layout;
        from.pResource = texture;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
    });
    std::uint8_t *mapped = nullptr;
    check(buffer->Map(0, nullptr, reinterpret_cast<void **>(&mapped)), "map picture");
    std::vector<float> rgb(std::size_t(desc.Width) * desc.Height * 3);
    for (UINT y = 0; y < desc.Height; ++y) {
        const auto *row = reinterpret_cast<const std::uint16_t *>(mapped + std::size_t(y) * layout.Footprint.RowPitch);
        for (UINT x = 0; x < desc.Width; ++x)
            for (int c = 0; c < 3; ++c)
                rgb[(std::size_t(y) * desc.Width + x) * 3 + c] = half_to_float(row[x * 4 + c]);
    }
    buffer->Unmap(0, nullptr);
    return rgb;
}

void write(const std::vector<float> &rgb, const std::filesystem::path &file)
{
    std::vector<std::uint8_t> rgba(std::size_t(kWidth) * kHeight * 4, 255);
    for (std::size_t i = 0; i < std::size_t(kWidth) * kHeight; ++i) {
        for (int c = 0; c < 3; ++c) {
            const float v = std::clamp(rgb[i * 3 + c], 0.0f, 1.0f);
            const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
            rgba[i * 4 + c] = std::uint8_t(s * 255 + 0.5f);
        }
    }
    if (!save_png(file, kWidth, kHeight, rgba.data()))
        throw std::runtime_error("cannot write " + file.string());
}

void save(Gpu &gpu, ID3D12Resource *texture, const std::filesystem::path &file) { write(read(gpu, texture), file); }

/* A set with a picture in each of its places. */
Scene dressed_set(const SetInfo &set, const std::filesystem::path &assets)
{
    Scene scene = load_set(set.id, assets);
    for (const PictureSlot &slot : set.places) {
        if (!slot.surface.empty() && !std::getenv("FLUX_RENDER_LIVE"))
            continue;
        Card card;
        card.height = slot.height;
        card.width = slot.presenter ? slot.height * 512 / 576 : slot.height * 16 / 9;
        card.center = {slot.bottomCenter.x, slot.bottomCenter.y + slot.height / 2, slot.bottomCenter.z};
        card.yawDegrees = slot.yawDegrees;
        card.castsShadow = slot.presenter;
        if (!slot.surface.empty())
            lay_on(card, slot, 16.0f / 9, 1, 0, 0);
        if (slot.presenter) {
            card.lightWrap = 0.5f;
            card.contactShadow = 0.8f;
        }
        scene.cards.push_back(card);
    }
    return scene;
}

/* Stand-ins for live pictures: a gradient screen and a presenter's outline. */
Image test_picture(bool presenter)
{
    Image image;
    image.width = 512;
    image.height = 576;
    image.srgb = true;
    image.rgba.resize(std::size_t(image.width) * image.height * 4);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        for (std::uint32_t x = 0; x < image.width; ++x) {
            const float u = float(x) / image.width, v = float(y) / image.height;
            std::uint8_t *p = &image.rgba[(std::size_t(y) * image.width + x) * 4];
            if (presenter) {
                const float head = std::hypot((u - 0.5f) / 0.17f, (v - 0.23f) / 0.19f);
                const float body = std::hypot((u - 0.5f) / 0.42f, (v - 0.95f) / 0.55f);
                const bool skin = head < 1.0f;
                p[0] = skin ? 196 : 52;
                p[1] = skin ? 148 : 62;
                p[2] = skin ? 122 : 86;
                p[3] = (head < 1.0f || body < 1.0f) ? 255 : 0;
            } else {
                p[0] = std::uint8_t(20 + 60 * u);
                p[1] = std::uint8_t(60 + 90 * v);
                p[2] = std::uint8_t(150 + 90 * u);
                p[3] = 255;
            }
        }
    }
    return image;
}

/* For a wall: a chart whose lines, circles and corners show how it lies. */
Image test_chart()
{
    Image image;
    image.width = 1920;
    image.height = 1080;
    image.srgb = true;
    image.rgba.resize(std::size_t(image.width) * image.height * 4);
    for (std::uint32_t y = 0; y < image.height; ++y)
        for (std::uint32_t x = 0; x < image.width; ++x) {
            std::uint8_t *p = &image.rgba[(std::size_t(y) * image.width + x) * 4];
            const float u = float(x) / image.width, v = float(y) / image.height;
            const bool line = x % 120 < 4 || y % 120 < 4;
            const float r = std::hypot(float(x) - 960, float(y) - 540);
            const bool ring = std::fabs(r - 300) < 8 || r < 20;
            const bool corner = x < 240 && y > 200 && y < 440;
            p[0] = ring ? 255 : corner ? 255 : std::uint8_t((line ? 230 : 40) * (0.4f + 0.6f * u));
            p[1] = ring ? 240 : corner ? 60 : std::uint8_t((line ? 230 : 120) * (0.4f + 0.6f * v));
            p[2] = ring ? 80 : corner ? 60 : std::uint8_t(line ? 230 : 60);
            p[3] = 255;
        }
    return image;
}

ComPtr<ID3D12Resource> card_texture(Gpu &gpu, const Image &image)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = image.width;
    desc.Height = image.height;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    desc.SampleDesc.Count = 1;
    ComPtr<ID3D12Resource> texture, upload;
    check(gpu.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr, IID_PPV_ARGS(&texture)),
          "card texture");
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 total = 0;
    gpu.device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &total);
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = total;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    check(gpu.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)),
          "card upload");
    std::uint8_t *mapped = nullptr;
    check(upload->Map(0, nullptr, reinterpret_cast<void **>(&mapped)), "map card");
    for (std::uint32_t y = 0; y < image.height; ++y)
        std::copy_n(&image.rgba[std::size_t(y) * image.width * 4], image.width * 4,
                    mapped + std::size_t(y) * layout.Footprint.RowPitch);
    upload->Unmap(0, nullptr);
    gpu.run([&](ID3D12GraphicsCommandList *list) {
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = texture.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.pResource = upload.Get();
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = layout;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        D3D12_RESOURCE_BARRIER b{};
        b.Transition.pResource = texture.Get();
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        list->ResourceBarrier(1, &b);
    });
    return texture;
}

double median(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

/* CameraClock and adjusted(): what they must answer. Returns the failures. */
int check_motion()
{
    int failed = 0;
    const auto is = [&failed](const char *what, double value, double wanted) {
        if (std::fabs(value - wanted) < 1e-3)
            return;
        ++failed;
        std::printf("FAILED %s: %.4f, not %.4f\n", what, value, wanted);
    };
    using Mode = CameraClock::Mode;
    const auto at = [](Mode mode, double from, double rate, double now) {
        return CameraClock{true, mode, 10, from, rate, 4}.position(now);
    };
    is("once", at(Mode::Once, 0, 1, 12), 2);
    is("once, over", at(Mode::Once, 0, 1, 20), 4);
    is("once, backwards", at(Mode::Once, 4, -1, 11), 3);
    is("once, backwards, over", at(Mode::Once, 4, -1, 20), 0);
    is("before its start", at(Mode::Once, 1, 1, 5), 1);
    is("loop", at(Mode::Loop, 0, 1, 15), 1);
    is("loop, backwards", at(Mode::Loop, 1, -1, 13), 2);
    is("loop, twice as fast", at(Mode::Loop, 0, 2, 13), 2);
    is("bounce, out", at(Mode::Bounce, 0, 1, 13), 3);
    is("bounce, back", at(Mode::Bounce, 0, 1, 15), 3);
    is("bounce, again", at(Mode::Bounce, 0, 1, 19), 1);
    is("bounce from the way back", at(Mode::Bounce, 3, -1, 12), 1);
    is("bounce, turned at the start", at(Mode::Bounce, 3, -1, 14), 1);
    is("held", at(Mode::Loop, 4, 0, 99), 4);
    is("ended", CameraClock{true, Mode::Once, 10, 0, 1, 4}.ended(14.1), 1);
    is("ended, backwards", CameraClock{true, Mode::Once, 10, 4, -1, 4}.ended(14.1), 1);
    is("a loop never ends", CameraClock{true, Mode::Loop, 10, 0, 1, 4}.ended(99), 0);
    bool back = false;
    CameraClock{true, Mode::Bounce, 10, 0, 1, 4}.position(15, &back);
    is("bounce says it is on its way back", back, 1);

    const Camera camera{{0, 1, 5}, {0, 1, 0}, 40, 0.03f};
    const Camera same = adjusted(camera, {});
    is("no change: x", same.target.x, 0);
    is("no change: z", same.target.z, 0);
    is("no change: fov", same.verticalFovDegrees, 40);
    is("no change: focus", same.focusDistance, 5);
    is("to the right", adjusted(camera, {.right = 1}).eye.x, 1);
    is("forward", adjusted(camera, {.forward = 1}).eye.z, 4);
    is("forward keeps the focus where it was", adjusted(camera, {.forward = 1}).focusDistance, 4);
    is("pan right", adjusted(camera, {.pan = 90}).target.x, 5);
    is("tilt up", adjusted(camera, {.tilt = 30}).target.y, 3.5);
    is("blur off", adjusted(camera, {.blur = 0}).aperture, 0);
    return failed;
}

/* What the environment asks for. */
Settings chosen_settings()
{
    Settings settings;
    settings.rayReconstruction = std::getenv("FLUX_RENDER_RECONSTRUCTION") != nullptr;
    settings.denoise = std::getenv("FLUX_RENDER_NO_FILTER") == nullptr;
    if (const char *frames = std::getenv("FLUX_RENDER_HISTORY"))
        settings.movingHistory = std::atoi(frames);
    if (const char *upscaler = std::getenv("FLUX_RENDER_UPSCALER"))
        settings.upscaler = std::string(upscaler) == "dlss" ? Upscaler::Dlss : Upscaler::Fsr;
    if (const char *quality = std::getenv("FLUX_RENDER_QUALITY"))
        settings.upscaleQuality = UpscaleQuality(std::atoi(quality));
    return settings;
}

bool drawn_as_asked(const Renderer &renderer, const Settings &settings)
{
    return (!settings.rayReconstruction || renderer.reconstructing()) &&
           (settings.rayReconstruction || renderer.upscaling() == settings.upscaler);
}

std::vector<std::uint8_t> read_picture(Gpu &gpu, Renderer &renderer)
{
    const D3D12_RESOURCE_DESC desc = renderer.output()->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 total = 0;
    gpu.device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &total);
    ComPtr<ID3D12Resource> buffer = gpu.readback(total);
    gpu.run([&](ID3D12GraphicsCommandList *list) {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition.pResource = renderer.output();
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = buffer.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = layout;
        from.pResource = renderer.output();
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
    });
    std::uint8_t *mapped = nullptr;
    check(buffer->Map(0, nullptr, reinterpret_cast<void **>(&mapped)), "map picture");
    std::vector<std::uint8_t> bytes(mapped, mapped + total);
    buffer->Unmap(0, nullptr);
    return bytes;
}

/* A material changed on a scene that is loaded draws what a new load with it
 * draws, in the textures and geometry that are there. */
bool check_restyled(Gpu &gpu, const SetInfo &set, const Scene &scene)
{
    const auto drawn = [&](Renderer &renderer) {
        for (int i = 0; i < 24; ++i)
            gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, set.cameras[0].camera, {}); });
        return read_picture(gpu, renderer);
    };
    const auto load = [&](const Scene &what, const GpuScene *from) {
        std::shared_ptr<GpuScene> made;
        gpu.run([&](ID3D12GraphicsCommandList *list) {
            made = from ? GpuScene::restyle(gpu.device.Get(), list, *from, what)
                        : GpuScene::build(gpu.device.Get(), list, what);
        });
        made->releaseUploads();
        return made;
    };
    Scene painted = scene;
    for (Material &material : painted.materials) {
        material.baseColor = {0.1f, 0.6f, 0.2f};
        material.baseColorMap = -1;
        material.emission.x += 0.2f;
    }
    Scene known = painted; /* as load_image leaves the files the GPU has */
    std::shared_ptr<GpuScene> plain = load(scene, nullptr);
    const std::set<std::wstring> files = plain->files();
    std::size_t kept = 0;
    for (Image &image : known.images)
        if (files.count(image.file)) {
            image.rgba.clear();
            image.mips.clear();
            ++kept;
        }
    known.meshes.clear();

    const auto from = std::chrono::steady_clock::now();
    const std::shared_ptr<GpuScene> restyled = load(known, plain.get());
    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    const auto view = [&](const std::shared_ptr<GpuScene> &what) {
        Renderer renderer(gpu.device.Get());
        renderer.resize(kWidth, kHeight);
        renderer.setScene(what);
        return drawn(renderer);
    };
    const auto before = view(plain), fresh = view(load(painted, nullptr)), changed = view(restyled);
    plain.reset(); /* the restyled one holds what it was lent */
    const bool same = changed == fresh && view(restyled) == fresh && changed != before;
    std::printf("Materials changed in %.1f ms, %zu of %zu textures kept: %s\n", took, kept, scene.images.size(),
                same ? "as a new load draws them" : "NOT as a new load draws them");
    return same;
}

/* One scene, two cameras moving on their own: what the second adds to the
 * GPU's memory, and that neither disturbs the other. */
bool check_shared(Gpu &gpu, const SetInfo &set, const Scene &scene)
{
    ComPtr<IDXGIAdapter3> adapter;
    check(gpu.adapter.As(&adapter), "adapter 3");
    const auto used = [&] {
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
        return double(info.CurrentUsage) / (1024 * 1024);
    };
    const auto picture = [&](Renderer &renderer) { return read_picture(gpu, renderer); };
    const Settings settings = chosen_settings();
    /* An external denoiser is made beside the drawing, for as long as it takes. */
    const bool external = settings.rayReconstruction || settings.upscaler != Upscaler::None;
    const auto ready = [&](std::initializer_list<Renderer *> renderers) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        for (Renderer *renderer : renderers) {
            while (!drawn_as_asked(*renderer, settings) && std::chrono::steady_clock::now() < until)
                gpu.run([&](ID3D12GraphicsCommandList *list) { renderer->render(list, set.cameras[0].camera, settings); });
            renderer->invalidate();
        }
    };
    const auto play = [&](std::initializer_list<std::pair<Renderer *, const CameraPreset *>> views) {
        for (int i = 0; i < 60; ++i)
            gpu.run([&](ID3D12GraphicsCommandList *list) {
                for (const auto &[renderer, preset] : views)
                    renderer->render(list, camera_at(*preset, i / 60.0 * (1 + (preset == &set.cameras[1]))), settings);
            });
    };

    const double before = used();
    std::shared_ptr<GpuScene> shared;
    gpu.run([&](ID3D12GraphicsCommandList *list) { shared = GpuScene::build(gpu.device.Get(), list, scene); });
    shared->releaseUploads();
    const double loaded = used();
    std::vector<std::uint8_t> alone[2];
    for (int i = 0; i < 2; ++i) {
        Renderer renderer(gpu.device.Get());
        renderer.resize(kWidth, kHeight);
        renderer.setScene(shared);
        ready({&renderer});
        play({{&renderer, &set.cameras[std::size_t(i)]}});
        alone[i] = picture(renderer);
    }
    const double idle = used();
    Renderer first(gpu.device.Get());
    first.resize(kWidth, kHeight);
    first.setScene(shared);
    const double one = used();
    const auto opening = std::chrono::steady_clock::now();
    Renderer second(gpu.device.Get());
    second.resize(kWidth, kHeight);
    second.setScene(shared);
    const double opened = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - opening).count();
    const double two = used();
    ready({&first, &second});
    const double drawing = used();
    play({{&first, &set.cameras[0]}, {&second, &set.cameras[1]}});
    /* Noise begins elsewhere when that took another number of frames. */
    const auto apart = [&](Renderer &renderer, const std::vector<std::uint8_t> &other) {
        const std::vector<std::uint8_t> now = picture(renderer);
        if (!external)
            return now == other ? 0.0 : 255.0;
        double sum = 0;
        std::size_t count = 0;
        const auto value = [](const std::vector<std::uint8_t> &bytes, std::size_t i) {
            std::uint16_t half;
            std::memcpy(&half, &bytes[i], 2);
            return std::clamp(half_to_float(half), 0.0f, 1.0f);
        };
        for (std::size_t i = 0; i + 1 < now.size(); i += 2, ++count)
            sum += std::fabs(value(now, i) - value(other, i));
        return sum * 255 / double(count);
    };
    const double difference = std::max(apart(first, alone[0]), apart(second, alone[1]));
    const bool same = difference < 1.5;
    if (external)
        std::printf("Two with the external denoiser: %.0f MB more; %.2f of 255 from alone\n", drawing - two, difference);
    std::printf("GPU memory: the scene %.0f MB; the first camera %.0f MB, a second one %.0f MB\n", loaded - before,
                one - idle, two - one);
    std::printf("Another camera of a loaded scene opens in %.1f ms\n", opened);
    std::printf("Two cameras at once draw what each draws alone: %s\n", same ? "yes" : "NO");
    return same;
}

/* Bodies that move on a loaded scene: the picture ends as a new load with them
 * there would, what is on the way to it, and what it costs. */
bool check_bodies(Gpu &gpu, const SetInfo &set, const Scene &scene, const std::filesystem::path &out,
                  const std::wstring &tag)
{
    /* Every mesh a body, about its own middle; what moves is the largest that
     * is no part of the building. */
    Scene split = scene;
    split.bodies.assign(split.meshes.size(), {});
    std::size_t moved = 0;
    float largest = 0;
    for (std::size_t i = 0; i < split.meshes.size(); ++i) {
        Mesh &mesh = split.meshes[i];
        Float3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        for (const Vertex &v : mesh.vertices) {
            low = {std::min(low.x, v.position.x), std::min(low.y, v.position.y), std::min(low.z, v.position.z)};
            high = {std::max(high.x, v.position.x), std::max(high.y, v.position.y), std::max(high.z, v.position.z)};
        }
        const Float3 middle{(low.x + high.x) / 2, (low.y + high.y) / 2, (low.z + high.z) / 2};
        for (Vertex &v : mesh.vertices)
            v.position = {v.position.x - middle.x, v.position.y - middle.y, v.position.z - middle.z};
        mesh.body = int(i);
        split.bodies[i].row[0][3] = middle.x;
        split.bodies[i].row[1][3] = middle.y;
        split.bodies[i].row[2][3] = middle.z;
        const float size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
        if (size < 4 && size > largest) {
            largest = size;
            moved = i;
        }
    }
    std::printf("Bodies: %zu; \"%s\" moves, %.1f m, %zu triangles\n", split.bodies.size(),
                split.materials[std::size_t(split.meshes[moved].material)].name.c_str(), largest,
                split.meshes[moved].indices.size() / 3);
    /* Turned, stretched to one side, and moved. */
    const auto posed = [&](float t) {
        std::vector<Pose> poses = split.bodies;
        Pose &pose = poses[moved];
        const float angle = 0.6f * t, c = std::cos(angle), s = std::sin(angle), wide = 1 + 0.3f * t;
        const float x = pose.row[0][3], y = pose.row[1][3], z = pose.row[2][3];
        pose = {{{c * wide, 0, s, x + 0.8f * t}, {0, 1, 0, y + 0.25f * t}, {-s * wide, 0, c, z + 0.5f * t}}};
        return poses;
    };
    Scene baked = split;
    baked.bodies.clear();
    const std::vector<Pose> there = posed(1);
    for (Mesh &mesh : baked.meshes) {
        const Pose &pose = there[std::size_t(mesh.body)];
        const auto along = [&](Float3 v, int row, float w) {
            return pose.row[row][0] * v.x + pose.row[row][1] * v.y + pose.row[row][2] * v.z + pose.row[row][3] * w;
        };
        const bool turned = mesh.body == int(moved);
        mesh.body = 0;
        for (Vertex &v : mesh.vertices) {
            v.position = {along(v.position, 0, 1), along(v.position, 1, 1), along(v.position, 2, 1)};
            if (!turned)
                continue;
            /* Of posed(1): the turn, and the stretch the other way. */
            const Float3 n{v.normal.x / 1.3f, v.normal.y, v.normal.z};
            const float c = std::cos(0.6f), s = std::sin(0.6f);
            const Float3 w{c * n.x + s * n.z, n.y, -s * n.x + c * n.z};
            const float length = std::sqrt(w.x * w.x + w.y * w.y + w.z * w.z);
            v.normal = {w.x / length, w.y / length, w.z / length};
        }
    }
    const Settings settings = chosen_settings();
    const Camera &camera = set.cameras[0].camera;
    const auto open = [&](Renderer &renderer, const Scene &what) {
        gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.setScene(list, what); });
        renderer.releaseUploads();
        renderer.resize(kWidth, kHeight);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!drawn_as_asked(renderer, settings) && std::chrono::steady_clock::now() < until)
            gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, camera, settings); });
        renderer.invalidate();
    };
    const auto frame = [&](Renderer &renderer) {
        return gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, camera, settings); });
    };
    const auto settle = [&](Renderer &renderer, std::vector<double> *times = nullptr) {
        for (int i = 0; i < 2000 && (i == 0 || !renderer.converged(settings)); ++i) {
            const double ms = frame(renderer);
            if (times)
                times->push_back(ms);
        }
        return read(gpu, renderer.output());
    };
    const auto apart = [](const std::vector<float> &a, const std::vector<float> &b) {
        double sum = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            sum += std::fabs(std::sqrt(std::clamp(a[i], 0.0f, 1.0f)) - std::sqrt(std::clamp(b[i], 0.0f, 1.0f)));
        return sum * 255 / double(a.size());
    };

    std::vector<double> apiece, merged, moving, lit;
    Renderer fresh(gpu.device.Get()), live(gpu.device.Get());
    open(fresh, baked);
    const std::vector<float> wanted = settle(fresh, &merged);
    fresh.invalidate(); /* what chance leaves between two finished pictures */
    const double chance = apart(settle(fresh), wanted);
    open(live, split);
    const std::vector<float> start = settle(live, &apiece);
    double longest = 0;
    std::vector<float> after[3];
    for (int i = 1; i <= 60; ++i) {
        const auto from = std::chrono::steady_clock::now();
        live.setPoses(posed(float(i) / 60));
        moving.push_back(gpu.run([&](ID3D12GraphicsCommandList *list) { live.render(list, camera, settings); }));
        longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        if (i == 30)
            save(gpu, live.output(), out / (L"bodies-moving" + tag));
    }
    after[0] = read(gpu, live.output());
    for (int i = 0; i < 8; ++i)
        frame(live);
    after[1] = read(gpu, live.output());
    after[2] = settle(live);
    write(after[0], out / (L"bodies-arrived" + tag));
    write(after[2], out / (L"bodies-settled" + tag));
    write(wanted, out / (L"bodies-loaded" + tag));
    const double change = apart(start, wanted), settled = apart(after[2], wanted);
    std::printf("The move changes %.2f of 255; from a new load: moving %.2f, 8 frames later %.2f, settled %.2f "
                "(two loads: %.2f)\n",
                change, apart(after[0], wanted), apart(after[1], wanted), settled, chance);

    /* The same with the lights and the materials. */
    Scene dimmed = split;
    for (Light &light : dimmed.lights) {
        light.intensity *= 0.6f;
        light.position.x += 0.4f;
    }
    for (Material &material : dimmed.materials) {
        material.roughness = std::min(1.0f, material.roughness + 0.2f);
        material.baseColor.x *= 0.5f;
        material.emission.y *= 0.5f;
    }
    dimmed.bodies = there;
    open(fresh, dimmed);
    const std::vector<float> dim = settle(fresh);
    bool taken = true;
    for (int i = 1; i <= 20; ++i) {
        std::vector<Light> lights = split.lights;
        for (Light &light : lights) {
            light.intensity *= 1 - 0.4f * i / 20;
            light.position.x += 0.4f * i / 20;
        }
        live.setLights(i == 20 ? dimmed.lights : lights, split.environment);
        if (i > 10)
            taken = live.setMaterials(dimmed) && taken;
        lit.push_back(frame(live));
    }
    const std::vector<float> dimArrived = read(gpu, live.output()), dimSettled = settle(live);
    write(dimArrived, out / (L"lights-arrived" + tag));
    write(dim, out / (L"lights-loaded" + tag));
    const double lights = apart(dimSettled, dim);
    std::printf("Other lights and materials change %.2f; from a new load: at once %.2f, settled %.2f\n",
                apart(wanted, dim), apart(dimArrived, dim), lights);
    std::printf("GPU ms (median): one body %.2f, a body for each mesh %.2f, one moving %.2f, lights %.2f; "
                "the longest frame with its wait %.1f ms\n",
                median(merged), median(apiece), median(moving), median(lit), longest);
    if (!dimmed.materials.front().name.empty()) {
        Scene other = dimmed; /* one of other maps is not */
        other.materials.front().normalMap = other.materials.front().normalMap < 0 ? 0 : -1;
        taken = taken && !live.setMaterials(other);
    }
    if (!taken)
        std::puts("Materials taken or refused WRONGLY");
    const bool same = taken && settled < chance * 1.3 + 0.03 && lights < chance * 1.3 + 0.03;
    std::printf("Moved bodies draw as loaded there: %s\n", same ? "yes" : "NO");
    return same;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3) {
        std::puts("flux-render-preview <virtual-sets folder> <out folder> [adapter index] [set]");
        return 2;
    }
    try {
        const std::filesystem::path assets = argv[1], out = argv[2];
        std::filesystem::create_directories(out);
        const unsigned adapter = argc > 3 ? unsigned(_wtoi(argv[3])) : 0;
        const int failures = check_motion();
        std::printf("Camera clock and adjustment: %s\n", failures ? "FAILED" : "ok");
        Gpu gpu(adapter);
        const std::filesystem::path wanted = argc > 4 ? argv[4] : L"newsroom";
        const auto set = std::find_if(builtin_sets().begin(), builtin_sets().end(),
                                      [&](const SetInfo &info) { return info.id == wanted.string(); });
        if (set == builtin_sets().end())
            throw std::runtime_error("unknown set " + wanted.string());
        const std::wstring name = wanted.wstring() + L"-";
        const std::wstring tag = L"-gpu" + std::to_wstring(adapter) + L".png";

        Scene scene = dressed_set(*set, assets);
        /* FLUX_RENDER_LIVE=lit: the wall's picture as its own light instead, traced
         * as everything is: what the live one is to come close to. */
        if (const char *live = std::getenv("FLUX_RENDER_LIVE"); live && std::string(live) == "lit") {
            Image chart = test_chart();
            const Card wall = scene.cards.back();
            Image shown = chart;
            for (std::uint32_t y = 0; y < chart.height; ++y) {
                const float v = (float(y) / chart.height - 0.5f) * wall.span.y + 0.5f;
                std::memcpy(&shown.rgba[std::size_t(y) * chart.width * 4],
                            &chart.rgba[std::size_t(v * chart.height) * chart.width * 4], chart.width * 4);
            }
            build_mips(shown);
            for (Material &material : scene.materials)
                if (material.name == wall.surface)
                    material.emissionMap = int(scene.images.size());
            scene.images.push_back(std::move(shown));
            scene.cards.pop_back();
        }
        std::size_t triangles = 0;
        for (const Mesh &mesh : scene.meshes)
            triangles += mesh.indices.size() / 3;
        std::printf("Scene: %zu meshes, %zu triangles, %zu textures, %zu lights\n", scene.meshes.size(),
                    triangles, scene.images.size(), scene.lights.size());

        const bool quick = std::getenv("FLUX_RENDER_QUICK") != nullptr; /* the camera move only */
        const bool shares = quick || std::getenv("FLUX_RENDER_BODIES") || (check_shared(gpu, *set, scene) && check_restyled(gpu, *set, scene));
        const bool moves = quick || check_bodies(gpu, *set, scene, out, L"-" + wanted.wstring() + tag);
        if (std::getenv("FLUX_RENDER_CHECKS") || std::getenv("FLUX_RENDER_BODIES")) {
            if (std::getenv("FLUX_RENDER_DEBUG"))
                std::printf("Debug layer warnings and errors: %u\n", gpu.debugMessages);
            return failures || !shares || !moves ? 1 : 0;
        }

        Renderer renderer(gpu.device.Get());
        gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.setScene(list, scene); });
        renderer.releaseUploads();
        renderer.resize(kWidth, kHeight);
        const auto screen = card_texture(gpu, test_picture(false));
        const auto presenter = card_texture(gpu, test_picture(true));
        const auto chart = card_texture(gpu, test_chart());
        for (std::uint32_t i = 0; i < scene.cards.size(); ++i)
            renderer.setCardTexture(i, (!scene.cards[i].surface.empty() ? chart : set->places[i].presenter ? presenter : screen).Get(),
                                    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);

        const Camera wide = set->cameras.front().camera, close = set->cameras[2].camera;
        const Settings settings = chosen_settings();
        const bool external = settings.rayReconstruction || settings.upscaler != Upscaler::None;
        const auto works = [&] { return drawn_as_asked(renderer, settings); };
        if (external) {
            /* It is made beside the drawing. */
            const auto from = std::chrono::steady_clock::now();
            const auto elapsed = [&] {
                return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
            };
            int drawn = 0;
            for (; !works() && elapsed() < 20; ++drawn)
                gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, wide, settings); });
            std::printf("Reconstruction: %s after %.0f ms, %d frames meanwhile; draws %ux%u\n",
                        works() ? "works" : "NOT AVAILABLE", elapsed() * 1000, drawn, renderer.renderWidth(),
                        renderer.renderHeight());
            /* Off and on again: the drawing never waits for it. */
            Settings without = settings;
            without.rayReconstruction = false;
            without.upscaler = Upscaler::None;
            double longest = 0;
            const auto draw = [&](const Settings &chosen) {
                const double before = elapsed();
                gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, wide, chosen); });
                longest = std::max(longest, elapsed() - before);
            };
            renderer.invalidate();
            for (int i = 0; i < 30; ++i)
                draw(without);
            const bool off = !renderer.reconstructing() && renderer.upscaling() == Upscaler::None;
            for (int i = 0; i < 5; ++i)
                draw(settings);
            for (int i = 0; i < 30; ++i) /* while the next one is being made */
                draw(without);
            renderer.invalidate();
            for (const double start = elapsed(); !works() && elapsed() < start + 20;)
                draw(settings);
            std::printf("Turned off and on again: %s, the longest frame %.0f ms\n",
                        off && works() ? "yes" : "NO", longest * 1000);
            renderer.invalidate();
        }
        auto frame = [&](const Camera &camera) {
            return gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, camera, settings); });
        };

        if (const char *times = std::getenv("FLUX_RENDER_REPEAT")) {
            /* The finished picture is the same whatever came before it. */
            std::vector<float> first;
            double most = 0;
            for (int n = 0; n < std::atoi(times); ++n) {
                renderer.invalidate();
                do
                    frame(wide);
                while (!renderer.converged(settings));
                const std::vector<float> now = read(gpu, renderer.output());
                if (first.empty())
                    first = now;
                double difference = 0;
                for (std::size_t i = 0; i < now.size(); ++i)
                    difference += std::fabs(std::clamp(now[i], 0.0f, 1.0f) - std::clamp(first[i], 0.0f, 1.0f));
                difference *= 255.0 / double(now.size());
                if (difference > most) {
                    most = difference;
                    write(now, out / (name + L"farthest" + tag));
                }
                std::printf("%.3f ", difference);
            }
            std::printf("\nFinished %s times: at most %.3f of 255 apart\n", times, most);
            return most < 0.5 ? 0 : 1;
        }

        /* A still wide shot: converging, then finished. */
        std::vector<double> converging, finished;
        for (int i = 0; i < settings.targetSamples; ++i) {
            converging.push_back(frame(wide));
            if (i == 0)
                save(gpu, renderer.output(), out / (name + L"wide-001" + tag));
            if (i == 15)
                save(gpu, renderer.output(), out / (name + L"wide-016" + tag));
        }
        save(gpu, renderer.output(), out / (name + L"wide-final" + tag));
        while (!renderer.converged(settings))
            converging.push_back(frame(wide));
        save(gpu, renderer.output(), out / (name + L"wide-finished" + tag));
        for (int i = 0; i < 30; ++i)
            finished.push_back(frame(wide));

        /* A camera move from the wide shot to a close shot over two seconds. */
        std::vector<double> moving;
        Camera middle;
        for (int i = 1; i <= 120; ++i) {
            float t = float(i) / 120;
            t = t * t * (3 - 2 * t);
            auto mix = [&](Float3 a, Float3 b) {
                return Float3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            };
            const Camera camera{mix(wide.eye, close.eye), mix(wide.target, close.target),
                                wide.verticalFovDegrees + (close.verticalFovDegrees - wide.verticalFovDegrees) * t,
                                wide.aperture};
            moving.push_back(frame(camera));
            if (i == 60) {
                save(gpu, renderer.output(), out / (name + L"moving" + tag));
                middle = camera;
            }
            if (i == 61)
                save(gpu, renderer.output(), out / (name + L"moving-next" + tag));
        }
        /* The camera has stopped: how soon the picture settles. */
        for (int i = 1; i <= 8; ++i)
            frame(close);
        save(gpu, renderer.output(), out / (name + L"stopped-008" + tag));
        for (const auto &[count, file] : {std::pair{4, L"stopped-012"}, {4, L"stopped-016"}, {16, L"stopped-032"}}) {
            for (int i = 0; i < count; ++i)
                frame(close);
            save(gpu, renderer.output(), out / (name + file + tag));
        }
        /* A slow move: what of the change from frame to frame is no movement. */
        {
            std::vector<float> before, last;
            double flicker = 0;
            const int warm = 40, counted = 10;
            for (int i = 0; i < warm + counted; ++i) {
                Camera camera = wide;
                camera.eye.x += 0.002f * i;
                camera.target.x += 0.002f * i;
                frame(camera);
                if (i < warm - 2)
                    continue;
                std::vector<float> now = read(gpu, renderer.output());
                for (float &v : now)
                    v = std::sqrt(std::clamp(v, 0.0f, 1.0f)) * 255;
                if (i >= warm)
                    for (std::size_t k = 0; k < now.size(); ++k)
                        flicker += std::fabs(before[k] - 2 * last[k] + now[k]);
                before = std::move(last);
                last = std::move(now);
            }
            std::printf("Flicker of a slow move: %.3f\n", flicker / counted / (double(kWidth) * kHeight * 3));
        }
        /* From one place to another at once: nothing of the first may stay. */
        for (int i = 0; i < settings.targetSamples; ++i)
            frame(close);
        for (int i = 0; i < settings.targetSamples; ++i) {
            frame(middle);
            if (i == 3)
                save(gpu, renderer.output(), out / (name + L"jump-004" + tag));
        }
        save(gpu, renderer.output(), out / (name + L"jump-finished" + tag));
        /* What the moving frame would be with all the time in the world. */
        if (std::getenv("FLUX_RENDER_REFERENCE")) {
            /* The mean of pictures made apart: one long mean would lose its
             * last samples to the textures' precision. */
            Settings plain;
            plain.targetSamples = 64;
            plain.denoise = false;
            for (const auto &[camera, label] :
                 {std::pair{middle, L"moving"}, std::pair{close, L"close"}, std::pair{wide, L"wide"}}) {
                constexpr int kPictures = 32;
                std::vector<float> mean(std::size_t(kWidth) * kHeight * 3);
                for (int picture = 0; picture < kPictures; ++picture) {
                    renderer.invalidate();
                    gpu.run([&](ID3D12GraphicsCommandList *list) {
                        for (int i = 0; i < 3; ++i)
                            renderer.render(list, camera, plain);
                    });
                    for (int i = 3; i < plain.targetSamples; ++i)
                        gpu.run([&](ID3D12GraphicsCommandList *list) { renderer.render(list, camera, plain); });
                    const std::vector<float> one = read(gpu, renderer.output());
                    for (std::size_t i = 0; i < one.size(); ++i)
                        mean[i] += one[i] / kPictures;
                }
                write(mean, out / (name + label + L"-reference" + tag));
            }
        }
        for (const CameraPreset &preset : set->cameras) {
            if (quick)
                break;
            for (int i = 0; i < settings.targetSamples; ++i)
                frame(preset.camera);
            save(gpu, renderer.output(), out / (name + std::filesystem::path(preset.id).wstring() + tag));
        }

        std::printf("GPU ms per 1080p frame (median / max)\n");
        auto report = [](const char *name, const std::vector<double> &v) {
            std::printf("  %-28s %6.2f / %6.2f\n", name, median(v), *std::max_element(v.begin(), v.end()));
        };
        report("still, converging", converging);
        report("still, finished", finished);
        report("moving camera", moving);
        if (std::getenv("FLUX_RENDER_DEBUG"))
            std::printf("Debug layer warnings and errors: %u\n", gpu.debugMessages);
        return failures || !shares || !moves ? 1 : 0;
    } catch (const std::exception &error) {
        std::printf("error: %s\n", error.what());
        return 1;
    }
}
