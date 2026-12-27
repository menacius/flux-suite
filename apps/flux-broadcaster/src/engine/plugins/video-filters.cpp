#include "video-filters.h"

#include "../compositor-pipelines.h"
#include "../media/media-clock.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace flux::broadcaster::engine {

namespace {

std::vector<double> filter_values(const PluginVideoFilterKind &kind, const VideoFilter &filter)
{
    std::vector<double> values;
    values.reserve(kind.params.size());
    for (const PluginFilterParam &p : kind.params) {
        double v = p.defaultValue;
        if (p.type != FLUX_PARAM_HEADING && !p.key.empty())
            v = filter.value(p.key, p.defaultValue);
        if (p.type == FLUX_PARAM_NUMBER)
            v = std::clamp(v, std::min(p.min, p.max), std::max(p.min, p.max));
        else if (p.type == FLUX_PARAM_CHOICE)
            v = std::clamp(v, 0.0, double(std::max<std::size_t>(p.options.size(), 1) - 1));
        values.push_back(v);
    }
    return values;
}

} // namespace

PluginVideoFilters &PluginVideoFilters::instance()
{
    static PluginVideoFilters filters;
    return filters;
}

void PluginVideoFilters::destroy(Instance &instance)
{
    if (instance.handle)
        instance.entry->info.destroy(instance.handle);
    instance.handle = nullptr;
}

void PluginVideoFilters::clear()
{
    std::lock_guard lock(m_mutex);
    for (auto &[key, instance] : m_instances)
        destroy(*instance);
    m_instances.clear();
}

void PluginVideoFilters::beginFrame(D3D12Context &context, const RenderState &state)
{
    std::lock_guard lock(m_mutex);
    ++m_frame;
    if (m_instances.empty())
        return;
    const double now = media::now_seconds();
    const std::uint64_t completed = context.completedFrameValue();

    /* The filters still there, on whatever owner. */
    std::set<std::uint64_t> alive;
    const auto note = [&alive](const std::vector<VideoFilter> &filters) {
        for (const VideoFilter &f : filters)
            alive.insert(uidOf(f));
    };
    for (const auto &[id, filters] : state.sourceFilters)
        note(filters);
    for (const Scene &scene : state.scenes) {
        note(scene.filters);
        for (const LayerGroup &group : scene.groups)
            note(group.filters);
    }

    for (auto it = m_instances.begin(); it != m_instances.end();) {
        Instance &instance = *it->second;
        /* A slot the GPU may still be writing keeps its instance. */
        const bool busy = std::any_of(instance.pictures.begin(), instance.pictures.end(),
                                      [completed](const Slot &s) { return s.pending && s.fence > completed; });
        if (!alive.count(instance.uid) && !busy) {
            destroy(instance);
            it = m_instances.erase(it);
            continue;
        }
        /* The oldest first, so the newest is what stays. */
        std::array<Slot *, kSlots> done{};
        int count = 0;
        for (Slot &slot : instance.pictures)
            if (slot.pending && slot.fence <= completed)
                done[count++] = &slot;
        std::sort(done.begin(), done.begin() + count, [](const Slot *a, const Slot *b) { return a->fence < b->fence; });
        for (int i = 0; i < count; ++i)
            deliver(instance, *done[i], now);
        ++it;
    }
}

void PluginVideoFilters::deliver(Instance &instance, Slot &slot, double now)
{
    slot.pending = false;
    const std::size_t row = std::size_t(slot.width) * 4;
    const D3D12_RANGE range{0, std::size_t(slot.rowPitch) * slot.height};
    void *mapped = nullptr;
    if (FAILED(slot.readback->Map(0, &range, &mapped)))
        return;
    m_bgra.resize(row * slot.height);
    const bool watched = now - instance.watchedAt < 1.0;
    std::shared_ptr<std::vector<std::uint8_t>> rgba;
    if (watched)
        rgba = std::make_shared<std::vector<std::uint8_t>>(row * slot.height);
    for (std::uint32_t y = 0; y < slot.height; ++y) {
        const std::uint8_t *from = static_cast<const std::uint8_t *>(mapped) + std::size_t(y) * slot.rowPitch;
        std::uint8_t *to = m_bgra.data() + y * row;
        if (rgba)
            std::memcpy(rgba->data() + y * row, from, row);
        for (std::uint32_t x = 0; x < slot.width; ++x, from += 4, to += 4) {
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = from[3];
        }
    }
    const D3D12_RANGE noWrite{0, 0};
    slot.readback->Unmap(0, &noWrite);
    if (rgba) {
        instance.rgba = std::move(rgba);
        instance.width = slot.width;
        instance.height = slot.height;
        ++instance.serial;
    }

    FluxVideoFrame frame{};
    frame.size = sizeof frame;
    frame.format = FLUX_PIXEL_BGRA;
    frame.width = slot.width;
    frame.height = slot.height;
    frame.planes[0] = m_bgra.data();
    frame.strides[0] = std::uint32_t(row);
    frame.time = now;
    instance.entry->info.picture(instance.handle, &frame);
}

bool PluginVideoFilters::ensure(D3D12Context &context, Slot &slot, std::uint32_t width, std::uint32_t height)
{
    if (slot.width == width && slot.height == height && slot.texture && slot.readback)
        return true;
    slot.width = slot.height = 0;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = kSdrFormat;
    clear.Color[3] = 1.0f;
    slot.texture = create_texture_2d(context.device(), width, height, kSdrFormat,
                                     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                     L"Flux Broadcaster plugin filter picture", D3D12_HEAP_FLAG_NONE, &clear);
    slot.rowPitch = (width * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = std::uint64_t(slot.rowPitch) * height;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    slot.readback.Reset();
    if (!slot.texture || FAILED(context.device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                          IID_PPV_ARGS(&slot.readback))))
        return false;
    slot.width = width;
    slot.height = height;
    return true;
}

PluginVideoFilters::Request PluginVideoFilters::update(D3D12Context &context, RenderGraph &graph,
                                                       const std::string &owner, const VideoFilter &filter,
                                                       std::uint32_t width, std::uint32_t height)
{
    Request request;
    const PluginVideoFilterEntry *entry = PluginManager::instance().videoFilter(filter.kind);
    if (!entry) {
        /* A private part must not show because the plugin is gone. */
        if (filter.value("_private", 0.0) != 0.0)
            request.regions.push_back({0, FLUX_REGION_PIXELATE, 0.0f, 0.0f, 1.0f, 1.0f, 24.0f});
        return request;
    }

    std::lock_guard lock(m_mutex);
    const std::uint64_t uid = uidOf(filter);
    auto &slot = m_instances[owner + "#" + std::to_string(uid)];
    if (slot && slot->entry != entry) {
        destroy(*slot);
        slot.reset();
    }
    std::vector<double> values = filter_values(entry->kind, filter);
    if (!slot) {
        slot = std::make_unique<Instance>();
        slot->entry = entry;
        slot->uid = uid;
        slot->values = values;
        slot->handle = entry->info.create(*entry->pluginData, slot->values.data());
    }
    Instance &instance = *slot;
    if (!instance.handle) {
        if (entry->kind.flags & FLUX_VIDEO_FILTER_PRIVATE)
            request.regions.push_back({0, FLUX_REGION_PIXELATE, 0.0f, 0.0f, 1.0f, 1.0f, 24.0f});
        return request;
    }
    if (instance.values != values) {
        instance.values = std::move(values);
        entry->info.set(instance.handle, instance.values.data());
    }
    instance.drawnAt = media::now_seconds();

    /* Drawn more than once in a frame (program, preview, thumbnails): the
     * same regions, one picture. */
    if (instance.frame != m_frame) {
        instance.frame = m_frame;
        instance.regions.resize(FLUX_MAX_REGIONS);
        const std::uint32_t count =
            entry->info.regions(instance.handle, instance.regions.data(), FLUX_MAX_REGIONS);
        instance.regions.resize(std::min<std::uint32_t>(count, FLUX_MAX_REGIONS));

        std::uint32_t edge = std::min<std::uint32_t>(entry->info.wants_picture(instance.handle), 1920);
        const std::uint32_t longest = std::max(width, height);
        const auto free = std::find_if(instance.pictures.begin(), instance.pictures.end(),
                                       [](const Slot &s) { return !s.pending && !s.drawn; });
        if (edge && longest && free != instance.pictures.end()) {
            edge = std::min(edge, longest);
            const std::uint32_t w = std::max(1u, std::uint32_t(std::uint64_t(width) * edge / longest));
            const std::uint32_t h = std::max(1u, std::uint32_t(std::uint64_t(height) * edge / longest));
            if (ensure(context, *free, w, h)) {
                request.desc = {w, h, kSdrFormat};
                request.picture = graph.importTexture(free->texture.Get(), request.desc,
                                                      D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                      D3D12_RESOURCE_STATE_COPY_SOURCE, "Plugin filter picture");
                graph.markOutput(request.picture);
                free->drawn = true;
            }
        }
    }
    request.regions = instance.regions;
    return request;
}

void PluginVideoFilters::record(ID3D12GraphicsCommandList *list)
{
    std::lock_guard lock(m_mutex);
    for (auto &[key, instance] : m_instances)
        for (Slot &slot : instance->pictures) {
            if (!slot.drawn)
                continue;
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = slot.texture.Get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = slot.readback.Get();
            destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint.Footprint = {kSdrFormat, slot.width, slot.height, 1, slot.rowPitch};
            list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        }
}

void PluginVideoFilters::submitted(std::uint64_t fenceValue)
{
    std::lock_guard lock(m_mutex);
    for (auto &[key, instance] : m_instances)
        for (Slot &slot : instance->pictures)
            if (slot.drawn) {
                slot.drawn = false;
                slot.pending = true;
                slot.fence = fenceValue;
            }
}

PluginVideoFilters::Instance *PluginVideoFilters::find(const std::string &owner, std::uint64_t uid)
{
    const std::string suffix = "#" + std::to_string(uid);
    for (auto &[key, instance] : m_instances)
        if (instance->uid == uid && key.starts_with(owner) &&
            (key.size() == owner.size() + suffix.size() || key[owner.size()] == '@'))
            return instance.get();
    return nullptr;
}

PluginVideoFilters::State PluginVideoFilters::state(const std::string &owner, std::uint64_t uid)
{
    State state;
    std::lock_guard lock(m_mutex);
    Instance *instance = find(owner, uid);
    if (!instance || !instance->handle)
        return state;
    const double now = media::now_seconds();
    instance->watchedAt = now;
    state.running = now - instance->drawnAt < 1.0;
    if (instance->entry->info.status)
        if (const char *status = instance->entry->info.status(instance->handle))
            state.status = status;
    state.regions = instance->regions;
    state.rgba = instance->rgba;
    state.width = instance->width;
    state.height = instance->height;
    state.serial = instance->serial;
    return state;
}

void PluginVideoFilters::pick(const std::string &owner, std::uint64_t uid, std::uint32_t region)
{
    std::lock_guard lock(m_mutex);
    Instance *instance = find(owner, uid);
    if (instance && instance->handle && instance->entry->info.pick && region)
        instance->entry->info.pick(instance->handle, region);
}

} // namespace flux::broadcaster::engine
