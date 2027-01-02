#pragma once

/* A per-frame render graph.
 *
 * Each frame the compositor declares passes and the textures they read and
 * write; the graph then
 *   - drops passes whose results nothing uses (a scene shown nowhere costs
 *     nothing),
 *   - inserts the resource barriers between passes,
 *   - takes temporary textures from a pool and gives them back when the GPU
 *     is done with them; within the frame, a texture whose last pass is done
 *     serves the next one of its size and format.
 * Textures from outside the graph (source frames, the output ring) are
 * imported with their current state and the state they must be left in. */

#include "d3d12/d3d12-context.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

struct RGTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
    /* Optimised clear colour of a pooled render target when it is created:
     * a hint, not part of what a texture can be used for (sameTexture). */
    std::array<float, 4> clear{0, 0, 0, 1};
    bool operator==(const RGTextureDesc &) const = default;
    bool sameTexture(const RGTextureDesc &other) const
    {
        return width == other.width && height == other.height && format == other.format;
    }
};

struct RGHandle {
    std::uint32_t index = UINT32_MAX;
    bool valid() const { return index != UINT32_MAX; }
};

/* Reusable render targets, recycled once the frame that used them is
 * complete on the GPU. */
class TexturePool {
public:
    explicit TexturePool(D3D12Context &context) : m_context(context) {}

    struct Entry {
        RGTextureDesc desc;
        ComPtr<ID3D12Resource> texture;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        std::uint64_t busyUntil = 0; /* frame fence value */
        bool inUse = false;
    };

    Entry *acquire(const RGTextureDesc &desc);
    /* Marks everything acquired this frame busy until fenceValue. */
    void endFrame(std::uint64_t fenceValue);
    /* Drops textures unused for so many frames (canvas size changes). */
    void trim(std::uint64_t keep = 300);
    std::size_t size() const { return m_entries.size(); }

private:
    D3D12Context &m_context;
    std::vector<std::unique_ptr<Entry>> m_entries;
    std::vector<Entry *> m_acquired;
};

/* An SRV the pass wants bound; plane selects the plane of a planar format. */
struct SrvRequest {
    ID3D12Resource *resource = nullptr;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    std::uint32_t plane = 0;
};

class RenderGraph;

class PassContext {
public:
    ID3D12GraphicsCommandList *list() const { return m_list; }
    ID3D12Resource *resource(RGHandle handle) const;
    const RGTextureDesc &desc(RGHandle handle) const;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(RGHandle handle) const;
    /* A contiguous shader-visible table of SRVs, valid for this frame. */
    D3D12_GPU_DESCRIPTOR_HANDLE srvTable(const std::vector<SrvRequest> &srvs) const;
    /* SRV for a graph texture (single-plane formats). */
    SrvRequest srv(RGHandle handle) const;
    D3D12Context &context() const { return *m_context; }

private:
    friend class RenderGraph;
    RenderGraph *m_graph = nullptr;
    D3D12Context *m_context = nullptr;
    ID3D12GraphicsCommandList *m_list = nullptr;
};

class RenderGraph {
public:
    using ExecuteFn = std::function<void(PassContext &)>;

    class PassBuilder {
    public:
        PassBuilder &read(RGHandle handle);
        /* Render target; cleared to colour at the start of the pass when
         * clear is true. */
        PassBuilder &write(RGHandle handle, bool clear = false, std::array<float, 4> color = {0, 0, 0, 1});
        /* Written by compute work: in UNORDERED_ACCESS, no render target. */
        PassBuilder &writeUnordered(RGHandle handle);

    private:
        friend class RenderGraph;
        PassBuilder(RenderGraph &graph, std::uint32_t pass) : m_graph(graph), m_pass(pass) {}
        RenderGraph &m_graph;
        std::uint32_t m_pass;
    };

    RenderGraph(D3D12Context &context, TexturePool &pool) : m_context(context), m_pool(pool) {}

    RGHandle importTexture(ID3D12Resource *texture, const RGTextureDesc &desc, D3D12_RESOURCE_STATES current,
                           D3D12_RESOURCE_STATES final, std::string name);
    RGHandle createTexture(const RGTextureDesc &desc, std::string name);
    /* Keeps the passes that produce this texture (outputs of the frame). */
    void markOutput(RGHandle handle);
    /* Before execute(): an imported texture is another one of the same
     * description and states (a newer frame of a shared ring). */
    void rebindImport(RGHandle handle, ID3D12Resource *texture);

    PassBuilder addPass(std::string name, ExecuteFn execute);

    /* Culls, records barriers and passes into list. */
    void execute(ID3D12GraphicsCommandList *list);

    std::uint32_t passCount() const { return static_cast<std::uint32_t>(m_passes.size()); }
    std::uint32_t executedPassCount() const { return m_executed; }

    /* The state an imported texture was left in; for the owner to record. */
    D3D12_RESOURCE_STATES finalState(RGHandle handle) const { return m_resources[handle.index].state; }

private:
    friend class PassContext;

    struct Resource {
        std::string name;
        RGTextureDesc desc;
        ID3D12Resource *texture = nullptr;
        TexturePool::Entry *pooled = nullptr;
        bool imported = false;
        bool output = false;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        D3D12_RESOURCE_STATES finalState = D3D12_RESOURCE_STATE_COMMON;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        bool hasRtv = false;
        /* Its pooled texture went back to the frame's spares after its last
         * pass, with its state. */
        bool released = false;
    };
    struct Write {
        RGHandle handle;
        bool clear = false;
        std::array<float, 4> color{};
        bool unordered = false;
    };
    struct Pass {
        std::string name;
        ExecuteFn execute;
        std::vector<RGHandle> reads;
        std::vector<Write> writes;
        bool live = false;
    };

    void transition(std::vector<D3D12_RESOURCE_BARRIER> &barriers, Resource &resource,
                    D3D12_RESOURCE_STATES state);
    Resource &materialize(RGHandle handle);
    void release(RGHandle handle);

    D3D12Context &m_context;
    TexturePool &m_pool;
    std::vector<Resource> m_resources;
    std::vector<Pass> m_passes;
    /* Pooled textures done with this frame, for later passes to reuse. */
    std::vector<TexturePool::Entry *> m_spares;
    std::uint32_t m_executed = 0;
};

} // namespace flux::broadcaster::engine
