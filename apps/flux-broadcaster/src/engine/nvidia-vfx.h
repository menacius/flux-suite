#pragma once

/* NVIDIA Video Effects (background matte, clean-up, super resolution), loaded
 * at run time from the redistributable the user installed, as OBS does;
 * nothing of NVIDIA's is shipped. The picture is rendered in the frame's
 * graph, read back, run through the effect on a thread of its own and
 * uploaded again, so a result is a few frames behind its picture. */

#include "d3d12/d3d12-context.h"
#include "render-graph.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

/* Whether the redistributable is installed (and not safe mode). */
bool nvidia_video_effects_available();

class NvidiaVideoEffects {
public:
    /* Background: the picture's alpha is the person's matte (Remove), or
     * what is behind them is blurred (Blur). */
    enum class Kind { RemoveBackground, BlurBackground, ArtifactReduction, Denoise, SuperResolution };

    static NvidiaVideoEffects &instance();

    struct Request {
        /* Draw the picture, sRGB, into this; invalid: none wanted now. */
        RGHandle picture;
        /* The last result, RGBA sRGB with straight alpha: the picture it was
         * made from, processed; invalid until there is one. */
        RGHandle result;
        RGTextureDesc resultDesc;
    };
    /* key: what asks, one instance each. mode: 0 the first quality, 1 the
     * second. scale: super resolution's factor. strength: the blur's, 0-1. */
    Request update(D3D12Context &context, RenderGraph &graph, const std::string &key, Kind kind, int mode,
                   float scale, float strength, std::uint32_t width, std::uint32_t height);

    /* The engine thread's, as PluginVideoFilters'. */
    void beginFrame(D3D12Context &context);
    void record(ID3D12GraphicsCommandList *list);
    void submitted(std::uint64_t fenceValue);
    void clear();

private:
    struct Worker;
    struct Slot {
        ComPtr<ID3D12Resource> texture, readback;
        std::uint32_t width = 0, height = 0, rowPitch = 0;
        std::uint64_t fence = 0;
        bool drawn = false, pending = false;
    };
    struct Instance {
        std::shared_ptr<Worker> worker;
        std::array<Slot, 3> pictures;
        ComPtr<ID3D12Resource> result;
        std::uint32_t resultWidth = 0, resultHeight = 0;
        std::uint64_t uploaded = 0, frame = 0;
    };

    D3D12Context *m_context = nullptr;
    std::map<std::string, std::unique_ptr<Instance>> m_instances;
    /* Textures the GPU may still be reading. */
    std::vector<std::pair<std::uint64_t, ComPtr<ID3D12Resource>>> m_retired;
    std::uint64_t m_frame = 1, m_submitted = 0;
};

} // namespace flux::broadcaster::engine
