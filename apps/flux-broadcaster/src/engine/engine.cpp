#include "engine.h"

#include "sources/camera-source.h"
#include "sources/generator-sources.h"
#include "sources/graphics-capture-source.h"
#include "sources/image-source.h"

#include <avrt.h>

#include <algorithm>
#include <cmath>

namespace flux::broadcaster::engine {

namespace {

long long qpc()
{
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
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
    m_pipelines = std::make_unique<CompositorPipelines>(m_context->device(), DXGI_FORMAT_R8G8B8A8_UNORM);
    m_pool = std::make_unique<TexturePool>(*m_context);
    throw_if_failed(m_context->device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_interfaceFence)),
                    "CreateFence (interface)");

    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    m_tickFrequency = frequency.QuadPart;
    m_epochTicks = qpc();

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
    return double(qpc() - m_epochTicks) / double(m_tickFrequency);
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
                                                             setting(settings, "cursor", "1") == "1");
            break;
        case SourceKind::Camera:
            source = std::make_shared<CameraSource>(*m_context, setting(settings, "device"));
            break;
        case SourceKind::Image:
            source = std::make_shared<ImageSource>(setting(settings, "path"));
            break;
        }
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

std::string Engine::sourceStatus(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    return found == m_sources.end() ? std::string("Missing") : found->second->status();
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
            clear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            clear.Color[3] = 1.0f;
            texture = create_texture_2d(m_context->device(), canvas.width, canvas.height, DXGI_FORMAT_R8G8B8A8_UNORM,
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
}

void Engine::renderFrame(const RenderState &state, double time)
{
    ensureOutputs(state.canvas);

    {
        std::lock_guard lock(m_sourceMutex);
        for (auto &source : m_pendingDestroy)
            m_graveyard.emplace_back(std::move(source), m_context->pendingFrameFenceValue());
        m_pendingDestroy.clear();
    }
    std::erase_if(m_graveyard, [&](const auto &entry) { return entry.second <= m_context->completedFrameValue(); });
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
    const RGTextureDesc outputDesc{m_ringWidth, m_ringHeight, DXGI_FORMAT_R8G8B8A8_UNORM};
    Compositor::Targets targets;
    targets.program = graph.importTexture(m_rings[0].textures[slot].Get(), outputDesc,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Program");
    targets.preview = graph.importTexture(m_rings[1].textures[slot].Get(), outputDesc,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Preview");

    SourceFrameContext frame{*m_context, list, graph, *m_pipelines, m_context->pendingFrameFenceValue(), time};
    m_compositor.build(frame, state, [&sources](SourceId id) -> Source * {
        const auto found = sources.find(id);
        return found == sources.end() ? nullptr : found->second.get();
    }, targets);
    graph.execute(list);

    m_context->endGpuTimer(list);
    const std::uint64_t fence = m_context->endFrame();
    m_pool->endFrame(fence);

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

    long long next = qpc();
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
        const long long period = m_tickFrequency / std::max<std::uint32_t>(1, current.canvas.fps);

        try {
            renderFrame(current, clock());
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
        next += period;
        if (now > next) {
            const long long missed = (now - next) / period + 1;
            next += missed * period;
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
