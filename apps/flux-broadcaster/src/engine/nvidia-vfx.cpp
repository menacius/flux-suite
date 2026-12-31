#include "nvidia-vfx.h"

#include "media/nvidia-afx.h"
#include "safe-mode.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>
#include <type_traits>

namespace flux::broadcaster::engine {
namespace {

/* The SDK's image (nvCVImage.h) and the values of its enums used here. */
struct NvCVImage {
    unsigned width, height;
    int pitch;
    int pixelFormat, componentType;
    unsigned char pixelBytes, componentBytes, numComponents, planar, gpuMem, colorspace, reserved[2];
    void *pixels, *deletePtr;
    void (*deleteProc)(void *);
    unsigned long long bufferBytes;
};
constexpr int kA = 2, kBgr = 5, kRgba = 6, kU8 = 1, kF32 = 7;
constexpr unsigned kChunky = 0, kPlanar = 1, kCpu = 0, kGpu = 1;

struct Api {
    int (*createEffect)(const char *, void **) = nullptr;
    void (*destroyEffect)(void *) = nullptr;
    int (*setU32)(void *, const char *, unsigned) = nullptr;
    int (*setF32)(void *, const char *, float) = nullptr;
    int (*setString)(void *, const char *, const char *) = nullptr;
    int (*setStream)(void *, const char *, void *) = nullptr;
    int (*setImage)(void *, const char *, NvCVImage *) = nullptr;
    int (*load)(void *) = nullptr;
    int (*run)(void *, int) = nullptr;
    int (*streamCreate)(void **) = nullptr;
    void (*streamDestroy)(void *) = nullptr;
    int (*allocateState)(void *, void **) = nullptr;
    int (*deallocateState)(void *, void *) = nullptr;
    int (*setState)(void *, const char *, void **) = nullptr;
    int (*init)(NvCVImage *, unsigned, unsigned, int, void *, int, int, unsigned, unsigned) = nullptr;
    int (*alloc)(NvCVImage *, unsigned, unsigned, int, int, unsigned, unsigned, unsigned) = nullptr;
    void (*dealloc)(NvCVImage *) = nullptr;
    int (*transfer)(const NvCVImage *, NvCVImage *, float, void *, NvCVImage *) = nullptr;
    std::filesystem::path folder;
    bool ok = false;
};

const Api &api()
{
    static const Api loaded = [] {
        Api a;
        wchar_t value[1024];
        DWORD n = GetEnvironmentVariableW(L"NV_VIDEO_EFFECTS_PATH", value, 1024);
        if (n > 0 && n < 1024) {
            a.folder = value;
        } else {
            n = GetEnvironmentVariableW(L"ProgramFiles", value, 1024);
            if (n == 0 || n >= 1024)
                return a;
            a.folder = std::filesystem::path(value) / L"NVIDIA Corporation" / L"NVIDIA Video Effects";
        }
        std::error_code error;
        if (!std::filesystem::exists(a.folder / L"NVVideoEffects.dll", error))
            return a;
        const auto open = [&a](const wchar_t *name) {
            return LoadLibraryExW((a.folder / name).c_str(), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        };
        const HMODULE images = open(L"NVCVImage.dll"), effects = open(L"NVVideoEffects.dll");
        if (!images || !effects)
            return a;
        bool all = true;
        const auto find = [&all](HMODULE module, auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(GetProcAddress(module, name));
            all = all && function != nullptr;
        };
        find(effects, a.createEffect, "NvVFX_CreateEffect");
        find(effects, a.destroyEffect, "NvVFX_DestroyEffect");
        find(effects, a.setU32, "NvVFX_SetU32");
        find(effects, a.setF32, "NvVFX_SetF32");
        find(effects, a.setString, "NvVFX_SetString");
        find(effects, a.setStream, "NvVFX_SetCudaStream");
        find(effects, a.setImage, "NvVFX_SetImage");
        find(effects, a.load, "NvVFX_Load");
        find(effects, a.run, "NvVFX_Run");
        find(effects, a.streamCreate, "NvVFX_CudaStreamCreate");
        find(effects, a.streamDestroy, "NvVFX_CudaStreamDestroy");
        find(images, a.init, "NvCVImage_Init");
        find(images, a.alloc, "NvCVImage_Alloc");
        find(images, a.dealloc, "NvCVImage_Dealloc");
        find(images, a.transfer, "NvCVImage_Transfer");
        a.ok = all;
        /* From SDK 0.7; only some effects need them. */
        find(effects, a.allocateState, "NvVFX_AllocateState");
        find(effects, a.deallocateState, "NvVFX_DeallocateState");
        find(effects, a.setState, "NvVFX_SetStateObjectHandleArray");
        return a;
    }();
    return loaded;
}

/* Threads that still hold something of the card's. */
std::atomic<int> workers{0};

std::uint32_t aligned(std::uint32_t bytes)
{
    return (bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
}

} // namespace

bool nvidia_video_effects_available()
{
    return !safe_mode() && api().ok;
}

/* One effect and its thread, which makes, runs and destroys it: nothing of
 * the engine's waits for the GPU's model being built. */
struct NvidiaVideoEffects::Worker {
    Kind kind;
    int mode;
    std::uint32_t width, height, outWidth, outHeight;

    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::uint8_t> input, output;
    bool waiting = false, quit = false;
    std::atomic<bool> ready{false}; /* the models are built */
    std::atomic<float> strength{0.5f};
    std::uint64_t serial = 0;

    static void run(std::shared_ptr<Worker> self);
    void work();
};

void NvidiaVideoEffects::Worker::run(std::shared_ptr<Worker> self)
{
    self->work();
}

void NvidiaVideoEffects::Worker::work()
{
    const Api &a = api();
    void *effect = nullptr, *blur = nullptr, *stream = nullptr, *state = nullptr;
    NvCVImage in{}, out{}, blurred{}, temporary{};
    const bool background = kind == Kind::RemoveBackground || kind == Kind::BlurBackground;
    const char *name = background ? "GreenScreen"
                       : kind == Kind::ArtifactReduction ? "ArtifactReduction"
                       : kind == Kind::Denoise ? "Denoising" : "SuperRes";
    float applied = strength;

    media::nvidia_audio_loading(1);
    int status = a.createEffect(name, &effect);
    if (status == 0)
        status = a.streamCreate(&stream);
    if (status == 0) {
        const std::u8string models = (a.folder / L"models").u8string();
        a.setString(effect, "ModelDir", std::string(models.begin(), models.end()).c_str());
        a.setStream(effect, "CudaStream", stream);
        if (background) {
            status = a.alloc(&in, width, height, kBgr, kU8, kChunky, kGpu, 1);
            if (status == 0)
                status = a.alloc(&out, width, height, kA, kU8, kChunky, kGpu, 1);
        } else {
            status = a.alloc(&in, width, height, kBgr, kF32, kPlanar, kGpu, 1);
            if (status == 0)
                status = a.alloc(&out, outWidth, outHeight, kBgr, kF32, kPlanar, kGpu, 1);
        }
    }
    if (status == 0) {
        a.setImage(effect, "SrcImage0", &in);
        a.setImage(effect, "DstImage0", &out);
        if (background) {
            a.setU32(effect, "MaxInputWidth", width);
            a.setU32(effect, "MaxInputHeight", height);
        }
        if (kind == Kind::Denoise)
            a.setF32(effect, "Strength", float(mode));
        else
            a.setU32(effect, "Mode", unsigned(mode));
        if ((background || kind == Kind::Denoise) && a.allocateState && a.setState &&
            a.allocateState(effect, &state) == 0)
            a.setState(effect, "State", &state);
        status = a.load(effect);
    }
    if (status == 0 && kind == Kind::BlurBackground) {
        status = a.createEffect("BackgroundBlur", &blur);
        if (status == 0)
            status = a.alloc(&blurred, width, height, kBgr, kU8, kChunky, kGpu, 1);
        if (status == 0) {
            a.setStream(blur, "CudaStream", stream);
            a.setImage(blur, "SrcImage0", &in);
            a.setImage(blur, "SrcImage1", &out);
            a.setImage(blur, "DstImage0", &blurred);
            a.setF32(blur, "Strength", applied);
            status = a.load(blur);
        }
    }
    media::nvidia_audio_loading(-1);
    if (status != 0)
        std::fprintf(stderr, "[nvidia] video effect %s %ux%u: error %d\n", name, width, height, status);

    std::vector<std::uint8_t> picture, matte, result(std::size_t(outWidth) * outHeight * 4);
    if (kind == Kind::RemoveBackground)
        matte.resize(std::size_t(width) * height);
    ready = status == 0;
    while (status == 0) {
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [this] { return waiting || quit; });
            if (quit)
                break;
            picture.swap(input);
            waiting = false;
        }
        NvCVImage cpuIn{}, cpuOut{};
        a.init(&cpuIn, width, height, int(width) * 4, picture.data(), kRgba, kU8, kChunky, kCpu);
        a.init(&cpuOut, outWidth, outHeight, int(outWidth) * 4, result.data(), kRgba, kU8, kChunky, kCpu);
        int error = a.transfer(&cpuIn, &in, background ? 1.0f : 1.0f / 255.0f, stream, &temporary);
        if (error == 0)
            error = a.run(effect, 0);
        if (error == 0 && kind == Kind::RemoveBackground) {
            /* The picture itself, with the matte as its alpha. */
            NvCVImage cpuMatte{};
            a.init(&cpuMatte, width, height, int(width), matte.data(), kA, kU8, kChunky, kCpu);
            error = a.transfer(&out, &cpuMatte, 1.0f, stream, &temporary);
            if (error == 0) {
                result = picture;
                for (std::size_t i = 0; i < matte.size(); ++i)
                    result[i * 4 + 3] = std::uint8_t((unsigned(result[i * 4 + 3]) * matte[i] + 127) / 255);
            }
        } else if (error == 0) {
            if (kind == Kind::BlurBackground) {
                const float wanted = strength;
                if (wanted != applied) {
                    applied = wanted;
                    a.setF32(blur, "Strength", applied);
                    error = a.load(blur);
                }
                if (error == 0)
                    error = a.run(blur, 0);
                if (error == 0)
                    error = a.transfer(&blurred, &cpuOut, 1.0f, stream, &temporary);
            } else {
                error = a.transfer(&out, &cpuOut, 255.0f, stream, &temporary);
            }
            for (std::size_t i = 3; i < result.size(); i += 4)
                result[i] = 255;
        }
        if (error != 0) {
            std::fprintf(stderr, "[nvidia] video effect %s: run failed (%d)\n", name, error);
            break;
        }
        std::lock_guard lock(mutex);
        output = result;
        ++serial;
    }
    /* A failed one gets no more pictures. */
    ready = false;
    {
        std::unique_lock lock(mutex);
        wake.wait(lock, [this] { return quit; });
    }
    if (state && a.deallocateState)
        a.deallocateState(effect, state);
    if (effect)
        a.destroyEffect(effect);
    if (blur)
        a.destroyEffect(blur);
    a.dealloc(&in);
    a.dealloc(&out);
    a.dealloc(&blurred);
    a.dealloc(&temporary);
    if (stream)
        a.streamDestroy(stream);
    --workers;
}

NvidiaVideoEffects &NvidiaVideoEffects::instance()
{
    static NvidiaVideoEffects effects;
    return effects;
}

NvidiaVideoEffects::Request NvidiaVideoEffects::update(D3D12Context &context, RenderGraph &graph,
                                                       const std::string &key, Kind kind, int mode, float scale,
                                                       float strength, std::uint32_t width, std::uint32_t height)
{
    Request request;
    if (!nvidia_video_effects_available() || !width || !height)
        return request;
    /* The background model's smallest picture. */
    if ((kind == Kind::RemoveBackground || kind == Kind::BlurBackground) && (width < 512 || height < 288))
        return request;
    const std::uint32_t outWidth = kind == Kind::SuperResolution ? std::uint32_t(float(width) * scale + 0.5f) : width;
    const std::uint32_t outHeight =
        kind == Kind::SuperResolution ? std::uint32_t(float(height) * scale + 0.5f) : height;

    m_context = &context;
    auto &slot = m_instances[key];
    if (!slot)
        slot = std::make_unique<Instance>();
    Instance &instance = *slot;
    Worker *worker = instance.worker.get();
    if (!worker || worker->kind != kind || worker->mode != mode || worker->width != width ||
        worker->height != height || worker->outWidth != outWidth || worker->outHeight != outHeight) {
        if (worker) {
            std::lock_guard lock(worker->mutex);
            worker->quit = true;
            worker->wake.notify_all();
        }
        instance.worker = std::make_shared<Worker>();
        worker = instance.worker.get();
        worker->kind = kind;
        worker->mode = mode;
        worker->width = width;
        worker->height = height;
        worker->outWidth = outWidth;
        worker->outHeight = outHeight;
        worker->strength = strength;
        instance.uploaded = 0;
        ++workers;
        std::thread(Worker::run, instance.worker).detach();
    }

    worker->strength = strength;
    const bool first = instance.frame != m_frame;
    instance.frame = m_frame;
    if (first && worker->ready) {
        const auto free = std::find_if(instance.pictures.begin(), instance.pictures.end(),
                                       [](const Slot &s) { return !s.pending && !s.drawn; });
        if (free != instance.pictures.end()) {
            Slot &picture = *free;
            if (picture.width != width || picture.height != height) {
                picture.width = picture.height = 0;
                D3D12_CLEAR_VALUE clear{};
                clear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                clear.Color[3] = 1.0f;
                picture.texture = create_texture_2d(context.device(), width, height, DXGI_FORMAT_R8G8B8A8_UNORM,
                                                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                                    D3D12_RESOURCE_STATE_COPY_SOURCE, L"Flux NVIDIA picture",
                                                    D3D12_HEAP_FLAG_NONE, &clear);
                picture.rowPitch = aligned(width * 4);
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = std::uint64_t(picture.rowPitch) * height;
                desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                picture.readback.Reset();
                if (picture.texture &&
                    SUCCEEDED(context.device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                        IID_PPV_ARGS(&picture.readback)))) {
                    picture.width = width;
                    picture.height = height;
                }
            }
            if (picture.width) {
                request.picture = graph.importTexture(picture.texture.Get(),
                                                      {width, height, DXGI_FORMAT_R8G8B8A8_UNORM},
                                                      D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                      D3D12_RESOURCE_STATE_COPY_SOURCE, "NVIDIA picture");
                graph.markOutput(request.picture);
                picture.drawn = true;
            }
        }
    }
    if (instance.uploaded && instance.result) {
        request.resultDesc = {instance.resultWidth, instance.resultHeight, DXGI_FORMAT_R8G8B8A8_UNORM};
        request.result = graph.importTexture(instance.result.Get(), request.resultDesc,
                                             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "NVIDIA result");
    }
    return request;
}

void NvidiaVideoEffects::beginFrame(D3D12Context &context)
{
    ++m_frame;
    const std::uint64_t completed = context.completedFrameValue();
    std::erase_if(m_retired, [completed](const auto &r) { return r.first <= completed; });
    for (auto it = m_instances.begin(); it != m_instances.end();) {
        Instance &instance = *it->second;
        Worker &worker = *instance.worker;
        bool busy = false;
        Slot *newest = nullptr;
        for (Slot &slot : instance.pictures) {
            if (!slot.pending)
                continue;
            if (slot.fence > completed) {
                busy = true;
                continue;
            }
            slot.pending = false;
            if (!newest || slot.fence > newest->fence)
                newest = &slot;
        }
        /* The thread takes the latest picture there is when it is free. */
        if (newest) {
            const std::size_t row = std::size_t(newest->width) * 4;
            const D3D12_RANGE range{0, std::size_t(newest->rowPitch) * newest->height};
            void *mapped = nullptr;
            if (SUCCEEDED(newest->readback->Map(0, &range, &mapped))) {
                {
                    std::lock_guard lock(worker.mutex);
                    if (newest->width == worker.width && newest->height == worker.height) {
                        worker.input.resize(row * newest->height);
                        for (std::uint32_t y = 0; y < newest->height; ++y)
                            std::memcpy(worker.input.data() + y * row,
                                        static_cast<const std::uint8_t *>(mapped) +
                                            std::size_t(y) * newest->rowPitch,
                                        row);
                        worker.waiting = true;
                    }
                }
                worker.wake.notify_all();
                const D3D12_RANGE noWrite{0, 0};
                newest->readback->Unmap(0, &noWrite);
            }
        }
        /* Not drawn for a while: the model and its memory go. */
        if (m_frame - instance.frame > 600 && !busy) {
            {
                std::lock_guard lock(worker.mutex);
                worker.quit = true;
            }
            worker.wake.notify_all();
            if (instance.result)
                m_retired.emplace_back(m_submitted, instance.result);
            it = m_instances.erase(it);
            continue;
        }
        ++it;
    }
}

void NvidiaVideoEffects::record(ID3D12GraphicsCommandList *list)
{
    for (auto &[key, instance] : m_instances) {
        for (Slot &slot : instance->pictures) {
            if (!slot.drawn)
                continue;
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = slot.texture.Get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = slot.readback.Get();
            destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, slot.width, slot.height, 1,
                                                     slot.rowPitch};
            list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        }
        /* A new result into its texture, for the next frame on. */
        Worker &worker = *instance->worker;
        std::lock_guard lock(worker.mutex);
        if (worker.serial == 0 || worker.serial == instance->uploaded || !m_context)
            continue;
        const DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
        const std::uint32_t row = worker.outWidth * 4, pitch = aligned(row);
        if (!instance->result || instance->resultWidth != worker.outWidth ||
            instance->resultHeight != worker.outHeight) {
            if (instance->result)
                m_retired.emplace_back(m_submitted + 1, instance->result);
            instance->result = create_texture_2d(m_context->device(), worker.outWidth, worker.outHeight, format,
                                                 D3D12_RESOURCE_FLAG_NONE,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, L"Flux NVIDIA result");
            if (!instance->result)
                continue;
            instance->resultWidth = worker.outWidth;
            instance->resultHeight = worker.outHeight;
        }
        auto staging = m_context->allocateUpload(std::uint64_t(pitch) * worker.outHeight);
        for (std::uint32_t y = 0; y < worker.outHeight; ++y) {
            std::uint8_t *to = static_cast<std::uint8_t *>(staging.cpu) + std::size_t(y) * pitch;
            std::memcpy(to, worker.output.data() + std::size_t(y) * row, row);
        }
        auto into = transition_barrier(instance->result.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                       D3D12_RESOURCE_STATE_COPY_DEST);
        list->ResourceBarrier(1, &into);
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = instance->result.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = staging.buffer;
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint.Offset = staging.offset;
        source.PlacedFootprint.Footprint = {format, worker.outWidth, worker.outHeight, 1, pitch};
        list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        auto back = transition_barrier(instance->result.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &back);
        instance->uploaded = worker.serial;
    }
}

void NvidiaVideoEffects::submitted(std::uint64_t fenceValue)
{
    m_submitted = fenceValue;
    for (auto &[key, instance] : m_instances)
        for (Slot &slot : instance->pictures)
            if (slot.drawn) {
                slot.drawn = false;
                slot.pending = true;
                slot.fence = fenceValue;
            }
}

void NvidiaVideoEffects::clear()
{
    for (auto &[key, instance] : m_instances) {
        std::lock_guard lock(instance->worker->mutex);
        instance->worker->quit = true;
        instance->worker->wake.notify_all();
    }
    m_instances.clear();
    m_retired.clear();
    m_context = nullptr;
    /* They let go of the card; one still building its model is left. */
    for (int i = 0; i < 300 && workers > 0; ++i)
        Sleep(10);
}

} // namespace flux::broadcaster::engine
