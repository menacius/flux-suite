#pragma once

/* The instances of plugins' video filters (FluxVideoFilterInfo).
 *
 * The compositor asks update() for a filter's regions each time it draws one,
 * and offers it the picture when the instance wants one: a small copy is
 * rendered in the frame's graph, read back a frame or two later, and handed
 * to the plugin. An instance lives as long as its filter is in the scene
 * collection. The interface reads and picks regions through state() and
 * pick(). */

#include "../d3d12/d3d12-context.h"
#include "../render-graph.h"
#include "../scene.h"
#include "plugin-manager.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

class PluginVideoFilters {
public:
    static PluginVideoFilters &instance();

    /* ---- engine thread ---- */

    /* Before a frame is built: hands finished pictures to their instances and
     * drops the instances of filters that are gone. */
    void beginFrame(D3D12Context &context, const RenderState &state);

    struct Request {
        std::vector<FluxRegion> regions;
        /* Draw the picture into this (size of `desc`); invalid: none wanted. */
        RGHandle picture;
        RGTextureDesc desc;
    };
    /* owner: what the filter is on ("source:3", "scene:2@0"); width x height:
     * the picture being filtered. */
    Request update(D3D12Context &context, RenderGraph &graph, const std::string &owner, const VideoFilter &filter,
                   std::uint32_t width, std::uint32_t height);

    /* After the graph has executed: copies the pictures for reading back. */
    void record(ID3D12GraphicsCommandList *list);
    /* The frame was submitted and will signal this value. */
    void submitted(std::uint64_t fenceValue);
    /* Destroys every instance (the GPU must be idle). */
    void clear();

    /* ---- any thread ---- */

    struct State {
        bool running = false; /* drawn in the last second */
        std::string status;
        std::vector<FluxRegion> regions;
        /* The latest picture given to the plugin, kept while state() is being
         * asked for; RGBA. */
        std::shared_ptr<const std::vector<std::uint8_t>> rgba;
        std::uint32_t width = 0, height = 0;
        std::uint64_t serial = 0;
    };
    /* The instance of the filter `uid` on an owner starting with `owner`; of
     * several (canvases), the first. */
    State state(const std::string &owner, std::uint64_t uid);
    void pick(const std::string &owner, std::uint64_t uid, std::uint32_t region);

    /* The filter's identity among its owner's, kept in its values. */
    static std::uint64_t uidOf(const VideoFilter &filter) { return std::uint64_t(filter.value("_uid", 0.0)); }

private:
    static constexpr int kSlots = 3;
    struct Slot {
        ComPtr<ID3D12Resource> texture, readback;
        std::uint32_t width = 0, height = 0, rowPitch = 0;
        std::uint64_t fence = 0;
        bool drawn = false;   /* to be copied this frame */
        bool pending = false; /* copied; waiting for the GPU */
    };
    struct Instance {
        const PluginVideoFilterEntry *entry = nullptr;
        std::uint64_t uid = 0;
        void *handle = nullptr;
        std::vector<double> values;
        std::array<Slot, kSlots> pictures; /* ("slots" is a Qt word) */
        std::vector<FluxRegion> regions;
        std::uint64_t frame = 0; /* the last one that drew it */
        double drawnAt = 0, watchedAt = -10;
        std::shared_ptr<const std::vector<std::uint8_t>> rgba;
        std::uint32_t width = 0, height = 0;
        std::uint64_t serial = 0;
    };

    Instance *find(const std::string &owner, std::uint64_t uid);
    static void destroy(Instance &instance);
    static bool ensure(D3D12Context &context, Slot &slot, std::uint32_t width, std::uint32_t height);
    void deliver(Instance &instance, Slot &slot, double now);

    std::mutex m_mutex;
    std::map<std::string, std::unique_ptr<Instance>> m_instances; /* "<owner>#<uid>" */
    std::uint64_t m_frame = 0;
    std::vector<std::uint8_t> m_bgra;
};

} // namespace flux::broadcaster::engine
