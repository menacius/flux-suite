#include "flux-render/shader-progress.h"
#include "flux-render/renderer.h"
#include "flux-render/ies.h"

#include "reconstruction.h"

#include "raytrace_cs_antialias.h"
#include "raytrace_cs_composite.h"
#include "raytrace_cs_filter.h"
#include "raytrace_cs_glow_blur.h"
#include "raytrace_cs_glow_down.h"
#include "raytrace_cs_guides.h"
#include "raytrace_cs_lens.h"
#include "raytrace_cs_live.h"
#include "raytrace_cs_live_soft.h"
#include "raytrace_cs_reconstructed.h"
#include "raytrace_cs_resolve.h"
#include "raytrace_cs_temporal.h"
#include "raytrace_cs_trace.h"

#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace flux::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr std::uint32_t kMaxCards = 8;
constexpr std::uint32_t kMaxImages = 1024;
constexpr std::uint32_t kUavCount = 40;
constexpr std::uint32_t kGuideAlbedo = 14, kOutput = 18, kResolved = 19;
constexpr std::uint32_t kFirstGlow = 21, kLastGlow = 24; /* of a quarter size */
/* What an external denoiser reads, and its picture. */
constexpr std::uint32_t kGuideSpecular = 27, kGuideNormal = 28, kGuideMotion = 29, kGuideDepth = 30, kGuideHit = 31,
                        kReconstructed = 32;
/* Only there with a picture on a surface: where the camera sees it, and the
 * levels of its soft copies. */
constexpr std::uint32_t kLive = 33, kLiveSoft = 34;
constexpr std::uint32_t kSoftSize = 128, kSoftLevels = kUavCount - kLiveSoft; /* as in raytrace.hlsl */
/* Constant buffers of frames that may still be in flight. */
constexpr std::uint32_t kConstantSlots = 4;
/* Descriptor heap: UAVs, then a table of card pictures for each of those
 * frames, then the scene's images. */
constexpr std::uint32_t kCardSlot = kUavCount;
constexpr std::uint32_t kCardTable = kMaxCards + 1; /* and the soft copies */
constexpr std::uint32_t kImageSlot = kCardSlot + kCardTable * kConstantSlots;
constexpr std::uint32_t kHeapSize = kImageSlot + kMaxImages;
constexpr std::uint32_t kConstantSize = 1024;
/* An external denoiser is the better one while the view moves; from kRests
 * frames after it stops to kSettled the own picture takes over. */
constexpr std::uint32_t kRests = 12, kSettled = 32;
/* The card of a surface the scene does not have: nothing is it. */
constexpr std::int32_t kNoSurface = 0x7fffffff;
constexpr float kNear = 0.1f; /* NEAR in raytrace.hlsl */

/* The output's size over that of what is traced, for each UpscaleQuality: the
 * steps DLSS and FSR both are made for. */
constexpr float kScales[] = {1.0f, 1.5f, 1.7f, 2.0f, 3.0f};

void check(HRESULT hr, const char *what)
{
    if (FAILED(hr))
        throw std::runtime_error(std::string("Flux Render: ") + what + " failed (0x" +
                                 std::to_string(static_cast<unsigned>(hr)) + ")");
}

struct GpuCard {
    Float3 center;
    float width;
    Float3 right;
    float height;
    Float3 tint; /* brightness included */
    std::uint32_t castsShadow;
    std::uint32_t hasTexture;
    float lightWrap, contactShadow;
    std::uint32_t premultiplied;
    std::int32_t material; /* -1, or the surfaces it is on: raytrace.hlsl */
    Float2 shift;
    std::uint32_t pad;
};

struct FrameConstants {
    Float3 camEye;     float tanHalfFov;
    Float3 camRight;   float aspect;
    Float3 camUp;      float exposure;
    Float3 camForward; std::uint32_t frameIndex;
    Float3 prevEye;     float prevTanHalfFov;
    Float3 prevRight;   std::uint32_t history;
    Float3 prevUp;      std::uint32_t maxHistory;
    Float3 prevForward; std::uint32_t lightCount;
    Float3 environment; std::uint32_t cardCount;
    std::uint32_t width, height, flags;
    float aperture, focus;
    Float2 jitter;
    std::uint32_t stillFrames;
    Float2 prevJitter;
    std::uint32_t outWidth, outHeight;
    std::uint32_t prevWidth, prevHeight;
    Float2 pad0;
    GpuCard cards[kMaxCards];
};
static_assert(sizeof(FrameConstants) <= kConstantSize);

struct GpuMaterial {
    Float3 baseColor; float roughness;
    Float3 emission;  float metallic;
    int baseColorMap, roughnessMap, metallicMap, normalMap;
    int emissionMap, name, pad[2];
};
struct GpuLight {
    Float3 position;  float radius;
    Float3 color;     float intensity;
    Float3 direction; float cosOuter;
    Float3 across;    std::int32_t profile; /* -1, or where its samples start */
    float low, high, pad[2];
};
struct GpuGeometry {
    std::uint32_t firstIndex, material;
};
/* From where a body is to where it was in the frame before: rows. */
struct GpuBody {
    float toPrevious[3][4];
};

Float3 sub(Float3 a, Float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Float3 cross(Float3 a, Float3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Float3 normalize(Float3 v)
{
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0 ? Float3{v.x / l, v.y / l, v.z / l} : Float3{0, 0, -1};
}

Float3 place(const Pose &pose, Float3 p)
{
    const auto at = [&](const float (&r)[4]) { return r[0] * p.x + r[1] * p.y + r[2] * p.z + r[3]; };
    return {at(pose.row[0]), at(pose.row[1]), at(pose.row[2])};
}

bool same(const Pose &a, const Pose &b) { return std::memcmp(&a, &b, sizeof(Pose)) == 0; }
bool same(const std::vector<Pose> &a, const std::vector<Pose> &b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Pose &x, const Pose &y) { return same(x, y); });
}

/* now * was^-1, the other way round: a point that `now` puts somewhere to where
 * `was` put it. A body squeezed flat stays where it is. */
GpuBody to_previous(const Pose &now, const Pose &was)
{
    GpuBody result{};
    const auto &a = now.row;
    double cofactor[3][3], determinant = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            cofactor[i][j] = double(a[(i + 1) % 3][(j + 1) % 3]) * a[(i + 2) % 3][(j + 2) % 3] -
                             double(a[(i + 1) % 3][(j + 2) % 3]) * a[(i + 2) % 3][(j + 1) % 3];
    for (int j = 0; j < 3; ++j)
        determinant += a[0][j] * cofactor[0][j];
    if (std::abs(determinant) < 1e-18 || same(now, was)) {
        std::memcpy(&result, &Pose{}.row, sizeof(result));
        return result;
    }
    for (int i = 0; i < 3; ++i) {
        double moved = was.row[i][3];
        for (int j = 0; j < 3; ++j) {
            double sum = 0;
            for (int k = 0; k < 3; ++k)
                sum += was.row[i][k] * cofactor[j][k] / determinant;
            result.toPrevious[i][j] = float(sum);
            moved -= sum * a[j][3];
        }
        result.toPrevious[i][3] = float(moved);
    }
    return result;
}

GpuMaterial gpu_material(const Material &s, int name)
{
    return {s.baseColor,    s.roughness, s.emission,    s.metallic, s.baseColorMap, s.roughnessMap,
            s.metallicMap, s.normalMap, s.emissionMap, name,       {}};
}

/* `samples`: those of the profiles, each once. */
std::vector<GpuLight> gpu_lights(const std::vector<Light> &lights, std::vector<float> &samples)
{
    std::vector<GpuLight> result;
    std::map<const IesProfile *, std::int32_t> placed;
    for (const Light &s : lights) {
        const float cosOuter = s.coneDegrees >= 180.0f ? -1.0f : std::cos(s.coneDegrees * 0.5f * 3.14159265f / 180.0f);
        GpuLight light{s.position, s.radius, s.color, s.intensity, normalize(s.direction), cosOuter,
                       normalize(s.across), -1, 0, 0, {}};
        if (s.profile) {
            const auto [at, first] = placed.try_emplace(s.profile.get(), static_cast<std::int32_t>(samples.size()));
            if (first)
                samples.insert(samples.end(), s.profile->table.begin(), s.profile->table.end());
            light.profile = at->second;
            light.low = s.profile->low;
            light.high = s.profile->high;
        }
        result.push_back(light);
    }
    return result;
}

ComPtr<ID3D12Resource> make_buffer(ID3D12Device *device, std::uint64_t size, D3D12_HEAP_TYPE heap,
                                   D3D12_RESOURCE_STATES state,
                                   D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
{
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type = heap;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = std::max<std::uint64_t>(size, 256);
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    ComPtr<ID3D12Resource> buffer;
    check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                          IID_PPV_ARGS(&buffer)),
          "create buffer");
    return buffer;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                                  D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

void uav_barrier(ID3D12GraphicsCommandList *list)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    list->ResourceBarrier(1, &barrier);
}

/* The shader's u0..u39. */
constexpr DXGI_FORMAT kHalf = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT kFull = DXGI_FORMAT_R32G32B32A32_FLOAT;
constexpr DXGI_FORMAT kSurface = DXGI_FORMAT_R16G16B16A16_UINT; /* the shader's keepSurface() */
constexpr DXGI_FORMAT kFormats[kUavCount] = {kHalf, kHalf, kHalf, kHalf, kSurface, kSurface, kFull, kFull, kFull, kFull,
                                             kHalf, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf,
                                             kHalf, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf,
                                             DXGI_FORMAT_R11G11B10_FLOAT, kHalf, DXGI_FORMAT_R16G16_FLOAT,
                                             DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16_FLOAT, kHalf,
                                             DXGI_FORMAT_R32G32B32A32_UINT, kHalf, kHalf, kHalf, kHalf, kHalf, kHalf};

/* Written and read within one frame: the noisy samples (u0-u3), the filter's
 * steps (u14-u17) and the resolved picture (u19). */
constexpr bool transient(std::uint32_t i) { return i < 4 || (i >= 14 && i <= 17) || i == kResolved; }
/* Likewise, and only there with an external denoiser. */
constexpr bool guide(std::uint32_t i) { return i >= kGuideSpecular && i <= kReconstructed; }

/* Places inside a pixel that cover it evenly, however many are taken. */
float halton(std::uint32_t index, std::uint32_t base)
{
    float result = 0, part = 1;
    for (; index; index /= base) {
        part /= float(base);
        result += part * float(index % base);
    }
    return result;
}

ComPtr<ID3D12Resource> make_target(ID3D12Device *device, std::uint32_t i, std::uint32_t width, std::uint32_t height)
{
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    const bool quarter = i >= kFirstGlow && i <= kLastGlow;
    desc.Width = quarter ? (width + 3) / 4 : width;
    desc.Height = quarter ? (height + 3) / 4 : height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = kFormats[i];
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> target;
    check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc,
                                          D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&target)),
          "create target");
    return target;
}

} // namespace

/* The shaders, one set of them for each device while anything draws. */
struct Pipelines {
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> tracePso, temporalPso, filterPso, compositePso;
    ComPtr<ID3D12PipelineState> resolvePso, glowDownPso, glowBlurPso, lensPso;
    ComPtr<ID3D12PipelineState> antialiasPso, guidesPso, reconstructedPso, livePso, liveSoftPso;

    static std::shared_ptr<const Pipelines> of(ID3D12Device *device);
};

std::shared_ptr<const Pipelines> Pipelines::of(ID3D12Device *device)
{
    static std::mutex mutex;
    static ID3D12Device *owner = nullptr;
    static std::weak_ptr<const Pipelines> held;
    std::lock_guard lock(mutex);
    if (auto known = held.lock(); known && owner == device)
        return known;
    auto made = std::make_shared<Pipelines>();
    D3D12_DESCRIPTOR_RANGE uavs{D3D12_DESCRIPTOR_RANGE_TYPE_UAV, kUavCount, 0, 0, 0};
    D3D12_DESCRIPTOR_RANGE cardRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kCardTable, 6, 0, 0};
    D3D12_DESCRIPTOR_RANGE imageRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kMaxImages, 0, 1, 0};
    /* 0 frame constants, 1 pass constants, 2-7 buffers t0-t5, 8-10 tables,
     * 11 the bodies t15, 12 the profiles of the lights t16. */
    std::array<D3D12_ROOT_PARAMETER, 13> params{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {1, 0, 5};
    for (std::uint32_t i = 0; i < 6; ++i) {
        params[2 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2 + i].Descriptor = {i, 0};
    }
    const D3D12_DESCRIPTOR_RANGE *ranges[3] = {&uavs, &cardRange, &imageRange};
    for (std::uint32_t i = 0; i < 3; ++i) {
        params[8 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[8 + i].DescriptorTable = {1, ranges[i]};
    }
    params[11].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[11].Descriptor = {15, 0};
    params[12].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[12].Descriptor = {16, 0};
    std::array<D3D12_STATIC_SAMPLER_DESC, 2> samplers{};
    for (std::uint32_t i = 0; i < 2; ++i) {
        const auto mode = i == 0 ? D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[i].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = mode;
        samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[i].ShaderRegister = i;
    }
    D3D12_ROOT_SIGNATURE_DESC desc{static_cast<UINT>(params.size()), params.data(),
                                   static_cast<UINT>(samplers.size()), samplers.data(),
                                   D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> blob, error;
    check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error), "root signature");
    check(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&made->root)),
          "create root signature");

    /* The driver compiles them the first time: all counted from the start. */
    std::vector<std::shared_ptr<ShaderProgress::Ticket>> steps;
    for (int i = 13; i-- > 0;)
        steps.push_back(ShaderProgress::instance().begin("flux-render:" + std::to_string(i)));
    auto pipeline = [&](const void *code, std::size_t size, ComPtr<ID3D12PipelineState> &pso) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = made->root.Get();
        pd.CS = {code, size};
        check(device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso)), "create pipeline");
        if (steps.back())
            steps.back()->finish();
        steps.pop_back();
    };
    pipeline(g_cs_trace, sizeof(g_cs_trace), made->tracePso);
    pipeline(g_cs_temporal, sizeof(g_cs_temporal), made->temporalPso);
    pipeline(g_cs_filter, sizeof(g_cs_filter), made->filterPso);
    pipeline(g_cs_composite, sizeof(g_cs_composite), made->compositePso);
    pipeline(g_cs_resolve, sizeof(g_cs_resolve), made->resolvePso);
    pipeline(g_cs_glow_down, sizeof(g_cs_glow_down), made->glowDownPso);
    pipeline(g_cs_glow_blur, sizeof(g_cs_glow_blur), made->glowBlurPso);
    pipeline(g_cs_lens, sizeof(g_cs_lens), made->lensPso);
    pipeline(g_cs_antialias, sizeof(g_cs_antialias), made->antialiasPso);
    pipeline(g_cs_guides, sizeof(g_cs_guides), made->guidesPso);
    pipeline(g_cs_reconstructed, sizeof(g_cs_reconstructed), made->reconstructedPso);
    pipeline(g_cs_live, sizeof(g_cs_live), made->livePso);
    pipeline(g_cs_live_soft, sizeof(g_cs_live_soft), made->liveSoftPso);
    owner = device;
    held = made;
    return made;
}

/* The pictures a frame only passes through on its way: nothing of them is
 * needed by the next, so every renderer of a scene uses the same ones. */
struct Workspace {
    std::uint32_t width = 0, height = 0;
    std::array<ComPtr<ID3D12Resource>, kUavCount> targets; /* those of transient() and guide() */
};

struct GpuScene::Impl {
    ComPtr<ID3D12Device5> device;
    std::shared_ptr<const Pipelines> pipelines;
    ComPtr<ID3D12Resource> vertexBuffer, indexBuffer, geometryBuffer, materialBuffer, lightBuffer, profileBuffer;
    std::vector<ComPtr<ID3D12Resource>> blas; /* of each body; null: it has no triangles */
    std::vector<std::uint32_t> firstGeometry; /* of each body */
    std::vector<Pose> poses;
    ComPtr<ID3D12Resource> tlas; /* with the bodies there */
    struct Picture {
        ComPtr<ID3D12Resource> texture;
        DXGI_FORMAT format;
        std::uint32_t mips;
        std::wstring file;
    };
    std::vector<Picture> images;
    std::vector<ComPtr<ID3D12Resource>> uploads;
    /* The materials of a name (the first one's index), and by body the box they
     * are in and how long the uv is there (surfaceSize()). */
    struct Surface {
        struct Part {
            int body = 0;
            Float3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
            /* The uv's two directions times themselves (xx yy zz xy xz yz), by
             * uv area; and that. */
            double across[6]{}, down[6]{}, share = 0;
        };
        int name = -1;
        std::vector<Part> parts;

        Part &of(int body)
        {
            for (Part &part : parts)
                if (part.body == body)
                    return part;
            parts.push_back({body});
            return parts.back();
        }
        /* The box around all, with the bodies there; false: nothing in it. */
        bool box(const std::vector<Pose> &poses, Float3 &low, Float3 &high) const
        {
            low = {1e9f, 1e9f, 1e9f};
            high = {-1e9f, -1e9f, -1e9f};
            for (const Part &part : parts)
                for (int corner = 0; corner < 8; ++corner) {
                    const Float3 p = place(poses[std::size_t(part.body)],
                                           {corner & 1 ? part.high.x : part.low.x, corner & 2 ? part.high.y : part.low.y,
                                            corner & 4 ? part.high.z : part.low.z});
                    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
                }
            return !parts.empty();
        }
    };
    std::map<std::string, Surface> surfaces;
    std::vector<Card> cards;
    std::uint32_t lightCount = 0;
    std::vector<GpuMaterial> materials;
    std::vector<GpuLight> lights;
    std::vector<float> profiles; /* the samples of the lights' */
    Float3 environment;
    float exposure = 1.0f;

    std::mutex workspaceMutex;
    std::vector<std::weak_ptr<Workspace>> workspaces;

    bool has(const std::shared_ptr<Workspace> &space)
    {
        std::lock_guard lock(workspaceMutex);
        return space && std::any_of(workspaces.begin(), workspaces.end(),
                                    [&](const auto &weak) { return weak.lock() == space; });
    }

    std::shared_ptr<Workspace> workspace(std::uint32_t width, std::uint32_t height)
    {
        std::lock_guard lock(workspaceMutex);
        std::erase_if(workspaces, [](const auto &w) { return w.expired(); });
        for (const auto &weak : workspaces)
            if (auto held = weak.lock(); held && held->width == width && held->height == height)
                return held;
        auto made = std::make_shared<Workspace>();
        made->width = width;
        made->height = height;
        for (std::uint32_t i = 0; i < kUavCount; ++i)
            if (transient(i))
                made->targets[i] = make_target(device.Get(), i, width, height);
        workspaces.push_back(made);
        return made;
    }

    void addGuides(Workspace &space)
    {
        std::lock_guard lock(workspaceMutex);
        for (std::uint32_t i = 0; i < kUavCount; ++i)
            if (guide(i) && !space.targets[i])
                space.targets[i] = make_target(device.Get(), i, space.width, space.height);
    }

    ComPtr<ID3D12Resource> upload(ID3D12GraphicsCommandList *list, const void *data, std::size_t size)
    {
        ComPtr<ID3D12Resource> staging =
            make_buffer(device.Get(), size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        void *mapped = nullptr;
        check(staging->Map(0, nullptr, &mapped), "map");
        if (size)
            std::memcpy(mapped, data, size);
        staging->Unmap(0, nullptr);
        ComPtr<ID3D12Resource> buffer =
            make_buffer(device.Get(), size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
        list->CopyBufferRegion(buffer.Get(), 0, staging.Get(), 0, std::max<std::size_t>(size, 256));
        const auto barrier = transition(buffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &barrier);
        uploads.push_back(staging);
        return buffer;
    }

    /* Uploads at least 256 bytes so that an empty list is still a buffer. */
    template<typename T> ComPtr<ID3D12Resource> upload(ID3D12GraphicsCommandList *list, std::vector<T> data)
    {
        if (data.size() * sizeof(T) < 256)
            data.resize((256 + sizeof(T) - 1) / sizeof(T));
        return upload(list, data.data(), data.size() * sizeof(T));
    }

    ComPtr<ID3D12Resource> uploadImage(ID3D12GraphicsCommandList *list, const Image &image, std::uint32_t &mips)
    {
        mips = static_cast<std::uint32_t>(image.mips.size()) + 1;
        D3D12_HEAP_PROPERTIES properties{};
        properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = image.width;
        desc.Height = image.height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = static_cast<UINT16>(mips);
        desc.Format = image.srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        ComPtr<ID3D12Resource> texture;
        check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture)),
              "create texture");
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(mips);
        std::vector<UINT> rows(mips);
        std::vector<UINT64> rowBytes(mips);
        UINT64 total = 0;
        device->GetCopyableFootprints(&desc, 0, mips, 0, layouts.data(), rows.data(), rowBytes.data(), &total);
        ComPtr<ID3D12Resource> staging =
            make_buffer(device.Get(), total, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        std::uint8_t *mapped = nullptr;
        check(staging->Map(0, nullptr, reinterpret_cast<void **>(&mapped)), "map");
        for (std::uint32_t i = 0; i < mips; ++i) {
            for (UINT y = 0; y < rows[i]; ++y)
                std::memcpy(mapped + layouts[i].Offset + std::size_t(y) * layouts[i].Footprint.RowPitch,
                            (i ? image.mips[i - 1] : image.rgba).data() + std::size_t(y) * rowBytes[i], rowBytes[i]);
            D3D12_TEXTURE_COPY_LOCATION to{}, from{};
            to.pResource = texture.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.SubresourceIndex = i;
            from.pResource = staging.Get();
            from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            from.PlacedFootprint = layouts[i];
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        staging->Unmap(0, nullptr);
        const auto barrier = transition(texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &barrier);
        uploads.push_back(staging);
        return texture;
    }

    /* All of a scene but its geometry; `from` lends the textures it has. */
    void style(ID3D12GraphicsCommandList *list, const Scene &scene, const Impl *from)
    {
        if (scene.images.size() > kMaxImages)
            throw std::runtime_error("Flux Render: too many textures");
        for (const Material &s : scene.materials) {
            int name = static_cast<int>(materials.size());
            if (!s.name.empty()) {
                Surface &surface = surfaces[s.name];
                if (surface.name < 0)
                    surface.name = name;
                name = surface.name;
            }
            materials.push_back(gpu_material(s, name));
        }
        lights = gpu_lights(scene.lights, profiles);
        lightCount = static_cast<std::uint32_t>(lights.size());
        cards.assign(scene.cards.begin(),
                     scene.cards.begin() + std::min<std::size_t>(scene.cards.size(), kMaxCards));
        environment = scene.environment;
        exposure = scene.exposure;
        materialBuffer = upload(list, materials);
        lightBuffer = upload(list, lights);
        if (!profiles.empty())
            profileBuffer = upload(list, profiles);

        for (const Image &image : scene.images) {
            if (from && !image.file.empty()) {
                const auto known = std::find_if(from->images.begin(), from->images.end(),
                                                [&](const Picture &p) { return p.file == image.file; });
                if (known != from->images.end()) {
                    images.push_back(*known);
                    continue;
                }
            }
            if (image.rgba.empty())
                throw std::runtime_error("Flux Render: a texture is not on the GPU");
            std::uint32_t mips = 1;
            ComPtr<ID3D12Resource> texture = uploadImage(list, image, mips);
            images.push_back({std::move(texture),
                              image.srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, mips,
                              image.file});
        }
    }

    /* What the top level structure is made of, with the bodies there. */
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances(const std::vector<Pose> &at) const
    {
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> descs(at.size());
        for (std::size_t i = 0; i < at.size(); ++i) {
            std::memcpy(descs[i].Transform, at[i].row, sizeof(descs[i].Transform));
            descs[i].InstanceMask = 0xff;
            descs[i].InstanceID = firstGeometry[i]; /* the shader adds the geometry's index */
            descs[i].AccelerationStructure = blas[i] ? blas[i]->GetGPUVirtualAddress() : 0;
        }
        return descs;
    }

    ComPtr<ID3D12Resource> build(ID3D12GraphicsCommandList4 *list,
                                 const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS &inputs)
    {
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
        device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
        ComPtr<ID3D12Resource> scratch =
            make_buffer(device.Get(), info.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        ComPtr<ID3D12Resource> result = make_buffer(
            device.Get(), info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
        desc.Inputs = inputs;
        desc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
        desc.DestAccelerationStructureData = result->GetGPUVirtualAddress();
        list->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
        uav_barrier(list);
        uploads.push_back(scratch);
        return result;
    }
};

/* Values a renderer has of its own, on the GPU in the scene's place. */
struct OwnBuffer {
    std::vector<std::uint8_t> bytes;
    ComPtr<ID3D12Resource> buffer, staging;
    std::uint8_t *mapped = nullptr;
    std::size_t room = 0;
    bool changed = false;

    /* False: they are what they were. */
    template<typename T> bool set(const std::vector<T> &values)
    {
        const std::size_t size = values.size() * sizeof(T);
        if (bytes.size() == size && (!size || std::memcmp(bytes.data(), values.data(), size) == 0))
            return false;
        bytes.resize(size);
        if (size)
            std::memcpy(bytes.data(), values.data(), size);
        return changed = true;
    }
    void forget()
    {
        bytes.clear();
        changed = false;
    }
};

struct Renderer::Impl {
    ComPtr<ID3D12Device5> device;
    ComPtr<ID3D12DescriptorHeap> heap;
    std::uint32_t step = 0;

    ComPtr<ID3D12Resource> constants;
    std::uint8_t *constantsCpu = nullptr;
    std::uint32_t constantSlot = 0;

    std::shared_ptr<GpuScene> scene;
    std::shared_ptr<Workspace> workspace;
    std::uint32_t imageCount = 0;
    std::vector<Card> cards;
    std::array<ComPtr<ID3D12Resource>, kMaxCards> cardTexture;
    std::array<DXGI_FORMAT, kMaxCards> cardFormat{};
    /* The view and the surfaces with a picture that kLive was made for, and the
     * surfaces of the picture so far (the set is lit without their own light). */
    struct LiveView {
        const GpuScene *scene = nullptr;
        Float3 eye, forward;
        float tanHalfFov = 0;
        std::array<std::int32_t, kMaxCards> on{};
        std::uint32_t rays = 0; /* for each reflection */
        bool reflections = true;
    };
    LiveView liveMade{};
    ComPtr<ID3D12Resource> liveSoft;
    std::vector<std::int32_t> liveNames;

    /* The scene as it is now: where its bodies are, its lights and materials.
     * What differs from the scene as loaded is in buffers of our own. */
    std::vector<Pose> poses, drawnPoses; /* the last traced frame's */
    Float3 environment;
    std::uint32_t lightCount = 0;
    bool stirred = false; /* one of them changed since that frame */
    OwnBuffer instances, bodies, lights, profiles, materials;
    bool ownTlas = false, ownLights = false, ownMaterials = false;
    ComPtr<ID3D12Resource> tlas, tlasScratch;
    /* Buffers let go that frames on the GPU may still read. */
    std::vector<std::pair<ComPtr<ID3D12Resource>, int>> old;

    std::uint32_t width = 0, height = 0; /* of the picture and of all textures */
    std::array<ComPtr<ID3D12Resource>, kUavCount> targets;

    FrameConstants previous{};
    Settings lastSettings{};
    int samples = 0;
    std::uint32_t frameIndex = 0;
    std::uint32_t parity = 0;

    /* Who makes the picture of the samples, and how many of those there are. */
    enum class Kind { Own, Rays, Dlss, Fsr };
    struct Choice {
        Kind kind = Kind::Own;
        UpscaleQuality quality = UpscaleQuality::Native;
        bool operator==(const Choice &) const = default;
    };
    /* The external one that draws, and the one being made to take its place:
     * until that is ready the picture stays with what there is. */
    std::unique_ptr<Reconstruction> active, making;
    Choice activeChoice, makingChoice;
    /* Frames still on the GPU may use these. */
    std::vector<std::pair<std::unique_ptr<Reconstruction>, int>> leaving;
    std::array<bool, 4> failed{}; /* of each kind: not tried again */
    Choice drawn;                 /* who drew the last traced frame */
    bool fresh = false;           /* the active one has not drawn yet */
    std::uint32_t rested = 0;     /* frames since the camera moved */
    /* A resting picture is finished at the full size, each frame of it over
     * several: the one under way, and the bands of it that are made. */
    FrameConstants under{};
    std::uint32_t bandsDone = 0;
    bool guides = false;          /* their descriptors are made */
    int missed = 0;               /* frames in a row it did not take */

    Choice wanted(const Settings &settings) const
    {
        const auto works = [this](Kind kind) { return !failed[std::size_t(kind)]; };
        if (!settings.denoise)
            return {};
        const bool scales = settings.upscaler != Upscaler::None;
        const UpscaleQuality quality = scales ? settings.upscaleQuality : UpscaleQuality::Native;
        if (settings.rayReconstruction && works(Kind::Rays))
            return {Kind::Rays, quality};
        if (settings.upscaler == Upscaler::Dlss && works(Kind::Dlss))
            return {Kind::Dlss, quality};
        if (scales && works(Kind::Fsr))
            return {Kind::Fsr, quality};
        return {};
    }

    std::pair<std::uint32_t, std::uint32_t> tracedSize(UpscaleQuality quality) const
    {
        const float scale = kScales[std::size_t(quality)];
        const auto of = [scale](std::uint32_t full) {
            return std::max(1u, static_cast<std::uint32_t>(std::lround(float(full) / scale)));
        };
        return {of(width), of(height)};
    }

    void leave(std::unique_ptr<Reconstruction> &one)
    {
        if (one)
            leaving.emplace_back(std::move(one), int(kConstantSlots) + 5);
    }

    /* Before a frame: starts, drops and awaits them. */
    void chooseReconstruction(const Settings &settings)
    {
        std::erase_if(leaving, [](auto &one) { return --one.second <= 0; });
        if (settings.rayReconstruction != lastSettings.rayReconstruction ||
            settings.upscaler != lastSettings.upscaler)
            failed = {};
        if (missed > 300) { /* it never will */
            failed[std::size_t(activeChoice.kind)] = true;
            missed = 0;
        }
        for (Choice want = wanted(settings);; want = wanted(settings)) {
            if (want == activeChoice) {
                leave(making);
                return;
            }
            if (want.kind == Kind::Own) {
                leave(making);
                leave(active);
                activeChoice = {};
                return;
            }
            if (!making || makingChoice != want) {
                leave(making);
                const auto [w, h] = tracedSize(want.quality);
                const bool rays = want.kind == Kind::Rays;
                making = Reconstruction::start(want.kind == Kind::Fsr ? fsr_api() : dlss_api(),
                                               {device.Get(), rays ? FLUX_RECONSTRUCTION_RAYS : FLUX_RECONSTRUCTION_SCALE,
                                                w, h, width, height},
                                               rays                      ? "ray reconstruction"
                                               : want.kind == Kind::Dlss ? "DLSS"
                                                                         : "FSR");
                makingChoice = want;
            }
            const auto state = making ? making->state() : Reconstruction::State::Failed;
            if (state == Reconstruction::State::Making)
                return;
            if (state == Reconstruction::State::Ready) {
                leave(active);
                active = std::move(making);
                activeChoice = want;
                fresh = true;
                missed = 0;
                return;
            }
            making.reset();
            failed[std::size_t(want.kind)] = true; /* what is next best? */
        }
    }

    void letGo(ComPtr<ID3D12Resource> &gone)
    {
        if (gone)
            old.emplace_back(std::move(gone), int(kConstantSlots) + 1);
        gone.Reset();
    }

    /* Records the copy of what changed. Its buffers are in the COMMON state
     * between render() calls. */
    void bring(ID3D12GraphicsCommandList *list, OwnBuffer &own)
    {
        const std::size_t size = std::max<std::size_t>((own.bytes.size() + 255) / 256 * 256, 256);
        if (size > own.room || !own.buffer) {
            letGo(own.buffer);
            letGo(own.staging);
            own.room = size;
            own.buffer = make_buffer(device.Get(), size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
            own.staging = make_buffer(device.Get(), size * kConstantSlots, D3D12_HEAP_TYPE_UPLOAD,
                                      D3D12_RESOURCE_STATE_GENERIC_READ);
            check(own.staging->Map(0, nullptr, reinterpret_cast<void **>(&own.mapped)), "map");
            own.changed = true;
        }
        if (own.changed) {
            const std::size_t at = own.room * constantSlot;
            if (!own.bytes.empty())
                std::memcpy(own.mapped + at, own.bytes.data(), own.bytes.size());
            auto turn = transition(own.buffer.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            list->ResourceBarrier(1, &turn);
            list->CopyBufferRegion(own.buffer.Get(), 0, own.staging.Get(), at, size);
            turn = transition(own.buffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
            list->ResourceBarrier(1, &turn);
            own.changed = false;
        }
        const auto use = transition(own.buffer.Get(), D3D12_RESOURCE_STATE_COMMON,
                                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &use);
    }
    static void putBack(ID3D12GraphicsCommandList *list, const OwnBuffer &own)
    {
        const auto turn = transition(own.buffer.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                     D3D12_RESOURCE_STATE_COMMON);
        list->ResourceBarrier(1, &turn);
    }

    /* The top level structure with the bodies where they are now. */
    void buildTlas(ID3D12GraphicsCommandList *list)
    {
        const std::vector<D3D12_RAYTRACING_INSTANCE_DESC> descs = scene->m->instances(poses);
        if (!instances.set(descs) && tlas)
            return;
        ComPtr<ID3D12GraphicsCommandList4> list4;
        check(list->QueryInterface(IID_PPV_ARGS(&list4)), "ID3D12GraphicsCommandList4");
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
        desc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        desc.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        desc.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        desc.Inputs.NumDescs = static_cast<UINT>(descs.size());
        if (!tlas) {
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
            device->GetRaytracingAccelerationStructurePrebuildInfo(&desc.Inputs, &info);
            tlasScratch = make_buffer(device.Get(), info.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                                      D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            tlas = make_buffer(device.Get(), info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                               D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        }
        bring(list, instances);
        desc.Inputs.InstanceDescs = instances.buffer->GetGPUVirtualAddress();
        desc.ScratchAccelerationStructureData = tlasScratch->GetGPUVirtualAddress();
        desc.DestAccelerationStructureData = tlas->GetGPUVirtualAddress();
        uav_barrier(list); /* the scratch, and what still traces the one before */
        list4->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
        uav_barrier(list);
        putBack(list, instances);
    }

    /* The scene as it was loaded again. */
    void forgetOwn()
    {
        for (OwnBuffer *own : {&instances, &bodies, &lights, &profiles, &materials})
            own->forget();
        ownTlas = ownLights = ownMaterials = stirred = false;
        letGo(tlas);
        letGo(tlasScratch);
        poses = drawnPoses = scene ? scene->m->poses : std::vector<Pose>{};
        environment = scene ? scene->m->environment : Float3{};
        lightCount = scene ? scene->m->lightCount : 0;
    }

    void makeGuides()
    {
        if (guides)
            return;
        scene->m->addGuides(*workspace);
        for (std::uint32_t i = 0; i < kUavCount; ++i)
            if (guide(i))
                targetUav(i, workspace->targets[i].Get());
        guides = true;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpu(std::uint32_t slot) const
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = heap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += SIZE_T(slot) * step;
        return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(std::uint32_t slot) const
    {
        D3D12_GPU_DESCRIPTOR_HANDLE h = heap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += UINT64(slot) * step;
        return h;
    }

    void targetUav(std::uint32_t i, ID3D12Resource *target)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format = kFormats[i];
        view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        device->CreateUnorderedAccessView(target, nullptr, &view, cpu(i));
    }

    void softUav(std::uint32_t level)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format = kHalf;
        view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipSlice = level;
        view.Texture2DArray.ArraySize = kMaxCards;
        device->CreateUnorderedAccessView(liveSoft.Get(), nullptr, &view, cpu(kLiveSoft + level));
    }

    void softSrv(std::uint32_t slot)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = kHalf;
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Texture2DArray.MipLevels = kSoftLevels;
        desc.Texture2DArray.ArraySize = kMaxCards;
        device->CreateShaderResourceView(liveSoft.Get(), &desc, cpu(slot));
    }

    void makeSoft()
    {
        if (liveSoft)
            return;
        D3D12_HEAP_PROPERTIES properties{};
        properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = desc.Height = kSoftSize;
        desc.DepthOrArraySize = kMaxCards;
        desc.MipLevels = kSoftLevels;
        desc.Format = kHalf;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
                                              IID_PPV_ARGS(&liveSoft)),
              "create soft pictures");
        for (std::uint32_t i = 0; i < kSoftLevels; ++i)
            softUav(i);
    }

    void textureSrv(std::uint32_t slot, ID3D12Resource *texture, DXGI_FORMAT format, std::uint32_t mips)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = format;
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Texture2D.MipLevels = mips;
        device->CreateShaderResourceView(texture, &desc, cpu(slot));
    }

    bool reconstructFrame(ID3D12GraphicsCommandList *list, const FrameConstants &f)
    {
        const auto &space = workspace->targets;
        const std::array<ID3D12Resource *, 7> read = {
            space[kResolved].Get(),    space[kGuideAlbedo].Get(), space[kGuideSpecular].Get(), space[kGuideNormal].Get(),
            space[kGuideMotion].Get(), space[kGuideDepth].Get(), space[kGuideHit].Get()};
        std::array<D3D12_RESOURCE_BARRIER, 7> barriers;
        for (std::size_t i = 0; i < read.size(); ++i)
            barriers[i] = transition(read[i], D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                     D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());

        FluxReconstructionFrame frame{};
        frame.color = read[0];
        frame.diffuseAlbedo = read[1];
        frame.specularAlbedo = read[2];
        frame.normalRoughness = read[3];
        frame.motion = read[4];
        frame.depth = read[5];
        frame.hitDistance = read[6];
        frame.output = space[kReconstructed].Get();
        frame.jitterX = f.jitter.x - 0.5f;
        frame.jitterY = f.jitter.y - 0.5f;
        /* Right-handed: the view looks along -Z. */
        const auto dot = [](Float3 a, Float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        const Float3 back = {-f.camForward.x, -f.camForward.y, -f.camForward.z};
        const Float3 axes[3] = {f.camRight, f.camUp, back};
        for (int i = 0; i < 3; ++i) {
            frame.worldToView[0 + i] = axes[i].x;
            frame.worldToView[4 + i] = axes[i].y;
            frame.worldToView[8 + i] = axes[i].z;
            frame.worldToView[12 + i] = -dot(axes[i], f.camEye);
        }
        frame.worldToView[15] = 1;
        constexpr float nearZ = 0.01f, farZ = 1000.0f;
        frame.viewToClip[0] = 1 / (f.tanHalfFov * f.aspect);
        frame.viewToClip[5] = 1 / f.tanHalfFov;
        frame.viewToClip[10] = farZ / (nearZ - farZ);
        frame.viewToClip[11] = -1;
        frame.viewToClip[14] = nearZ * farZ / (nearZ - farZ);
        frame.verticalFov = 2 * std::atan(f.tanHalfFov);
        frame.nearPlane = kNear;
        frame.reset = !f.history || fresh;
        const bool done = active->evaluate(list, frame);
        fresh = fresh && !done;
        missed = done ? 0 : missed + 1;

        for (D3D12_RESOURCE_BARRIER &b : barriers)
            std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        uav_barrier(list);
        return done;
    }
};

bool Renderer::supported(ID3D12Device *device)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
    return device &&
           SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options))) &&
           options.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 &&
           SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) &&
           model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
}

Renderer::Renderer(ID3D12Device *device) : m(std::make_unique<Impl>())
{
    if (!supported(device))
        throw std::runtime_error("Flux Render: the graphics card cannot ray trace (DXR 1.1)");
    check(device->QueryInterface(IID_PPV_ARGS(&m->device)), "ID3D12Device5");

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kHeapSize,
                                        D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    check(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m->heap)), "descriptor heap");
    m->step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (std::uint32_t i = 0; i < kMaxCards; ++i)
        for (std::uint32_t slot = 0; slot < kConstantSlots; ++slot)
            m->textureSrv(kCardSlot + slot * kCardTable + i, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    for (std::uint32_t slot = 0; slot < kConstantSlots; ++slot)
        m->softSrv(kCardSlot + slot * kCardTable + kMaxCards);
    for (std::uint32_t i = 0; i < kSoftLevels; ++i)
        m->softUav(i);
    for (std::uint32_t i = 0; i < kMaxImages; ++i)
        m->textureSrv(kImageSlot + i, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM, 1);

    m->constants = make_buffer(device, 2 * kConstantSlots * kConstantSize, D3D12_HEAP_TYPE_UPLOAD,
                               D3D12_RESOURCE_STATE_GENERIC_READ);
    check(m->constants->Map(0, nullptr, reinterpret_cast<void **>(&m->constantsCpu)), "map constants");
}

Renderer::~Renderer() = default;

GpuScene::GpuScene() : m(std::make_unique<Impl>()) {}
GpuScene::~GpuScene() = default;

std::shared_ptr<GpuScene> GpuScene::build(ID3D12Device *device, ID3D12GraphicsCommandList *list, const Scene &scene)
{
    std::shared_ptr<GpuScene> result(new GpuScene());
    GpuScene::Impl *m = result->m.get();
    check(device->QueryInterface(IID_PPV_ARGS(&m->device)), "ID3D12Device5");
    m->pipelines = Pipelines::of(device);
    ComPtr<ID3D12GraphicsCommandList4> list4;
    check(list->QueryInterface(IID_PPV_ARGS(&list4)), "ID3D12GraphicsCommandList4");

    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<GpuGeometry> geometries;
    std::vector<std::uint32_t> counts; /* of indices, per geometry */
    m->poses = scene.bodies.empty() ? std::vector<Pose>(1) : scene.bodies;
    m->firstGeometry.assign(m->poses.size() + 1, 0);
    /* The meshes of a body stand together. */
    std::vector<const Mesh *> meshes;
    for (std::size_t body = 0; body < m->poses.size(); ++body) {
        m->firstGeometry[body] = static_cast<std::uint32_t>(meshes.size());
        for (const Mesh &mesh : scene.meshes)
            if (mesh.body == int(body) && !mesh.indices.empty())
                meshes.push_back(&mesh);
    }
    m->firstGeometry.back() = static_cast<std::uint32_t>(meshes.size());
    for (const Mesh *each : meshes) {
        const Mesh &mesh = *each;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        geometries.push_back({static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(mesh.material)});
        counts.push_back(static_cast<std::uint32_t>(mesh.indices.size()));
        vertices.insert(vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
        for (std::uint32_t index : mesh.indices)
            indices.push_back(base + index);
        if (mesh.material >= 0 && mesh.material < int(scene.materials.size())) {
            GpuScene::Impl::Surface::Part &box =
                m->surfaces[scene.materials[std::size_t(mesh.material)].name].of(mesh.body);
            for (const Vertex &v : mesh.vertices) {
                box.low = {std::min(box.low.x, v.position.x), std::min(box.low.y, v.position.y),
                           std::min(box.low.z, v.position.z)};
                box.high = {std::max(box.high.x, v.position.x), std::max(box.high.y, v.position.y),
                            std::max(box.high.z, v.position.z)};
            }
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const Vertex &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]],
                             &c = mesh.vertices[mesh.indices[i + 2]];
                const float u1 = b.uv.x - a.uv.x, v1 = b.uv.y - a.uv.y, u2 = c.uv.x - a.uv.x, v2 = c.uv.y - a.uv.y;
                const float area = u1 * v2 - u2 * v1;
                if (std::abs(area) < 1e-12f)
                    continue;
                const Float3 e1 = sub(b.position, a.position), e2 = sub(c.position, a.position);
                const double share = std::abs(area);
                const auto add = [area, share](double (&sum)[6], Float3 p, Float3 q, float s, float t) {
                    const Float3 d{(p.x * s - q.x * t) / area, (p.y * s - q.y * t) / area, (p.z * s - q.z * t) / area};
                    const float squares[6] = {d.x * d.x, d.y * d.y, d.z * d.z, d.x * d.y, d.x * d.z, d.y * d.z};
                    for (int k = 0; k < 6; ++k)
                        sum[k] += share * squares[k];
                };
                add(box.across, e1, e2, v2, v1);
                add(box.down, e2, e1, u1, u2);
                box.share += share;
            }
        }
    }
    if (geometries.empty())
        throw std::runtime_error("Flux Render: the scene has no triangles");

    m->vertexBuffer = m->upload(list, vertices);
    m->indexBuffer = m->upload(list, indices);
    m->geometryBuffer = m->upload(list, geometries);
    m->style(list, scene, nullptr);

    /* A bottom level structure for each body, a geometry per mesh: the shader
     * finds the material by InstanceID() + CommittedGeometryIndex(). Indices are
     * into the one vertex buffer. */
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> descs(geometries.size());
    for (std::size_t i = 0; i < geometries.size(); ++i) {
        D3D12_RAYTRACING_GEOMETRY_DESC &d = descs[i];
        d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        d.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        d.Triangles.VertexBuffer = {m->vertexBuffer->GetGPUVirtualAddress(), sizeof(Vertex)};
        d.Triangles.VertexCount = static_cast<UINT>(vertices.size());
        d.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        d.Triangles.IndexBuffer =
            m->indexBuffer->GetGPUVirtualAddress() + std::uint64_t(geometries[i].firstIndex) * 4;
        d.Triangles.IndexCount = counts[i];
        d.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
    }
    m->blas.resize(m->poses.size());
    for (std::size_t body = 0; body < m->poses.size(); ++body) {
        const std::uint32_t first = m->firstGeometry[body], end = m->firstGeometry[body + 1];
        if (first == end)
            continue;
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS bottom{};
        bottom.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        bottom.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        bottom.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        bottom.NumDescs = end - first;
        bottom.pGeometryDescs = descs.data() + first;
        m->blas[body] = m->build(list4.Get(), bottom);
    }

    const std::vector<D3D12_RAYTRACING_INSTANCE_DESC> bodies = m->instances(m->poses);
    const std::size_t instancesSize = bodies.size() * sizeof(bodies[0]);
    ComPtr<ID3D12Resource> instances =
        make_buffer(m->device.Get(), instancesSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void *mapped = nullptr;
    check(instances->Map(0, nullptr, &mapped), "map");
    std::memcpy(mapped, bodies.data(), instancesSize);
    instances->Unmap(0, nullptr);
    m->uploads.push_back(instances);
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS top{};
    top.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    top.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    top.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    top.NumDescs = static_cast<UINT>(m->poses.size());
    top.InstanceDescs = instances->GetGPUVirtualAddress();
    m->tlas = m->build(list4.Get(), top);
    return result;
}

std::shared_ptr<GpuScene> GpuScene::restyle(ID3D12Device *device, ID3D12GraphicsCommandList *list,
                                            const GpuScene &from, const Scene &scene)
{
    if (scene.materials.size() != from.m->materials.size())
        throw std::runtime_error("Flux Render: other materials than the geometry has");
    std::shared_ptr<GpuScene> result(new GpuScene());
    GpuScene::Impl *m = result->m.get();
    check(device->QueryInterface(IID_PPV_ARGS(&m->device)), "ID3D12Device5");
    m->pipelines = from.m->pipelines;
    m->vertexBuffer = from.m->vertexBuffer;
    m->indexBuffer = from.m->indexBuffer;
    m->geometryBuffer = from.m->geometryBuffer;
    m->blas = from.m->blas;
    m->firstGeometry = from.m->firstGeometry;
    m->poses = from.m->poses;
    m->tlas = from.m->tlas;
    m->surfaces = from.m->surfaces;
    for (auto &[name, surface] : m->surfaces)
        surface.name = -1; /* style() numbers them again */
    {
        std::lock_guard lock(from.m->workspaceMutex);
        m->workspaces = from.m->workspaces;
    }
    m->style(list, scene, from.m.get());
    return result;
}

std::set<std::wstring> GpuScene::files() const
{
    std::set<std::wstring> names;
    for (const Impl::Picture &picture : m->images)
        if (!picture.file.empty())
            names.insert(picture.file);
    return names;
}

Float2 GpuScene::surfaceSize(const std::string &name, const std::vector<Pose> &poses) const
{
    const auto found = m->surfaces.find(name);
    if (name.empty() || found == m->surfaces.end())
        return {0, 0};
    double across = 0, down = 0, share = 0;
    for (const Impl::Surface::Part &part : found->second.parts) {
        const Pose &pose = (poses.size() == m->poses.size() ? poses : m->poses)[std::size_t(part.body)];
        const auto squared = [&pose](const double (&d)[6]) {
            double sum = 0;
            for (const auto &r : pose.row)
                sum += r[0] * r[0] * d[0] + r[1] * r[1] * d[1] + r[2] * r[2] * d[2] +
                       2 * (r[0] * r[1] * d[3] + r[0] * r[2] * d[4] + r[1] * r[2] * d[5]);
            return std::max(sum, 0.0);
        };
        across += squared(part.across);
        down += squared(part.down);
        share += part.share;
    }
    return share > 0 ? Float2{float(std::sqrt(across / share)), float(std::sqrt(down / share))} : Float2{0, 0};
}

std::size_t GpuScene::bodies() const { return m->poses.size(); }

void GpuScene::releaseUploads() { m->uploads.clear(); }

void Renderer::setScene(std::shared_ptr<GpuScene> scene)
{
    m->scene = std::move(scene);
    const std::vector<GpuScene::Impl::Picture> none;
    const auto &images = m->scene ? m->scene->m->images : none;
    for (std::uint32_t i = 0; i < kMaxImages; ++i) {
        if (i < images.size())
            m->textureSrv(kImageSlot + i, images[i].texture.Get(), images[i].format, images[i].mips);
        else if (i < m->imageCount)
            m->textureSrv(kImageSlot + i, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    }
    m->imageCount = static_cast<std::uint32_t>(images.size());
    if (m->scene)
        m->cards = m->scene->m->cards;
    /* A restyled scene goes on in the same passing pictures. */
    if (!m->scene || !m->scene->m->has(m->workspace))
        m->workspace.reset();
    m->liveMade = {};
    m->forgetOwn();
    attachWorkspace();
    invalidate();
}

void Renderer::setScene(ID3D12GraphicsCommandList *list, const Scene &scene)
{
    setScene(GpuScene::build(m->device.Get(), list, scene));
}

/* The passing pictures, once both the scene and the size are known. */
void Renderer::attachWorkspace()
{
    if (!m->scene || !m->width ||
        (m->workspace && m->workspace->width == m->width && m->workspace->height == m->height))
        return;
    m->workspace = m->scene->m->workspace(m->width, m->height);
    for (std::uint32_t i = 0; i < kUavCount; ++i)
        if (transient(i) || guide(i)) /* a guide: nothing there yet */
            m->targetUav(i, transient(i) ? m->workspace->targets[i].Get() : nullptr);
    m->guides = false;
}

const std::shared_ptr<GpuScene> &Renderer::scene() const { return m->scene; }

void Renderer::releaseUploads()
{
    if (m->scene)
        m->scene->releaseUploads();
}

void Renderer::resize(std::uint32_t width, std::uint32_t height)
{
    if (width == m->width && height == m->height)
        return;
    m->width = width;
    m->height = height;
    for (std::uint32_t i = 0; i < kUavCount; ++i) {
        if (transient(i) || guide(i))
            continue;
        m->targets[i].Reset();
        if (i >= kLiveSoft)
            break;
        if (i == kLive) { /* made with the first picture on a surface */
            m->targetUav(i, nullptr);
            continue;
        }
        m->targets[i] = make_target(m->device.Get(), i, width, height);
        m->targetUav(i, m->targets[i].Get());
    }
    /* Each is of one size. */
    m->active.reset();
    m->making.reset();
    m->leaving.clear();
    m->activeChoice = m->drawn = {};
    m->failed = {};
    m->missed = 0;
    m->liveMade = {};
    attachWorkspace();
    invalidate();
}

void Renderer::setCardTexture(std::uint32_t index, ID3D12Resource *texture, DXGI_FORMAT format)
{
    if (index >= kMaxCards)
        return;
    m->cardTexture[index] = texture;
    m->cardFormat[index] = format;
}

void Renderer::setCards(const std::vector<Card> &cards)
{
    m->cards.assign(cards.begin(), cards.begin() + std::min<std::size_t>(cards.size(), kMaxCards));
}

void Renderer::setPoses(const std::vector<Pose> &poses)
{
    if (!m->scene || poses.size() != m->poses.size() || same(poses, m->poses))
        return;
    m->poses = poses;
    m->ownTlas = true;
    m->stirred = true;
}

void Renderer::setLights(const std::vector<Light> &lights, Float3 environment)
{
    if (!m->scene)
        return;
    std::vector<float> samples;
    const std::vector<GpuLight> made = gpu_lights(lights, samples);
    const std::vector<GpuLight> &loaded = m->scene->m->lights;
    if (std::memcmp(&environment, &m->environment, sizeof(Float3)) != 0) {
        m->environment = environment;
        m->stirred = true;
    }
    if (!m->ownLights && made.size() == loaded.size() && samples == m->scene->m->profiles &&
        (made.empty() || std::memcmp(made.data(), loaded.data(), made.size() * sizeof(GpuLight)) == 0))
        return;
    m->stirred = m->lights.set(made) || m->stirred;
    m->stirred = m->profiles.set(samples) || m->stirred;
    m->ownLights = true;
    m->lightCount = static_cast<std::uint32_t>(made.size());
}

bool Renderer::setMaterials(const Scene &scene)
{
    if (!m->scene || scene.materials.size() != m->scene->m->materials.size())
        return false;
    const GpuScene::Impl &there = *m->scene->m;
    const std::vector<GpuMaterial> &loaded = there.materials;
    const auto alike = [&](int map, int known) {
        return map < 0 ? known < 0
                       : known >= 0 && !scene.images[std::size_t(map)].file.empty() &&
                             scene.images[std::size_t(map)].file == there.images[std::size_t(known)].file;
    };
    std::vector<GpuMaterial> made;
    for (std::size_t i = 0; i < scene.materials.size(); ++i) {
        const Material &s = scene.materials[i];
        const GpuMaterial &was = loaded[i];
        const auto named = there.surfaces.find(s.name);
        if ((s.name.empty() ? int(i) : named == there.surfaces.end() ? -1 : named->second.name) != was.name ||
            !alike(s.baseColorMap, was.baseColorMap) || !alike(s.roughnessMap, was.roughnessMap) ||
            !alike(s.metallicMap, was.metallicMap) || !alike(s.normalMap, was.normalMap) ||
            !alike(s.emissionMap, was.emissionMap))
            return false;
        made.push_back(gpu_material(s, was.name));
        /* Its maps are where the loaded one has them. */
        std::memcpy(&made[i].baseColorMap, &was.baseColorMap, 5 * sizeof(int));
    }
    if (!m->ownMaterials && (made.empty() || std::memcmp(made.data(), loaded.data(), made.size() * sizeof(GpuMaterial)) == 0))
        return true;
    m->stirred = m->materials.set(made) || m->stirred;
    m->ownMaterials = true;
    return true;
}

bool Renderer::changing() const { return m->stirred; }

void Renderer::invalidate() { m->samples = 0; }
int Renderer::samples() const { return m->samples; }
bool Renderer::converged(const Settings &settings) const
{
    /* One about to be ready, or just given up, draws the picture anew. */
    return m->samples >= settings.targetSamples && !m->stirred && m->drawn == m->wanted(settings);
}
bool Renderer::ready(const Settings &settings) const { return m->samples > 0 && m->drawn == m->wanted(settings); }
bool Renderer::reconstructing() const { return m->drawn.kind == Impl::Kind::Rays; }
Upscaler Renderer::upscaling() const
{
    return m->drawn.kind == Impl::Kind::Dlss  ? Upscaler::Dlss
           : m->drawn.kind == Impl::Kind::Fsr ? Upscaler::Fsr
                                              : Upscaler::None;
}
std::uint32_t Renderer::renderWidth() const { return m->tracedSize(m->drawn.quality).first; }
std::uint32_t Renderer::renderHeight() const { return m->tracedSize(m->drawn.quality).second; }
ID3D12Resource *Renderer::output() const { return m->targets[kOutput].Get(); }

void Renderer::render(ID3D12GraphicsCommandList *list, const Camera &camera, const Settings &settings)
{
    if (!m->scene || !m->workspace || !m->width)
        return;
    const GpuScene::Impl &scene = *m->scene->m;
    const Pipelines &shaders = *scene.pipelines;

    FrameConstants f{};
    f.camEye = camera.eye;
    f.camForward = normalize(sub(camera.target, camera.eye));
    f.camRight = normalize(cross(f.camForward, {0, 1, 0}));
    f.camUp = cross(f.camRight, f.camForward);
    f.tanHalfFov = std::tan(camera.verticalFovDegrees * 3.14159265f / 360.0f);
    f.aspect = float(m->width) / float(m->height);
    f.exposure = scene.exposure;
    f.aperture = camera.aperture;
    const Float3 ahead = sub(camera.target, camera.eye);
    f.focus = camera.focusDistance > 0 ? camera.focusDistance
                                       : std::sqrt(ahead.x * ahead.x + ahead.y * ahead.y + ahead.z * ahead.z);
    f.environment = m->environment;
    f.lightCount = m->lightCount;
    f.outWidth = m->width;
    f.outHeight = m->height;
    f.flags = (settings.globalIllumination ? 1u : 0u) | (settings.reflections ? 2u : 0u) |
              (settings.encodeSrgb ? 4u : 0u) | (settings.transparentMisses ? 8u : 0u);
    f.cardCount = static_cast<std::uint32_t>(m->cards.size());
    Impl::LiveView view;
    view.scene = m->scene.get();
    view.on.fill(-1);
    std::vector<std::int32_t> liveNames;
    for (std::size_t i = 0; i < m->cards.size(); ++i) {
        const Card &card = m->cards[i];
        const float a = card.yawDegrees * 3.14159265f / 180.0f;
        f.cards[i] = {card.center, card.width, {std::cos(a), 0, -std::sin(a)}, card.height,
                      {card.tint.x * card.brightness, card.tint.y * card.brightness, card.tint.z * card.brightness},
                      card.castsShadow ? 1u : 0u, m->cardTexture[i] ? 1u : 0u, card.lightWrap,
                      card.contactShadow, card.premultiplied ? 1u : 0u, -1, {}, 0};
        GpuCard &made = f.cards[i];
        if (!card.surface.empty()) {
            const auto found = scene.surfaces.find(card.surface);
            Float3 low, high;
            const bool there = found != scene.surfaces.end() && found->second.name >= 0 &&
                               found->second.box(m->poses, low, high);
            made.material = there ? found->second.name : std::int32_t(kNoSurface);
            made.castsShadow = 0;
            made.lightWrap = made.contactShadow = 0;
            made.width = card.span.x;
            made.height = card.span.y;
            made.shift = card.shift;
            if (there) {
                made.center = {(low.x + high.x) / 2, (low.y + high.y) / 2, (low.z + high.z) / 2};
                made.right = {(high.x - low.x) / 2, (high.y - low.y) / 2, (high.z - low.z) / 2};
                f.flags |= 64u;
                view.on[i] = made.material;
                liveNames.push_back(made.material);
            }
        }
        if (made.castsShadow)
            f.flags |= 128u;
    }
    std::sort(liveNames.begin(), liveNames.end());
    if (liveNames != m->liveNames) { /* others give the set their own light */
        m->liveNames = std::move(liveNames);
        m->samples = 0;
    }
    if ((f.flags & 64u) && !m->targets[kLive]) {
        m->targets[kLive] = make_target(m->device.Get(), kLive, m->width, m->height);
        m->targetUav(kLive, m->targets[kLive].Get());
        m->makeSoft();
    }

    const FrameConstants live = f;

    if (settings.globalIllumination != m->lastSettings.globalIllumination ||
        settings.reflections != m->lastSettings.reflections)
        m->samples = 0;
    m->chooseReconstruction(settings);
    if (m->active)
        m->makeGuides();
    m->lastSettings = settings;
    const Impl::Choice choice = m->activeChoice;
    const bool rays = choice.kind == Impl::Kind::Rays, external = choice.kind != Impl::Kind::Own;
    const bool changed = choice != m->drawn;
    if (changed)
        m->samples = std::min(m->samples, settings.movingHistory); /* goes on from what is there */

    const bool sameView = m->samples > 0 && !changed && !m->stirred &&
                          std::memcmp(&f.camEye, &m->previous.camEye, sizeof(Float3)) == 0 &&
                          std::memcmp(&f.camForward, &m->previous.camForward, sizeof(Float3)) == 0 &&
                          f.tanHalfFov == m->previous.tanHalfFov && f.aperture == m->previous.aperture &&
                          f.focus == m->previous.focus;
    m->rested = sameView ? m->rested + 1 : 0;
    std::tie(f.width, f.height) = m->tracedSize(choice.quality);
    const float area = float(m->width) * float(m->height) / (float(f.width) * float(f.height));
    /* A picture that rests is finished at the full size by the own means. Each
     * of its frames is spread over as many as an upscaled one is smaller, so
     * that it takes no more of the GPU than the camera's move did. */
    const bool finishes = external && (!rays || area > 1) && m->rested >= kRests;
    const std::uint32_t bands = finishes ? static_cast<std::uint32_t>(std::ceil(area - 0.01f)) : 1;
    if (!finishes)
        m->bandsDone = 0;
    if (finishes) {
        f.width = m->width;
        f.height = m->height;
    } else {
        f.flags |= (rays ? 16u : 0u) | (external && (!rays || area > 1) ? 32u : 0u);
    }
    const bool still = sameView && f.width == m->previous.width && f.height == m->previous.height;
    if (!still && m->samples > 0)
        m->samples = std::min(m->samples, settings.movingHistory);
    /* Finished: only the composite, so that the cards stay live. */
    const bool traceFrame = !still || m->samples < settings.targetSamples;

    f.history = m->samples > 0 ? 1 : 0;
    f.maxHistory = static_cast<std::uint32_t>(still ? settings.targetSamples : settings.movingHistory);
    f.prevEye = m->previous.camEye;
    f.prevRight = m->previous.camRight;
    f.prevUp = m->previous.camUp;
    f.prevForward = m->previous.camForward;
    f.prevTanHalfFov = m->previous.tanHalfFov;
    f.prevJitter = m->previous.jitter;
    f.prevWidth = m->previous.width ? m->previous.width : f.width;
    f.prevHeight = m->previous.height ? m->previous.height : f.height;
    f.stillFrames = still ? m->previous.stillFrames + 1 : 0;
    f.frameIndex = m->frameIndex;
    f.jitter = f.history ? Float2{halton(f.frameIndex % 1024 + 1, 2), halton(f.frameIndex % 1024 + 1, 3)}
                         : Float2{0.5f, 0.5f};
    std::erase_if(m->old, [](auto &one) { return --one.second <= 0; });
    if (m->stirred) {
        m->liveMade = {};
        std::vector<GpuBody> moves;
        if (f.history && !same(m->poses, m->drawnPoses)) {
            f.flags |= 256u;
            for (std::size_t i = 0; i < m->poses.size(); ++i)
                moves.push_back(to_previous(m->poses[i], m->drawnPoses[i]));
            m->bodies.set(moves);
        }
        f.flags |= 512u;
    }
    if (traceFrame && m->bandsDone)
        f = m->under;
    m->under = f;
    /* Once the last band is made: that is the picture. */
    const bool completes = traceFrame && m->bandsDone + 1 >= bands;
    if (completes || !traceFrame)
        ++m->frameIndex;
    /* What the composite goes by: the last picture made, and the cards now. */
    FrameConstants shown = completes ? f : m->previous;
    constexpr std::uint32_t kLiveFlags = 4u | 8u | 64u | 128u;
    shown.flags = (shown.flags & ~kLiveFlags) | (live.flags & kLiveFlags);
    shown.exposure = live.exposure;
    shown.cardCount = live.cardCount;
    std::memcpy(shown.cards, live.cards, sizeof(shown.cards));

    m->constantSlot = (m->constantSlot + 1) % kConstantSlots;
    std::memcpy(m->constantsCpu + 2 * m->constantSlot * kConstantSize, &f, sizeof(f));
    std::memcpy(m->constantsCpu + (2 * m->constantSlot + 1) * kConstantSize, &shown, sizeof(shown));
    const D3D12_GPU_VIRTUAL_ADDRESS constants =
        m->constants->GetGPUVirtualAddress() + 2 * m->constantSlot * kConstantSize;

    const std::uint32_t cardTable = kCardSlot + m->constantSlot * kCardTable;
    for (std::uint32_t i = 0; i < kMaxCards; ++i)
        m->textureSrv(cardTable + i, m->cardTexture[i].Get(),
                      m->cardTexture[i] ? m->cardFormat[i] : DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    m->softSrv(cardTable + kMaxCards);
    const bool moves = (f.flags & 256u) != 0;
    std::vector<const OwnBuffer *> inUse;
    const auto ours = [&](OwnBuffer &buffer) {
        m->bring(list, buffer);
        inUse.push_back(&buffer);
        return buffer.buffer->GetGPUVirtualAddress();
    };
    if (m->ownTlas)
        m->buildTlas(list);
    const D3D12_GPU_VIRTUAL_ADDRESS buffers[6] = {
        (m->ownTlas ? m->tlas : scene.tlas)->GetGPUVirtualAddress(),
        scene.vertexBuffer->GetGPUVirtualAddress(),
        scene.indexBuffer->GetGPUVirtualAddress(),
        scene.geometryBuffer->GetGPUVirtualAddress(),
        m->ownMaterials ? ours(m->materials) : scene.materialBuffer->GetGPUVirtualAddress(),
        m->ownLights ? ours(m->lights) : scene.lightBuffer->GetGPUVirtualAddress()};
    /* Read only while bodies move; bound to something always. */
    const D3D12_GPU_VIRTUAL_ADDRESS bodies = moves ? ours(m->bodies) : buffers[3];
    /* Read only by a light with a profile. */
    const D3D12_GPU_VIRTUAL_ADDRESS profiles =
        m->ownLights ? (m->profiles.bytes.empty() ? buffers[3] : ours(m->profiles))
                     : (scene.profileBuffer ? scene.profileBuffer->GetGPUVirtualAddress() : buffers[3]);
    /* An external denoiser binds its own. */
    const auto bind = [&] {
        ID3D12DescriptorHeap *heaps[] = {m->heap.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(shaders.root.Get());
        list->SetComputeRootConstantBufferView(0, constants);
        for (std::uint32_t i = 0; i < 6; ++i)
            list->SetComputeRootShaderResourceView(2 + i, buffers[i]);
        list->SetComputeRootShaderResourceView(11, bodies);
        list->SetComputeRootShaderResourceView(12, profiles);
        list->SetComputeRootDescriptorTable(8, m->gpu(0));
        list->SetComputeRootDescriptorTable(9, m->gpu(cardTable));
        list->SetComputeRootDescriptorTable(10, m->gpu(kImageSlot));
    };
    bind();

    std::uint32_t parity = m->parity; /* what is written, of the pairs */
    const std::uint32_t bandRows = ((f.height + 7) / 8 + bands - 1) / bands * 8;
    const std::uint32_t bandTop = m->bandsDone * bandRows;
    /* `margin`: rows beyond the band that a later step looks at. */
    auto dispatch = [&](ID3D12PipelineState *pso, std::uint32_t stepSize, std::uint32_t from, std::uint32_t to,
                        std::uint32_t margin = 0) {
        const bool traced = pso == shaders.tracePso.Get() || pso == shaders.temporalPso.Get() ||
                            pso == shaders.filterPso.Get() || pso == shaders.resolvePso.Get() ||
                            pso == shaders.guidesPso.Get();
        const std::uint32_t w = traced ? f.width : f.outWidth, h = traced ? f.height : f.outHeight;
        std::uint32_t top = 0, bottom = h;
        if (bands > 1 && (traced || pso == shaders.antialiasPso.Get())) {
            margin = (margin + 7) / 8 * 8;
            top = std::min(h, bandTop > margin ? bandTop - margin : 0);
            bottom = std::min(h, bandTop + bandRows + margin);
        }
        const std::uint32_t pass[5] = {parity, stepSize, from, to, top};
        list->SetPipelineState(pso);
        list->SetComputeRoot32BitConstants(1, 5, pass, 0);
        const std::uint32_t part = pso == shaders.glowDownPso.Get() || pso == shaders.glowBlurPso.Get() ? 32 : 8;
        /* The filter's groups take every stepSize-th pixel, and so many of them
         * share a square of the picture. */
        const std::uint32_t apart = pso == shaders.filterPso.Get() ? stepSize : 1;
        const auto groups = [&](std::uint32_t pixels) { return (pixels + part * apart - 1) / (part * apart) * apart; };
        if (bottom > top)
            list->Dispatch(groups(w), groups(bottom - top), 1);
        uav_barrier(list);
    };

    if (traceFrame) {
        parity ^= 1;
        const int samples = f.history ? std::min(m->samples + 1, settings.targetSamples) : 1;
        /* A long history needs little filtering. */
        const std::uint32_t widest = samples < settings.targetSamples / 2 ? 8 : 4;
        const std::uint32_t reach = settings.denoise ? 2 * widest : 1; /* of all the filter's steps, and one */
        dispatch(shaders.tracePso.Get(), 0, 0, 0, reach + 3);
        dispatch(shaders.temporalPso.Get(), 0, 0, 0, reach + 2);
        const bool asked = external && !finishes && f.stillFrames < kSettled;
        bool done = false; /* the external one drew this frame */
        const auto reconstruct = [&] {
            dispatch(shaders.guidesPso.Get(), rays ? 0 : 1, 0, 0);
            done = m->reconstructFrame(list, f);
            bind();
        };
        const auto own = [&] { /* the light without its noise */
            std::uint32_t filtered = 0; /* where the last filter pass wrote */
            if (settings.denoise) {
                std::uint32_t from = 0, to = 1;
                for (std::uint32_t stepSize = 1; stepSize <= widest; stepSize *= 2) {
                    dispatch(shaders.filterPso.Get(), stepSize, from, to, reach - 2 * stepSize + 1);
                    from = to;
                    to = 3 - to;
                }
                filtered = from;
            }
            dispatch(shaders.resolvePso.Get(), 0, 0, filtered, 1);
        };
        /* Ray Reconstruction takes the samples as they are; an upscaler what
         * the own denoiser made of them. */
        if (asked && rays)
            reconstruct();
        const bool both = done && f.stillFrames >= kRests;
        if (!done || both)
            own();
        if (asked && !rays)
            reconstruct();
        if (done)
            dispatch(shaders.reconstructedPso.Get(), both ? 1 : 0, 0, 0);
        else
            dispatch(shaders.antialiasPso.Get(), 0, 0, 0);
        if (completes) {
            dispatch(shaders.glowDownPso.Get(), 0, 0, 0);
            dispatch(shaders.glowBlurPso.Get(), 0, 0, 1); /* narrow */
            dispatch(shaders.glowBlurPso.Get(), 1, 1, 2);
            dispatch(shaders.glowBlurPso.Get(), 0, 2, 1); /* wide */
            dispatch(shaders.glowBlurPso.Get(), 1, 1, 3);
            dispatch(shaders.lensPso.Get(), 0, 0, 0);
            m->previous = f;
            m->drawnPoses = m->poses;
            m->stirred = false;
            m->drawn = choice;
            m->samples = samples;
            m->bandsDone = 0;
        } else {
            ++m->bandsDone;
            parity ^= 1; /* the picture before stays on show */
        }
    }
    m->parity = parity;
    list->SetComputeRootConstantBufferView(0, constants + kConstantSize);
    if (shown.flags & 64u) {
        view.eye = shown.camEye; /* while a band is made, the view before */
        view.forward = shown.camForward;
        view.tanHalfFov = shown.tanHalfFov;
        /* Few while the rest is traced too, then once as many as it takes. */
        view.rays = traceFrame ? 8 : 32;
        view.reflections = settings.reflections;
        const Impl::LiveView &made = m->liveMade;
        if (view.rays > made.rays || view.reflections != made.reflections || view.scene != made.scene || view.on != made.on || view.tanHalfFov != made.tanHalfFov ||
            std::memcmp(&view.eye, &made.eye, sizeof(Float3)) != 0 ||
            std::memcmp(&view.forward, &made.forward, sizeof(Float3)) != 0) {
            dispatch(shaders.livePso.Get(), view.rays, 0, 0);
            m->liveMade = view;
        }
        auto turn = transition(m->liveSoft.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                               D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->ResourceBarrier(1, &turn);
        list->SetPipelineState(shaders.liveSoftPso.Get());
        for (std::uint32_t level = 0; level < kSoftLevels; ++level) {
            for (std::uint32_t i = 0; i < kMaxCards; ++i) {
                if (view.on[i] < 0)
                    continue;
                const std::uint32_t pass[5] = {parity, i, 0, level, 0};
                const std::uint32_t groups = ((kSoftSize >> level) + 7) / 8;
                list->SetComputeRoot32BitConstants(1, 5, pass, 0);
                list->Dispatch(groups, groups, 1);
            }
            uav_barrier(list);
        }
        std::swap(turn.Transition.StateBefore, turn.Transition.StateAfter);
        list->ResourceBarrier(1, &turn);
    }
    dispatch(shaders.compositePso.Get(), 0, 0, 0);
    for (const OwnBuffer *buffer : inUse)
        Impl::putBack(list, *buffer);
}

} // namespace flux::render
