#include "render-graph.h"

#include <algorithm>
#include <stdexcept>

namespace flux::broadcaster::engine {

/* ---- TexturePool ---- */

TexturePool::Entry *TexturePool::acquire(const RGTextureDesc &desc)
{
    const std::uint64_t completed = m_context.completedFrameValue();
    for (auto &entry : m_entries) {
        if (!entry->inUse && entry->desc.sameTexture(desc) && entry->busyUntil <= completed) {
            entry->inUse = true;
            m_acquired.push_back(entry.get());
            return entry.get();
        }
    }
    auto entry = std::make_unique<Entry>();
    entry->desc = desc;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = desc.format;
    for (int i = 0; i < 4; ++i)
        clear.Color[i] = desc.clear[std::size_t(i)];
    entry->texture = create_texture_2d(m_context.device(), desc.width, desc.height, desc.format,
                                       D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                       D3D12_RESOURCE_STATE_RENDER_TARGET, L"Flux Broadcaster pooled target",
                                       D3D12_HEAP_FLAG_NONE, &clear);
    entry->state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    entry->inUse = true;
    m_acquired.push_back(entry.get());
    m_entries.push_back(std::move(entry));
    return m_entries.back().get();
}

void TexturePool::endFrame(std::uint64_t fenceValue)
{
    for (Entry *entry : m_acquired) {
        entry->busyUntil = fenceValue;
        entry->inUse = false;
    }
    m_acquired.clear();
}

void TexturePool::trim(std::uint64_t keep)
{
    /* Keep what the last frames used; the rest goes once idle. */
    const std::uint64_t completed = m_context.completedFrameValue();
    std::erase_if(m_entries, [completed, keep](const std::unique_ptr<Entry> &entry) {
        return !entry->inUse && entry->busyUntil + keep < completed;
    });
}

/* ---- PassContext ---- */

ID3D12Resource *PassContext::resource(RGHandle handle) const
{
    return m_graph->m_resources[handle.index].texture;
}

const RGTextureDesc &PassContext::desc(RGHandle handle) const
{
    return m_graph->m_resources[handle.index].desc;
}

D3D12_CPU_DESCRIPTOR_HANDLE PassContext::rtv(RGHandle handle) const
{
    auto &resource = m_graph->m_resources[handle.index];
    if (!resource.hasRtv) {
        resource.rtv = m_context->allocateRtv();
        D3D12_RENDER_TARGET_VIEW_DESC desc{};
        desc.Format = resource.desc.format;
        desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        m_context->device()->CreateRenderTargetView(resource.texture, &desc, resource.rtv);
        resource.hasRtv = true;
    }
    return resource.rtv;
}

SrvRequest PassContext::srv(RGHandle handle) const
{
    const auto &resource = m_graph->m_resources[handle.index];
    return {resource.texture, resource.desc.format, 0};
}

D3D12_GPU_DESCRIPTOR_HANDLE PassContext::srvTable(const std::vector<SrvRequest> &srvs) const
{
    /* The whole table the root signature has (kSrvTableSize), the rest null
     * views, so every descriptor it covers is valid. */
    const std::uint32_t count = std::max(static_cast<std::uint32_t>(srvs.size()), kSrvTableSize);
    DescriptorRange range = m_context->allocateShaderVisible(count);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = range.cpu;
    for (std::uint32_t i = 0; i < count; ++i) {
        const SrvRequest request = i < srvs.size() ? srvs[i] : SrvRequest{};
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = request.resource ? request.format : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Texture2D.MipLevels = 1;
        desc.Texture2D.PlaneSlice = request.plane;
        m_context->device()->CreateShaderResourceView(request.resource, &desc, cpu);
        cpu.ptr += m_context->srvDescriptorSize();
    }
    return range.gpu;
}

/* ---- RenderGraph ---- */

RenderGraph::PassBuilder &RenderGraph::PassBuilder::read(RGHandle handle)
{
    if (handle.valid())
        m_graph.m_passes[m_pass].reads.push_back(handle);
    return *this;
}

RenderGraph::PassBuilder &RenderGraph::PassBuilder::write(RGHandle handle, bool clear, std::array<float, 4> color)
{
    if (handle.valid())
        m_graph.m_passes[m_pass].writes.push_back({handle, clear, color});
    return *this;
}

RenderGraph::PassBuilder &RenderGraph::PassBuilder::writeUnordered(RGHandle handle)
{
    if (handle.valid())
        m_graph.m_passes[m_pass].writes.push_back({handle, false, {}, true});
    return *this;
}

RGHandle RenderGraph::importTexture(ID3D12Resource *texture, const RGTextureDesc &desc,
                                    D3D12_RESOURCE_STATES current, D3D12_RESOURCE_STATES final, std::string name)
{
    Resource resource;
    resource.name = std::move(name);
    resource.desc = desc;
    resource.texture = texture;
    resource.imported = true;
    resource.state = current;
    resource.finalState = final;
    m_resources.push_back(std::move(resource));
    return {static_cast<std::uint32_t>(m_resources.size() - 1)};
}

RGHandle RenderGraph::createTexture(const RGTextureDesc &desc, std::string name)
{
    Resource resource;
    resource.name = std::move(name);
    resource.desc = desc;
    m_resources.push_back(std::move(resource));
    return {static_cast<std::uint32_t>(m_resources.size() - 1)};
}

void RenderGraph::rebindImport(RGHandle handle, ID3D12Resource *texture)
{
    if (handle.valid() && m_resources[handle.index].imported && texture)
        m_resources[handle.index].texture = texture;
}

void RenderGraph::markOutput(RGHandle handle)
{
    if (handle.valid())
        m_resources[handle.index].output = true;
}

RenderGraph::PassBuilder RenderGraph::addPass(std::string name, ExecuteFn execute)
{
    Pass pass;
    pass.name = std::move(name);
    pass.execute = std::move(execute);
    m_passes.push_back(std::move(pass));
    return PassBuilder(*this, static_cast<std::uint32_t>(m_passes.size() - 1));
}

RenderGraph::Resource &RenderGraph::materialize(RGHandle handle)
{
    Resource &resource = m_resources[handle.index];
    if (!resource.texture) {
        const auto spare = std::find_if(m_spares.begin(), m_spares.end(), [&](const TexturePool::Entry *entry) {
            return entry->desc.sameTexture(resource.desc);
        });
        if (spare != m_spares.end()) {
            resource.pooled = *spare;
            m_spares.erase(spare);
        } else {
            resource.pooled = m_pool.acquire(resource.desc);
        }
        resource.texture = resource.pooled->texture.Get();
        resource.state = resource.pooled->state;
    }
    return resource;
}

void RenderGraph::release(RGHandle handle)
{
    Resource &resource = m_resources[handle.index];
    if (!resource.pooled || resource.output || resource.released)
        return;
    resource.pooled->state = resource.state;
    resource.released = true;
    m_spares.push_back(resource.pooled);
}

void RenderGraph::transition(std::vector<D3D12_RESOURCE_BARRIER> &barriers, Resource &resource,
                             D3D12_RESOURCE_STATES state)
{
    if (resource.state == state)
        return;
    barriers.push_back(transition_barrier(resource.texture, resource.state, state));
    resource.state = state;
}

void RenderGraph::execute(ID3D12GraphicsCommandList *list)
{
    /* Cull: walk backwards; a pass lives if it writes an output or
     * something a live pass reads. */
    std::vector<bool> needed(m_resources.size(), false);
    for (std::size_t i = 0; i < m_resources.size(); ++i)
        needed[i] = m_resources[i].output;
    for (auto pass = m_passes.rbegin(); pass != m_passes.rend(); ++pass) {
        pass->live = std::any_of(pass->writes.begin(), pass->writes.end(),
                                 [&](const Write &write) { return needed[write.handle.index]; });
        if (!pass->live)
            continue;
        for (RGHandle read : pass->reads)
            needed[read.index] = true;
    }

    PassContext context;
    context.m_graph = this;
    context.m_context = &m_context;
    context.m_list = list;

    /* The last live pass of each texture: after it, a pooled one serves the
     * next texture of its size and format that this frame needs. */
    std::vector<std::size_t> lastPass(m_resources.size(), 0);
    for (std::size_t i = 0; i < m_passes.size(); ++i) {
        if (!m_passes[i].live)
            continue;
        for (RGHandle read : m_passes[i].reads)
            lastPass[read.index] = i;
        for (const Write &write : m_passes[i].writes)
            lastPass[write.handle.index] = i;
    }

    m_executed = 0;
    m_spares.clear();
    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    for (std::size_t index = 0; index < m_passes.size(); ++index) {
        Pass &pass = m_passes[index];
        if (!pass.live)
            continue;
        barriers.clear();
        for (RGHandle read : pass.reads)
            transition(barriers, materialize(read), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        for (const Write &write : pass.writes)
            transition(barriers, materialize(write.handle),
                       write.unordered ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (!barriers.empty())
            list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());

        for (const Write &write : pass.writes) {
            if (write.clear)
                list->ClearRenderTargetView(context.rtv(write.handle), write.color.data(), 0, nullptr);
        }
        pass.execute(context);
        ++m_executed;

        for (RGHandle read : pass.reads)
            if (lastPass[read.index] == index)
                release(read);
        for (const Write &write : pass.writes)
            if (lastPass[write.handle.index] == index)
                release(write.handle);
    }

    /* Leave imported textures as their owners expect, and remember the
     * pooled ones' states for the next frame. */
    barriers.clear();
    for (Resource &resource : m_resources) {
        if (resource.imported && resource.texture)
            transition(barriers, resource, resource.finalState);
        else if (resource.pooled && !resource.released)
            resource.pooled->state = resource.state;
    }
    if (!barriers.empty())
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
}

} // namespace flux::broadcaster::engine
