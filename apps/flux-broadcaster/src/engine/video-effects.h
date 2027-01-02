#pragma once

/* The built-in video effects beyond the compositor's own filters
 * (shaders/effects.hlsl), and "custom_shader": the user's own HLSL, compiled
 * when the file changes. */

#include "d3d12/d3d12-context.h"
#include "render-graph.h"
#include "scene.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

class VideoEffects {
public:
    /* Matches cbuffer Effect in effects.hlsl. */
    struct Constants {
        float f[12][4];
    };

    explicit VideoEffects(ID3D12Device *device);

    static bool handles(const std::string &kind);

    /* For a program that draws moments of a recording, and not now: what time
     * the effects that move see (below 0: the clock), and that a custom shader
     * is waited for. For the calling thread, which is the one that draws. */
    static void setMoment(double seconds, bool wait);

    /* Declares the passes of one effect on `from` (canvas units, straight
     * alpha, `desc`). Returns the result, of the same description; `from`
     * itself when the values change nothing. mask: the other source's picture
     * a "dynamic_mask" looks through. padX, padY: the margin around the
     * picture that `from` has (see spread()). */
    /* The margin (pixels a side) the picture needs so that what `filter`
     * draws outside it is not cut; inner: the picture itself, pad: the margin
     * it already has. */
    static std::pair<std::uint32_t, std::uint32_t> spread(const VideoFilter &filter, std::uint32_t innerWidth,
                                                          std::uint32_t innerHeight, std::uint32_t padX,
                                                          std::uint32_t padY);
    /* A desc-sized part of `from` starting at (x, y), transparent outside it:
     * negative adds a margin, positive cuts one off. */
    RGHandle window(RenderGraph &graph, RGHandle from, const RGTextureDesc &desc, int x, int y,
                    const std::string &name);
    RGHandle apply(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                   const std::string &name, RGHandle mask = {}, std::uint32_t padX = 0, std::uint32_t padY = 0);

    /* Why a custom shader's file does not run; empty when it does (or has not
     * been tried). Any thread. */
    static std::string shaderError(const std::string &path);

private:
    enum class Shader {
        Premultiply,
        Down,
        Blur,
        KawaseDown,
        KawaseUp,
        Motion,
        BlurComposite,
        ShapeMask,
        Inset,
        Window,
        SdfSeed,
        SdfFlood,
        SdfDistance,
        SdfComposite,
        ColorGrade,
        Transform,
        Stylize,
        Count
    };

    /* One pass of `shader` reading a (and b) into a new texture of `desc`. */
    RGHandle pass(RenderGraph &graph, const std::string &name, Shader shader, const RGTextureDesc &desc,
                  const Constants &constants, RGHandle a, RGHandle b = {});

    RGHandle blur(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                  const std::string &name);
    RGHandle sdfEffects(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                        const std::string &name);
    RGHandle shapeMask(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                       const std::string &name);
    RGHandle colorGrade(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                        const std::string &name);
    RGHandle transform(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                       const std::string &name, std::uint32_t padX, std::uint32_t padY);

    RGHandle draw(RenderGraph &graph, const std::string &name, ID3D12PipelineState *pipeline,
                  const RGTextureDesc &desc, const Constants &constants, RGHandle a, RGHandle b);
    RGHandle stylize(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                     const std::string &name, RGHandle mask);
    RGHandle bloom(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                   const std::string &name);
    RGHandle custom(RenderGraph &graph, const VideoFilter &filter, RGHandle from, const RGTextureDesc &desc,
                    const std::string &name);
    ComPtr<ID3D12PipelineState> createPipeline(const void *code, std::size_t size) const;

    struct CustomShader {
        struct Compiled {
            ComPtr<ID3D12PipelineState> pipeline;
            std::string error;
        };
        ComPtr<ID3D12PipelineState> pipeline;
        std::filesystem::file_time_type written{};
        std::chrono::steady_clock::time_point checked{};
        /* Compiled away from the render thread; the last one runs until then. */
        std::future<Compiled> compiling;
    };
    /* Replaced pipelines the GPU may still be using. */
    std::vector<ComPtr<ID3D12PipelineState>> m_retired;

    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12RootSignature> m_root;
    std::array<ComPtr<ID3D12PipelineState>, static_cast<int>(Shader::Count)> m_pipelines;
    /* Last, so gone first: it waits for shaders being compiled with the above. */
    std::map<std::string, CustomShader> m_custom;
};

} // namespace flux::broadcaster::engine
