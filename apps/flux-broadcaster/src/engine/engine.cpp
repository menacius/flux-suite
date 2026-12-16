#include "engine.h"

#include "media/media-clock.h"
#include "sources/camera-source.h"
#include "sources/generator-sources.h"
#include "sources/graphics-capture-source.h"
#include "sources/image-source.h"
#include "sources/title-source.h"

#include <avrt.h>

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace flux::broadcaster::engine {

namespace {

long long qpc()
{
    return media::qpc_now();
}

std::string setting(const SourceSettings &settings, const char *key, const std::string &fallback = {})
{
    const auto found = settings.find(key);
    return found == settings.end() ? fallback : found->second;
}

} // namespace

Engine::Engine()
{
    m_context = std::make_unique<D3D12Context>();
    m_pipelines = std::make_unique<CompositorPipelines>(m_context->device());
    m_pool = std::make_unique<TexturePool>(*m_context);
    throw_if_failed(m_context->device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_interfaceFence)),
                    "CreateFence (interface)");

    m_tickFrequency = media::qpc_frequency();

    /* Outputs exist before the first frame, so the interface can wrap them
     * as soon as it starts. */
    ensureOutputs(Canvas{});
}

Engine::~Engine()
{
    stop();
    m_context->waitForGpu();
    std::lock_guard lock(m_sourceMutex);
    m_sources.clear();
    m_pendingDestroy.clear();
    m_graveyard.clear();
}

double Engine::clock() const
{
    return media::now_seconds();
}

void Engine::setVideoSinks(std::vector<std::shared_ptr<media::VideoFrameSink>> sinks)
{
    bool removed = false;
    {
        std::lock_guard lock(m_sinkMutex);
        for (const auto &sink : m_sinks)
            removed = removed || std::find(sinks.begin(), sinks.end(), sink) == sinks.end();
        m_sinks = std::move(sinks);
    }
    /* Adding needs no wait. Removing: the render thread copies the list at
     * the start of a frame; two more frames and no copy of the old list is
     * left, so the caller may destroy the sink. */
    if (!m_running || !removed)
        return;
    const std::uint64_t target = m_serial.load() + 2;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (m_serial.load() < target && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

namespace {

/* A full-target draw: the unit quad over the whole viewport. */
DrawConstants full_target_constants()
{
    DrawConstants constants{};
    constants.row0[0] = 2.0f;
    constants.row0[2] = -1.0f;
    constants.row1[1] = -2.0f;
    constants.row1[2] = 1.0f;
    constants.uvRect[2] = 1.0f;
    constants.uvRect[3] = 1.0f;
    constants.params[0] = 1.0f;
    return constants;
}

} // namespace

void Engine::addConversionPass(RenderGraph &graph, RGHandle feed, RGHandle target, media::VideoColor color,
                               std::uint32_t width, std::uint32_t height)
{
    /* Linear canvas -> Y'CbCr 4:2:0 in the output's colour format: luma
     * into plane 0, then CbCr at half size into plane 1, sampling the feed
     * with a full-target quad. */
    const CompositorPipelines &pipelines = *m_pipelines;
    D3D12Context &context = *m_context;
    graph.addPass("Encoder input", [feed, target, color, width, height, &pipelines, &context](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        ID3D12Resource *texture = pass.resource(target);
        const bool tenBit = media::is_10bit(color);
        list->SetGraphicsRootSignature(pipelines.rootSignature());
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({pass.srv(feed), pass.srv(feed)}));
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        DrawConstants constants = full_target_constants();
        constants.color[0] = color == media::VideoColor::Pq ? 1.0f : color == media::VideoColor::Hlg ? 2.0f : 0.0f;
        constants.color[1] = tenBit ? 1.0f : 0.0f;
        constants.color[2] = media::kSdrWhiteNits;
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(constants) / 4,
                                            &constants, 0);
        for (UINT plane = 0; plane < 2; ++plane) {
            D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
            if (tenBit)
                rtvDesc.Format = plane == 0 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R16G16_UNORM;
            else
                rtvDesc.Format = plane == 0 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8_UNORM;
            rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            rtvDesc.Texture2D.PlaneSlice = plane;
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = context.allocateRtv();
            context.device()->CreateRenderTargetView(texture, &rtvDesc, rtv);
            const UINT w = plane == 0 ? width : width / 2;
            const UINT h = plane == 0 ? height : height / 2;
            const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(w), float(h), 0.0f, 1.0f};
            const D3D12_RECT scissor{0, 0, LONG(w), LONG(h)};
            list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            list->RSSetViewports(1, &viewport);
            list->RSSetScissorRects(1, &scissor);
            const Pipeline pipeline = plane == 0 ? (tenBit ? Pipeline::Luma10 : Pipeline::Luma)
                                                 : (tenBit ? Pipeline::Chroma10 : Pipeline::Chroma);
            list->SetPipelineState(pipelines.get(pipeline));
            list->DrawInstanced(4, 1, 0, 0);
        }
    }).read(feed).write(target);
    graph.markOutput(target);
}

void Engine::addMonitorPass(RenderGraph &graph, RGHandle canvas, RGHandle monitor)
{
    const CompositorPipelines &pipelines = *m_pipelines;
    graph.addPass("Monitor", [canvas, monitor, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        const RGTextureDesc &desc = pass.desc(monitor);
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(monitor);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(desc.width), float(desc.height), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, LONG(desc.width), LONG(desc.height)};
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootSignature(pipelines.rootSignature());
        list->SetPipelineState(pipelines.get(Pipeline::Monitor));
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({pass.srv(canvas), pass.srv(canvas)}));
        const DrawConstants constants = full_target_constants();
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(constants) / 4,
                                            &constants, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4, 1, 0, 0);
    }).read(canvas).write(monitor);
    graph.markOutput(monitor);
}

std::pair<std::uint32_t, std::uint32_t> Engine::feedSize(const media::VideoFeed &feed) const
{
    if (feed.kind == media::VideoFeed::Kind::Source)
        return sourceSize(SourceId(feed.id));
    std::lock_guard lock(m_stateMutex);
    const Canvas canvas = m_state ? m_state->canvasSize(CanvasId(feed.id)) : Canvas{};
    return {canvas.width, canvas.height};
}

D3D11Bridge &Engine::bridge()
{
    std::lock_guard lock(m_bridgeMutex);
    if (!m_bridge)
        m_bridge = std::make_unique<D3D11Bridge>(*m_context);
    return *m_bridge;
}

SourceId Engine::createSource(SourceKind kind, const SourceSettings &settings, std::string &error, SourceId id)
{
    std::shared_ptr<Source> source;
    try {
        switch (kind) {
        case SourceKind::TestPattern:
            source = std::make_shared<TestPatternSource>(1920, 1080);
            break;
        case SourceKind::Color:
            source = std::make_shared<ColorSource>(setting(settings, "color", "#202a44"), 1920, 1080);
            break;
        case SourceKind::Display:
        case SourceKind::Window:
            source = std::make_shared<GraphicsCaptureSource>(bridge(), kind, setting(settings, "target"),
                                                             setting(settings, "cursor", "1") == "1",
                                                             setting(settings, "captureFormat", "auto"));
            break;
        case SourceKind::Camera:
            source = std::make_shared<CameraSource>(*m_context, setting(settings, "device"));
            break;
        case SourceKind::Image:
            source = std::make_shared<ImageSource>(setting(settings, "path"));
            break;
        case SourceKind::Title: {
            auto title = std::make_shared<TitleSource>(*m_context, motion(), setting(settings, "title"));
            title->start();
            source = std::move(title);
            break;
        }
        }
        if (source)
            source->setSyncOffset(std::atof(setting(settings, "syncOffsetMs", "0").c_str()) / 1000.0);
    } catch (const std::exception &e) {
        error = e.what();
        return 0;
    } catch (const winrt::hresult_error &e) {
        error = winrt::to_string(e.message());
        return 0;
    }

    std::lock_guard lock(m_sourceMutex);
    if (id == 0 || m_sources.count(id))
        id = m_nextSourceId;
    m_nextSourceId = std::max(m_nextSourceId, id + 1);
    m_sources[id] = std::move(source);
    return id;
}

void Engine::destroySource(SourceId id)
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    if (found == m_sources.end())
        return;
    /* The GPU may still read its textures; the render thread destroys it
     * once the frames that used it are complete. */
    m_pendingDestroy.push_back(std::move(found->second));
    m_sources.erase(found);
}

std::shared_ptr<Source> Engine::source(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    return found == m_sources.end() ? nullptr : found->second;
}

std::string Engine::sourceStatus(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    return found == m_sources.end() ? std::string("Missing") : found->second->status();
}

std::shared_ptr<MotionLink> Engine::motion()
{
    std::lock_guard lock(m_motionMutex);
    if (!m_motion) {
        std::uint32_t fps = 60;
        {
            std::lock_guard stateLock(m_stateMutex);
            if (m_state && m_state->canvas.fps)
                fps = m_state->canvas.fps;
        }
        m_motion = std::make_shared<MotionLink>(m_context->adapterLuid(), fps);
        m_motion->setGrid(tickGrid());
    }
    return m_motion;
}

/* A title's sound is heard while it is in the program: a visible layer of
 * the program scene (on any canvas), or of the scene a transition leaves. */
void Engine::updateTitleAudio(const RenderState &state)
{
    std::vector<SourceId> heard;
    const auto collect = [&](SceneId id) {
        const Scene *scene = state.find(id);
        if (!scene)
            return;
        const auto add = [&](const std::vector<Layer> &layers) {
            for (const Layer &layer : layers)
                if (layer.visible)
                    heard.push_back(layer.source);
        };
        add(scene->layers);
        for (const auto &[canvas, layers] : scene->canvasLayers)
            add(layers);
    };
    collect(state.program);
    if (state.transitionActive)
        collect(state.transition.from);
    std::lock_guard lock(m_sourceMutex);
    for (const auto &[id, source] : m_sources)
        if (source && source->kind() == SourceKind::Title)
            static_cast<TitleSource *>(source.get())
                ->setOnProgram(std::find(heard.begin(), heard.end(), id) != heard.end());
}

std::pair<std::int64_t, std::uint32_t> Engine::tickGrid() const
{
    const long double origin = static_cast<long double>(m_gridOrigin.load());
    return {static_cast<std::int64_t>(origin * 1e9L / static_cast<long double>(m_tickFrequency)), m_gridFps.load()};
}

std::uint64_t Engine::motionStoreChanges()
{
    std::lock_guard lock(m_motionMutex);
    return m_motion ? m_motion->storeChanges() : 0;
}

std::vector<MotionTitle> Engine::motionTitles(std::string *error)
{
    return motion()->titles(15000, error);
}

bool Engine::cueTitle(SourceId id, bool on, int row)
{
    std::shared_ptr<Source> source;
    {
        std::lock_guard lock(m_sourceMutex);
        const auto found = m_sources.find(id);
        if (found == m_sources.end())
            return false;
        source = found->second;
    }
    auto *title = dynamic_cast<TitleSource *>(source.get());
    if (!title)
        return false;
    if (on)
        title->cue(row);
    else
        title->uncue();
    return true;
}

void Engine::setSourceSyncOffset(SourceId id, double seconds)
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    if (found != m_sources.end())
        found->second->setSyncOffset(seconds);
}

std::pair<std::uint32_t, std::uint32_t> Engine::sourceSize(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    if (found == m_sources.end())
        return {0, 0};
    return {found->second->width(), found->second->height()};
}

void Engine::setState(std::shared_ptr<const RenderState> state)
{
    std::lock_guard lock(m_stateMutex);
    m_state = std::move(state);
}

Canvas Engine::canvas() const
{
    std::lock_guard lock(m_stateMutex);
    return m_state ? m_state->canvas : Canvas{};
}

void Engine::ensureOutputs(const Canvas &canvas)
{
    if (m_ringWidth == canvas.width && m_ringHeight == canvas.height)
        return;
    std::lock_guard lock(m_ringMutex);
    /* The interface may still sample old slots for a few frames after it
     * notices the new generation. */
    const std::uint64_t retireAt = m_context->pendingFrameFenceValue() + 8;
    for (Ring &ring : m_rings) {
        for (auto &texture : ring.textures) {
            if (texture)
                m_retiredOutputs.emplace_back(texture, retireAt);
            D3D12_CLEAR_VALUE clear{};
            clear.Format = kSdrFormat;
            clear.Color[3] = 1.0f;
            texture = create_texture_2d(m_context->device(), canvas.width, canvas.height, kSdrFormat,
                                        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, L"Flux Broadcaster output",
                                        D3D12_HEAP_FLAG_NONE, &clear);
        }
    }
    m_ringWidth = canvas.width;
    m_ringHeight = canvas.height;
    m_latestSlot = -1;
    m_slotStates = {};
    ++m_generation;
}

Engine::OutputFrame Engine::latest(EngineOutput output) const
{
    std::lock_guard lock(m_ringMutex);
    OutputFrame frame;
    frame.slot = m_latestSlot.load();
    frame.width = m_ringWidth;
    frame.height = m_ringHeight;
    frame.generation = m_generation.load();
    frame.serial = m_serial.load();
    if (frame.slot >= 0) {
        frame.texture = m_rings[int(output)].textures[frame.slot].Get();
        frame.fenceValue = m_slotStates[frame.slot].producedValue;
    }
    return frame;
}

void Engine::beginInterfaceRead(int slot)
{
    std::lock_guard lock(m_ringMutex);
    if (slot >= 0 && slot < kOutputSlots)
        m_slotStates[slot].interfacePending = true;
}

std::uint64_t Engine::completeInterfaceReads()
{
    std::lock_guard lock(m_ringMutex);
    bool any = false;
    for (const SlotState &state : m_slotStates)
        any = any || state.interfacePending;
    if (!any)
        return 0;
    const std::uint64_t value = ++m_interfaceValue;
    for (SlotState &state : m_slotStates) {
        if (state.interfacePending) {
            state.interfacePending = false;
            state.interfaceValue = value;
        }
    }
    return value;
}

ID3D12Resource *Engine::outputTexture(EngineOutput output, int slot) const
{
    std::lock_guard lock(m_ringMutex);
    return slot >= 0 && slot < kOutputSlots ? m_rings[int(output)].textures[slot].Get() : nullptr;
}

EngineStats Engine::stats() const
{
    std::lock_guard lock(m_statsMutex);
    return m_stats;
}

void Engine::start()
{
    if (m_running.exchange(true))
        return;
    m_thread = std::thread([this] { run(); });
}

void Engine::stop()
{
    if (!m_running.exchange(false))
        return;
    if (m_thread.joinable())
        m_thread.join();
    /* FLUX_BROADCASTER_ENGINE_STATS=1: GPU cost of the run, for tests. */
    char *print = nullptr;
    std::size_t length = 0;
    const bool enabled = _dupenv_s(&print, &length, "FLUX_BROADCASTER_ENGINE_STATS") == 0 && print &&
                         std::string(print) == "1";
    std::free(print);
    if (enabled) {
        const EngineStats s = stats();
        std::fprintf(stderr, "[engine] %llu frames, GPU %.3f ms average, %.3f ms max, %llu late, %u/%u passes\n",
                     static_cast<unsigned long long>(s.frames), s.frames ? s.gpuFrameMsTotal / double(s.frames) : 0.0,
                     s.gpuFrameMsMax, static_cast<unsigned long long>(s.lateFrames), s.executedPasses, s.passes);
    }
}

void Engine::setSceneThumbnails(bool on)
{
    m_thumbsOn = on;
}

bool Engine::sceneThumbnail(SceneId id, SceneThumbnail &out) const
{
    std::lock_guard lock(m_thumbMutex);
    const auto found = m_thumbs.find(id);
    if (found == m_thumbs.end())
        return false;
    out = found->second;
    return true;
}

std::map<SceneId, std::uint64_t> Engine::thumbnailSerials() const
{
    std::lock_guard lock(m_thumbMutex);
    std::map<SceneId, std::uint64_t> serials;
    for (const auto &[id, thumb] : m_thumbs)
        serials.emplace(id, thumb.serial);
    return serials;
}

/* Publishes the thumbnails whose copies have finished, and forgets those of
 * scenes that are gone. */
void Engine::collectThumbnails(const RenderState &state)
{
    const std::uint64_t completed = m_context->completedFrameValue();
    bool changed = false;
    for (ThumbSlot &slot : m_thumbSlots) {
        if (!slot.pending || slot.fence > completed)
            continue;
        slot.pending = false;
        SceneThumbnail thumb;
        thumb.width = slot.width;
        thumb.height = slot.height;
        thumb.rgba.resize(std::size_t(slot.width) * slot.height * 4);
        const D3D12_RANGE range{0, std::size_t(slot.rowPitch) * slot.height};
        void *mapped = nullptr;
        if (FAILED(slot.readback->Map(0, &range, &mapped)))
            continue;
        for (std::uint32_t y = 0; y < slot.height; ++y)
            std::memcpy(thumb.rgba.data() + std::size_t(y) * slot.width * 4,
                        static_cast<const std::uint8_t *>(mapped) + std::size_t(y) * slot.rowPitch,
                        std::size_t(slot.width) * 4);
        const D3D12_RANGE noWrite{0, 0};
        slot.readback->Unmap(0, &noWrite);
        thumb.serial = m_thumbSerial.load() + 1;
        std::lock_guard lock(m_thumbMutex);
        m_thumbs[slot.scene] = std::move(thumb);
        changed = true;
    }
    {
        std::lock_guard lock(m_thumbMutex);
        changed |= std::erase_if(m_thumbs, [&](const auto &entry) { return !state.find(entry.first); }) > 0;
    }
    if (changed)
        ++m_thumbSerial;
}

/* Every fourth frame while thumbnails are on, the next scene in turn into a
 * free slot: composited at thumbnail size (HDR tone mapped, like the
 * monitors), converted to 8-bit sRGB, and copied to the slot's readback
 * buffer after the graph runs. */
Engine::ThumbSlot *Engine::addThumbnailPass(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state,
                                            CanvasId view, const Compositor::SourceLookup &lookup)
{
    if (!m_thumbsOn.load() || state.scenes.empty() || m_thumbFrame++ % 4 != 0)
        return nullptr;
    const auto free = std::find_if(m_thumbSlots.begin(), m_thumbSlots.end(),
                                   [](const ThumbSlot &slot) { return !slot.pending; });
    if (free == m_thumbSlots.end())
        return nullptr;
    ThumbSlot &slot = *free;

    const Canvas canvas = state.canvasSize(view);
    if (!canvas.width || !canvas.height)
        return nullptr;
    const double scale = double(kThumbnailSize) / double(std::max(canvas.width, canvas.height));
    const std::uint32_t width = std::max<std::uint32_t>(2, std::uint32_t(canvas.width * scale + 0.5)) & ~1u;
    const std::uint32_t height = std::max<std::uint32_t>(2, std::uint32_t(canvas.height * scale + 0.5)) & ~1u;
    if (slot.width != width || slot.height != height || !slot.texture) {
        D3D12_CLEAR_VALUE clear{};
        clear.Format = kSdrFormat;
        clear.Color[3] = 1.0f;
        slot.texture = create_texture_2d(m_context->device(), width, height, kSdrFormat,
                                         D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                         L"Flux Broadcaster scene thumbnail", D3D12_HEAP_FLAG_NONE, &clear);
        slot.rowPitch = (width * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) &
                        ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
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
        if (FAILED(m_context->device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                IID_PPV_ARGS(&slot.readback)))) {
            slot.texture.Reset();
            return nullptr;
        }
        slot.width = width;
        slot.height = height;
    }

    slot.scene = state.scenes[m_thumbNext++ % state.scenes.size()].id;
    const RGHandle canvasTexture = graph.createTexture({width, height, kCanvasFormat}, "Thumbnail canvas");
    m_compositor.buildScene(frame, state, slot.scene, view, canvasTexture, width, height, lookup, true);
    const RGHandle thumb = graph.importTexture(slot.texture.Get(), {width, height, kSdrFormat},
                                               D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                               "Scene thumbnail");
    addMonitorPass(graph, canvasTexture, thumb);
    return &slot;
}

void Engine::renderFrame(const RenderState &state, double time)
{
    /* The monitors show the canvas being viewed (edited) in the interface. */
    const CanvasId view = state.hasCanvas(state.viewCanvas) ? state.viewCanvas : kMainCanvas;
    const Canvas viewSize = state.canvasSize(view);
    ensureOutputs(viewSize);

    {
        std::lock_guard lock(m_sourceMutex);
        for (auto &source : m_pendingDestroy)
            m_graveyard.emplace_back(std::move(source), m_context->pendingFrameFenceValue());
        m_pendingDestroy.clear();
    }
    std::erase_if(m_graveyard, [&](const auto &entry) { return entry.second <= m_context->completedFrameValue(); });
    collectThumbnails(state);
    {
        std::lock_guard lock(m_ringMutex);
        std::erase_if(m_retiredOutputs,
                      [&](const auto &entry) { return entry.second <= m_context->completedFrameValue(); });
    }

    /* Hold the sources used this frame even if the interface removes them
     * meanwhile. */
    std::map<SourceId, std::shared_ptr<Source>> sources;
    {
        std::lock_guard lock(m_sourceMutex);
        sources = m_sources;
    }

    const long long cpuStart = qpc();
    ID3D12GraphicsCommandList *list = m_context->beginFrame();
    m_context->beginGpuTimer(list);

    RenderGraph graph(*m_context, *m_pool);

    /* The next slot after the newest that the interface is not in the
     * middle of reading; the GPU waits until its submitted reads are done. */
    int slot = (m_latestSlot.load() + 1 + kOutputSlots) % kOutputSlots;
    {
        std::lock_guard lock(m_ringMutex);
        for (int i = 0; i < kOutputSlots && m_slotStates[slot].interfacePending; ++i)
            slot = (slot + 1) % kOutputSlots;
        if (m_slotStates[slot].interfaceValue)
            m_context->queue()->Wait(m_interfaceFence.Get(), m_slotStates[slot].interfaceValue);
    }
    /* The monitors are 8-bit sRGB views of linear canvases composited in
     * the frame. */
    const RGTextureDesc monitorDesc{m_ringWidth, m_ringHeight, kSdrFormat};
    const RGHandle programMonitor = graph.importTexture(m_rings[0].textures[slot].Get(), monitorDesc,
                                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Program monitor");
    const RGHandle previewMonitor = graph.importTexture(m_rings[1].textures[slot].Get(), monitorDesc,
                                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Preview monitor");
    const RGTextureDesc canvasDesc{m_ringWidth, m_ringHeight, kCanvasFormat};
    Compositor::Targets targets;
    targets.program = graph.createTexture(canvasDesc, "Program");
    if (state.previewEnabled)
        targets.preview = graph.createTexture(canvasDesc, "Preview");

    SourceFrameContext frame{*m_context, list, graph, *m_pipelines, m_context->pendingFrameFenceValue(), time};
    const auto lookup = [&sources](SourceId id) -> Source * {
        const auto found = sources.find(id);
        return found == sources.end() ? nullptr : found->second.get();
    };
    m_compositor.beginFrame();
    /* The monitors are SDR: HDR sources are tone mapped in this canvas. */
    m_compositor.buildCanvas(frame, state, view, targets, m_ringWidth, m_ringHeight, lookup, true);
    addMonitorPass(graph, targets.program, programMonitor);
    if (targets.preview.valid())
        addMonitorPass(graph, targets.preview, previewMonitor);
    ThumbSlot *thumbSlot = addThumbnailPass(graph, frame, state, view, lookup);

    /* Encoders: each feed (canvas or source, at a size) is rendered once and
     * converted to the colour format of every sink that takes it. The viewed canvas at
     * monitor size reuses the program monitor's frame. */
    std::vector<std::shared_ptr<media::VideoFrameSink>> sinks;
    {
        std::lock_guard lock(m_sinkMutex);
        sinks = m_sinks;
    }
    /* SDR outputs get HDR sources tone mapped, HDR outputs as they are:
     * the same feed is composited once for each kind it is needed in. */
    struct FeedKey {
        media::VideoFeed feed;
        std::uint32_t width, height;
        bool sdr;
        auto operator<=>(const FeedKey &) const = default;
    };
    std::map<FeedKey, RGHandle> feeds;
    std::vector<media::VideoFrameSink *> drawnSinks;
    for (const auto &sink : sinks) {
        ID3D12Resource *texture = sink->beginFrame(time);
        if (!texture)
            continue;
        const D3D12_RESOURCE_DESC desc = texture->GetDesc();
        const media::VideoColor color = sink->color();
        const FeedKey key{sink->feed(), std::uint32_t(desc.Width), std::uint32_t(desc.Height),
                          !media::is_hdr(color)};
        auto found = feeds.find(key);
        if (found == feeds.end()) {
            RGHandle handle;
            if (key.sdr && key.feed.kind == media::VideoFeed::Kind::Canvas && CanvasId(key.feed.id) == view &&
                key.width == m_ringWidth && key.height == m_ringHeight) {
                handle = targets.program;
            } else {
                handle = graph.createTexture({key.width, key.height, kCanvasFormat}, "Feed");
                if (key.feed.kind == media::VideoFeed::Kind::Canvas)
                    m_compositor.buildCanvas(frame, state, CanvasId(key.feed.id), {handle, {}}, key.width,
                                             key.height, lookup, key.sdr);
                else
                    m_compositor.buildSource(frame, SourceId(key.feed.id), handle, key.width, key.height, lookup,
                                             key.sdr);
            }
            found = feeds.emplace(key, handle).first;
        }
        const RGHandle input = graph.importTexture(
            texture, {key.width, key.height, media::is_10bit(color) ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12},
            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON, "Encoder input");
        addConversionPass(graph, found->second, input, color, key.width, key.height);
        drawnSinks.push_back(sink.get());
    }
    graph.execute(list);
    if (thumbSlot) {
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = thumbSlot->texture.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = thumbSlot->readback.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint.Footprint = {kSdrFormat, thumbSlot->width, thumbSlot->height, 1,
                                                 thumbSlot->rowPitch};
        list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    }

    m_context->endGpuTimer(list);
    const std::uint64_t fence = m_context->endFrame();
    if (thumbSlot) {
        thumbSlot->fence = fence;
        thumbSlot->pending = true;
    }
    for (const auto &[signal, value] : frame.afterSubmit)
        m_context->queue()->Signal(signal.Get(), value);
    m_pool->endFrame(fence);
    for (media::VideoFrameSink *sink : drawnSinks)
        sink->endFrame(m_context->frameFence(), fence);

    /* Published after submission, with the fence value the interface's
     * queue waits for before sampling. */
    {
        std::lock_guard lock(m_ringMutex);
        m_slotStates[slot].producedValue = fence;
        m_latestSlot = slot;
    }
    ++m_serial;

    const double cpuMs = double(qpc() - cpuStart) * 1000.0 / double(m_tickFrequency);
    std::lock_guard lock(m_statsMutex);
    m_stats.cpuFrameMs = m_stats.cpuFrameMs * 0.9 + cpuMs * 0.1;
    m_stats.gpuFrameMs = m_context->lastGpuFrameMs();
    m_stats.gpuFrameMsTotal += m_stats.gpuFrameMs;
    m_stats.gpuFrameMsMax = std::max(m_stats.gpuFrameMsMax, m_stats.gpuFrameMs);
    m_stats.passes = graph.passCount();
    m_stats.executedPasses = graph.executedPassCount();
    m_stats.pooledTextures = m_pool->size();
    ++m_stats.frames;
}

void Engine::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster render");
    /* Capture sources create WinRT objects on this thread when they retry. */
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
    }
    /* MMCSS: the scheduler treats the render thread like audio/video. */
    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Games", &taskIndex);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

    /* Tick k falls at origin + k * frequency / fps, computed exactly: a
     * truncated per-frame period (10 MHz / 60 = 166666) runs fast by
     * 4 ppm, which over minutes makes two ticks round to one timestamp. */
    long long origin = qpc();
    long long tick = 0;
    std::uint32_t tickFps = 0;
    long long next = origin;
    long long fpsWindowStart = next;
    std::uint64_t fpsWindowFrames = 0;
    std::uint64_t trimCounter = 0;

    while (m_running) {
        std::shared_ptr<const RenderState> state;
        {
            std::lock_guard lock(m_stateMutex);
            state = m_state;
        }
        static const RenderState kEmpty{};
        const RenderState &current = state ? *state : kEmpty;
        const std::uint32_t fps = std::max<std::uint32_t>(1, current.canvas.fps);
        if (fps != tickFps) {
            origin = next;
            tick = 0;
            tickFps = fps;
            m_gridOrigin.store(origin);
            m_gridFps.store(fps);
            /* A running title server follows the new grid. */
            std::shared_ptr<MotionLink> motion;
            {
                std::lock_guard lock(m_motionMutex);
                motion = m_motion;
            }
            if (motion)
                motion->setGrid(tickGrid());
        }

        const long long frameStart = qpc();
        try {
            /* The nominal time of the tick, not the time the thread woke:
             * encoders stamp frames with it. */
            renderFrame(current, media::seconds_from_qpc(next));
            updateTitleAudio(current);
        } catch (const std::exception &) {
            /* A failed frame (device removed, out of memory) is skipped;
             * stats show the drop. */
            std::lock_guard lock(m_statsMutex);
            ++m_stats.lateFrames;
        }
        ++fpsWindowFrames;
        if (++trimCounter % 600 == 0)
            m_pool->trim();

        const long long now = qpc();
        if (now - fpsWindowStart >= m_tickFrequency) {
            std::lock_guard lock(m_statsMutex);
            m_stats.fps = double(fpsWindowFrames) * double(m_tickFrequency) / double(now - fpsWindowStart);
            fpsWindowStart = now;
            fpsWindowFrames = 0;
        }

        /* Fixed cadence; when a frame runs late, skip the missed ticks
         * instead of rushing to catch up. */
        const auto tickTime = [&](long long k) { return origin + k * m_tickFrequency / tickFps; };
        next = tickTime(++tick);
        if (now > next) {
            const long long target = (now - origin) * tickFps / m_tickFrequency + 1;
            const long long missed = target - tick;
            tick = target;
            next = tickTime(tick);
            /* Long stalls are rare and worth a line: which tick, how long the
             * frame itself took, and how many ticks were lost. */
            if (missed > 1)
                std::fprintf(stderr, "[engine] %.3f s: %lld ticks missed (frame took %.1f ms)\n",
                             media::seconds_from_qpc(frameStart), missed,
                             double(now - frameStart) * 1000.0 / double(m_tickFrequency));
            std::lock_guard lock(m_statsMutex);
            m_stats.lateFrames += std::uint64_t(missed);
        }
        const long long wait = next - qpc();
        if (wait > 0 && timer) {
            LARGE_INTEGER due;
            due.QuadPart = -(wait * 10'000'000 / m_tickFrequency); /* relative, 100 ns units */
            SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0);
            WaitForSingleObject(timer, INFINITE);
        }
    }

    m_context->waitForGpu();
    if (timer)
        CloseHandle(timer);
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
}

} // namespace flux::broadcaster::engine
