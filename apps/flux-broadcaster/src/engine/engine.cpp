#include "engine.h"

#include "nvidia-vfx.h"
#include "plugins/video-filters.h"

#include "media/media-clock.h"
#include "sources/browser-source.h"
#include "sources/whip-source.h"
#include "sources/audio-source.h"
#include "sources/camera-source.h"
#include "sources/generator-sources.h"
#include "sources/game-capture-source.h"
#include "sources/graphics-capture-source.h"
#include "sources/image-source.h"
#include "sources/virtual-set-source.h"
#include "sources/scene-source.h"
#include "sources/slideshow-source.h"
#include "sources/media-source.h"
#include "sources/ndi-source.h"
#include "plugins/plugin-manager.h"
#include "sources/title-source.h"

#include <flux-render/shader-progress.h>

#include <avrt.h>

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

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
    m_reaper = std::thread([this] { reap(); });
}

Engine::~Engine()
{
    stop();
    m_context->waitForGpu();
    PluginVideoFilters::instance().clear();
    NvidiaVideoEffects::instance().clear();
    {
        std::lock_guard lock(m_reaperMutex);
        m_reaperStop = true;
    }
    m_reaperWake.notify_all();
    if (m_reaper.joinable())
        m_reaper.join();
    std::lock_guard lock(m_sourceMutex);
    m_sources.clear();
    m_pendingDestroy.clear();
    m_graveyard.clear();
}

void Engine::reap()
{
    for (;;) {
        std::vector<std::shared_ptr<Source>> batch;
        {
            std::unique_lock lock(m_reaperMutex);
            m_reaperWake.wait(lock, [&] { return m_reaperStop || !m_reaperQueue.empty(); });
            if (m_reaperQueue.empty())
                return;
            batch.swap(m_reaperQueue);
        }
        /* Here, outside the lock: the destructors may take a while. */
        batch.clear();
    }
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

/* "#RRGGBB" or "#AARRGGBB". */
std::uint32_t argb(const std::string &text, std::uint32_t fallback)
{
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#')
        return fallback;
    const std::uint32_t value = std::uint32_t(std::strtoul(text.c_str() + 1, nullptr, 16));
    return text.size() == 7 ? value | 0xFF000000u : value;
}

/* Keys: subtitle...; see the source settings window. */
SubtitleSettings subtitle_settings(const SourceSettings &settings)
{
    SubtitleSettings s;
    const auto flag = [&](const char *key, bool fallback) { return setting(settings, key, fallback ? "1" : "0") == "1"; };
    const auto number = [&](const char *key, double fallback) {
        const std::string value = setting(settings, key);
        return value.empty() ? fallback : std::atof(value.c_str());
    };
    s.show = flag("subtitles", true);
    s.autoLoad = flag("subtitleAuto", true);
    s.file = setting(settings, "subtitleFile");
    s.encoding = setting(settings, "subtitleEncoding", "auto");
    s.embedded = flag("subtitleEmbedded", true);
    s.track = std::max(0, int(number("subtitleTrack", 0)));
    s.font = setting(settings, "subtitleFont", "Arial");
    s.size = number("subtitleSize", s.size);
    s.bold = flag("subtitleBold", false);
    s.italic = flag("subtitleItalic", false);
    s.color = argb(setting(settings, "subtitleColor"), s.color);
    s.outlineColor = argb(setting(settings, "subtitleOutlineColor"), s.outlineColor);
    s.outline = number("subtitleOutline", s.outline);
    s.shadow = flag("subtitleShadow", false);
    s.box = flag("subtitleBox", false);
    s.boxColor = argb(setting(settings, "subtitleBoxColor"), s.boxColor);
    s.vertical = setting(settings, "subtitleVertical", "bottom");
    s.align = setting(settings, "subtitleAlign", "center");
    s.marginV = number("subtitleMarginV", s.marginV);
    s.marginH = number("subtitleMarginH", s.marginH);
    s.lineSpacing = number("subtitleLineSpacing", 1.0);
    s.delay = number("subtitleDelayMs", 0) / 1000.0;
    s.fileStyles = flag("subtitleFileStyles", true);
    return s;
}

MediaSettings media_settings(const SourceSettings &settings)
{
    MediaSettings media;
    media.subtitles = subtitle_settings(settings);
    media.path = setting(settings, "path");
    media.loop = setting(settings, "loop", "1") == "1";
    media.hardware = setting(settings, "hardware", "1") == "1";
    media.preload = setting(settings, "preload", "1") == "1";
    media.decodeToMemory = setting(settings, "decodeToMemory", "0") == "1";
    const std::string streams = setting(settings, "streams", "both");
    media.skipVideo = streams == "audio";
    media.skipAudio = streams == "video";
    media.restartOnActive = setting(settings, "restartOnActive", "1") == "1";
    media.closeWhenInactive = setting(settings, "closeWhenInactive", "0") == "1";
    const std::string start = setting(settings, "start", "always");
    media.start = start == "program"      ? MediaStart::WithProgram
                  : start == "point"      ? MediaStart::AtTransitionPoint
                  : start == "transition" ? MediaStart::AfterTransition
                                          : MediaStart::Always;
    media.bufferSeconds = std::atof(setting(settings, "bufferMs", "200").c_str()) / 1000.0;
    media.speed = std::atof(setting(settings, "speed", "100").c_str()) / 100.0;
    media.keepPitch = setting(settings, "keepPitch", "1") == "1";
    const std::string blend = setting(settings, "frameBlend", "off");
    media.frameBlend = blend == "blend"    ? FrameBlend::Blend
                       : blend == "smooth" ? FrameBlend::Smooth
                                           : FrameBlend::Off;
    media.in = std::atof(setting(settings, "in", "0").c_str());
    media.out = std::atof(setting(settings, "out", "0").c_str());
    /* The playlist: one entry a line; two or more make one. An entry that
     * plays a section only has its In and Out after the path, in seconds,
     * each behind a tab (Out 0: to the end). */
    {
        const std::string list = setting(settings, "playlist");
        std::size_t from = 0;
        while (from <= list.size()) {
            std::size_t to = list.find('\n', from);
            if (to == std::string::npos)
                to = list.size();
            std::string entry = list.substr(from, to - from);
            while (!entry.empty() && (entry.back() == '\r' || entry.back() == ' '))
                entry.pop_back();
            if (!entry.empty()) {
                MediaItem item;
                if (const std::size_t tab = entry.find('\t'); tab != std::string::npos) {
                    const std::size_t second = entry.find('\t', tab + 1);
                    item.in = std::atof(entry.c_str() + tab + 1);
                    item.out = second == std::string::npos ? 0.0 : std::atof(entry.c_str() + second + 1);
                    entry.resize(tab);
                }
                item.path = std::move(entry);
                media.playlist.push_back(std::move(item));
            }
            from = to + 1;
        }
        if (media.playlist.size() < 2)
            media.playlist.clear();
        else
            media.path = media.playlist.front().path;
    }
    const std::string mode = setting(settings, "playlistMode", "loop");
    media.playlistMode = mode == "once"      ? PlaylistMode::Once
                         : mode == "shuffle" ? PlaylistMode::Shuffle
                         : mode == "repeat"  ? PlaylistMode::RepeatOne
                         : mode == "manual"  ? PlaylistMode::Manual
                                             : PlaylistMode::Loop;
    return media;
}

/* Keys: device, audio; mode ("custom", else automatic) with resolution
 * ("1920x1080"), fps ("canvas", "highest" or a rate) and videoFormat;
 * colorSpace ("601", "709"), colorRange ("partial", "full"), flipV, buffering
 * ("own") and closeWhenInactive. */
CameraSettings camera_settings(const SourceSettings &settings)
{
    CameraSettings camera;
    camera.id = setting(settings, "device");
    camera.audio = setting(settings, "audio", "auto");
    camera.custom = setting(settings, "mode") == "custom";
    if (camera.custom) {
        unsigned width = 0, height = 0;
        if (sscanf_s(setting(settings, "resolution").c_str(), "%ux%u", &width, &height) == 2) {
            camera.width = width;
            camera.height = height;
        }
        const std::string fps = setting(settings, "fps", "canvas");
        camera.fps = fps == "canvas" ? -1.0 : std::max(0.0, std::atof(fps.c_str()));
        camera.format = setting(settings, "videoFormat");
    }
    camera.yuv = (setting(settings, "colorRange") == "full" ? kYuvFullRange : 0u) |
                 (setting(settings, "colorSpace") == "601" ? kYuvBt601 : 0u) |
                 (setting(settings, "flipV") == "1" ? kYuvFlipped : 0u);
    camera.onItsOwn = setting(settings, "buffering") == "own";
    camera.closeWhenInactive = setting(settings, "closeWhenInactive") == "1";
    return camera;
}

} // namespace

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

void Engine::addMonitorPass(RenderGraph &graph, RGHandle canvas, RGHandle monitor, bool keepAlpha, bool sceneFeed)
{
    const CompositorPipelines &pipelines = *m_pipelines;
    graph.addPass("Monitor", [canvas, monitor, keepAlpha, sceneFeed, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        const RGTextureDesc &desc = pass.desc(monitor);
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(monitor);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(desc.width), float(desc.height), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, LONG(desc.width), LONG(desc.height)};
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootSignature(pipelines.rootSignature());
        list->SetPipelineState(pipelines.get(sceneFeed   ? Pipeline::SceneFeed
                                             : keepAlpha ? Pipeline::MonitorAlpha
                                                         : Pipeline::Monitor));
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

RGHandle Engine::addScalePass(RenderGraph &graph, RGHandle picture, std::uint32_t width, std::uint32_t height)
{
    const RGHandle scaled = graph.createTexture({width, height, kCanvasFormat}, "Scaled canvas");
    const CompositorPipelines &pipelines = *m_pipelines;
    graph.addPass("Scale", [picture, scaled, width, height, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(scaled);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, LONG(width), LONG(height)};
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootSignature(pipelines.rootSignature());
        list->SetPipelineState(pipelines.get(Pipeline::Downscale));
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({pass.srv(picture), pass.srv(picture)}));
        DrawConstants constants = full_target_constants();
        constants.params[0] = float(width);
        constants.params[1] = float(height);
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(constants) / 4,
                                            &constants, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4, 1, 0, 0);
    }).read(picture).write(scaled);
    return scaled;
}

namespace {

/* An output of width x height can be scaled from the canvas composited at
 * its own size: the same shape (within the rounding to even sizes). */
bool same_shape(const Canvas &canvas, std::uint32_t width, std::uint32_t height)
{
    if (!canvas.width || !canvas.height || !width || !height)
        return false;
    return std::abs(double(width) / height - double(canvas.width) / canvas.height) <
           2.0 / std::min(height, canvas.height);
}

} // namespace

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
                                                             setting(settings, "captureFormat", "auto"),
                                                             setting(settings, "audio", "1") == "1");
            break;
        case SourceKind::GameCapture:
            source = std::make_shared<GameCaptureSource>(bridge(), setting(settings, "target"),
                                                         setting(settings, "compatible", "1") == "1",
                                                         setting(settings, "audio", "1") == "1", canvas().fps);
            break;
        case SourceKind::Camera:
            source = std::make_shared<CameraSource>(*m_context, camera_settings(settings));
            break;
        case SourceKind::AudioInput:
        case SourceKind::AudioOutput:
        case SourceKind::AudioApplication:
            source = std::make_shared<AudioSource>(kind, setting(settings, "device"), setting(settings, "asioChannels", "1-2"));
            break;
        case SourceKind::Media: {
            source = std::make_shared<MediaSource>(media_settings(settings), m_context.get());
            break;
        }
        case SourceKind::Ndi:
            source = std::make_shared<NdiSource>(setting(settings, "device"), setting(settings, "bandwidth") == "lowest",
                                                 std::atof(setting(settings, "bufferMs", "100").c_str()) / 1000.0);
            break;
        case SourceKind::Browser: {
            BrowserSettings browser;
            browser.url = setting(settings, "url");
            browser.width = std::uint32_t(std::max(0, std::atoi(setting(settings, "width", "1920").c_str())));
            browser.height = std::uint32_t(std::max(0, std::atoi(setting(settings, "height", "1080").c_str())));
            browser.css = setting(settings, "css");
            browser.audio = setting(settings, "audio", "mixer");
            browser.refreshOnAir = setting(settings, "refreshOnAir", "0") == "1";
            browser.profile = setting(settings, "profile");
            source = std::make_shared<BrowserSource>(bridge(), std::move(browser));
            break;
        }
        case SourceKind::WhipInput: {
            WhipSettings whip;
            whip.name = setting(settings, "name");
            whip.token = setting(settings, "token");
            whip.port = std::uint16_t(std::clamp(std::atoi(setting(settings, "port", "8190").c_str()), 1, 65535));
            whip.bufferSeconds = std::atof(setting(settings, "bufferMs", "150").c_str()) / 1000.0;
            source = std::make_shared<WhipSource>(std::move(whip));
            break;
        }
        case SourceKind::Image:
            source = std::make_shared<ImageSource>(setting(settings, "path"));
            break;
        case SourceKind::VirtualSet:
            source = std::make_shared<VirtualSetSource>(*m_context, settings);
            break;
        case SourceKind::Scene:
            source = std::make_shared<SceneSource>(SceneId(std::strtoull(setting(settings, "scene", "0").c_str(), nullptr, 10)));
            break;
        case SourceKind::Slideshow:
            source = std::make_shared<SlideshowSource>(slideshow_settings(settings));
            break;
        case SourceKind::Plugin:
            source = std::make_shared<PluginSource>(setting(settings, "plugin"), settings);
            break;
        case SourceKind::Title: {
            auto title = std::make_shared<TitleSource>(*m_context, motion(), setting(settings, "title"),
                                                      setting(settings, "format") == "portrait");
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

void Engine::configureVirtualSet(SourceId id, const SourceSettings &settings, const render::CameraClock &clock)
{
    if (const auto set = std::dynamic_pointer_cast<VirtualSetSource>(source(id)))
        set->configure(settings, clock);
}

SourceId Engine::reserveSourceId(SourceId id)
{
    std::lock_guard lock(m_sourceMutex);
    if (id == 0 || m_sources.count(id))
        id = m_nextSourceId;
    m_nextSourceId = std::max(m_nextSourceId, id + 1);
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

int Engine::startingSources() const
{
    std::map<SourceId, std::shared_ptr<Source>> sources;
    {
        std::lock_guard lock(m_sourceMutex);
        sources = m_sources;
    }
    return int(std::count_if(sources.begin(), sources.end(),
                             [](const auto &entry) { return entry.second->starting(); }));
}

std::string Engine::sourceStatus(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    if (found == m_sources.end())
        return "Missing";
    std::string status = found->second->status();
    const SourceHealth health = found->second->health();
    if (health.level != HealthLevel::Ok && !health.message.empty())
        status += " · " + health.message;
    return status;
}

SourceHealth Engine::sourceHealth(SourceId id) const
{
    std::lock_guard lock(m_sourceMutex);
    const auto found = m_sources.find(id);
    return found == m_sources.end() ? SourceHealth{} : found->second->health();
}

void Engine::setTitleScope(const std::string &scope)
{
    std::shared_ptr<MotionLink> old;
    {
        std::lock_guard lock(m_motionMutex);
        const std::wstring wide(winrt::to_hstring(scope));
        if (wide == m_titleScope)
            return;
        m_titleScope = wide;
        old = std::move(m_motion);
    }
    /* The server saves its store as it quits. */
    if (old)
        old->retire();
}

void Engine::setMotionRayTracing(bool on)
{
    std::lock_guard lock(m_motionMutex);
    m_motionRayTracing = on;
    if (m_motion)
        m_motion->setRayTracing(on);
}

void Engine::setRayReconstruction(bool on)
{
    VirtualSetSource::setRayReconstruction(on);
    std::lock_guard lock(m_motionMutex);
    m_rayReconstruction = on;
    if (m_motion)
        m_motion->setRayReconstruction(on);
}

void Engine::setUpscaling(flux::render::Upscaler upscaler, flux::render::UpscaleQuality quality)
{
    VirtualSetSource::setUpscaling(upscaler, quality);
    std::lock_guard lock(m_motionMutex);
    m_upscaling = {int(upscaler), int(quality)};
    if (m_motion)
        m_motion->setUpscaling(m_upscaling.first, m_upscaling.second);
}

void Engine::setRayPasses(int passes)
{
    std::lock_guard lock(m_motionMutex);
    m_rayPasses = passes;
    if (m_motion)
        m_motion->setRayPasses(passes);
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
        m_motion->setScope(m_titleScope);
        m_motion->setRayTracing(m_motionRayTracing);
        m_motion->setRayReconstruction(m_rayReconstruction);
        m_motion->setUpscaling(m_upscaling.first, m_upscaling.second);
        m_motion->setRayPasses(m_rayPasses);
        m_motion->setGrid(tickGrid());
    }
    return m_motion;
}

void *Engine::rendererProcess()
{
    std::lock_guard lock(m_motionMutex);
    return m_motion ? m_motion->duplicateProcess() : nullptr;
}

/* A source's sound is heard while it is in the program: a visible layer of
 * the program scene, on any canvas. During a transition the sound of what
 * only the old scene has fades out and what only the new one has fades in,
 * as the transition's sound is set; what both have stays (but for a stinger
 * with a time of its own for its sound: TransitionLevels). The same happens
 * in the preview when the scenes are to swap after the transition. */
void Engine::updateOnAir(const RenderState &state, double time)
{
    /* The scenes that scene sources show: what a scene source's scene holds
     * is where the scene source is. */
    std::map<SourceId, SceneId> sceneSources;
    {
        std::lock_guard lock(m_sourceMutex);
        for (const auto &[id, source] : m_sources)
            if (const auto *scene = dynamic_cast<const SceneSource *>(source.get()))
                sceneSources[id] = scene->scene();
    }
    /* A set seen from another of its cameras plays and sounds, but its own
     * picture is not drawn unless some layer shows that too. */
    std::set<SourceId> drawn, elsewhere;
    const auto shown = [&](SceneId root) {
        std::set<SourceId> sources;
        std::set<SceneId> visited;
        std::vector<SceneId> pending{root};
        while (!pending.empty()) {
            const SceneId id = pending.back();
            pending.pop_back();
            if (!visited.insert(id).second)
                continue;
            const auto add = [&](const std::vector<Layer> &layers) {
                for (const Layer &layer : layers) {
                    if (!layer.drawn(time))
                        continue;
                    sources.insert(layer.source);
                    if (layer.view)
                        sources.insert(layer.view);
                    (layer.view ? elsewhere : drawn).insert(layer.source);
                    if (const auto nested = sceneSources.find(layer.source); nested != sceneSources.end())
                        pending.push_back(layer.shownScene ? layer.shownScene : nested->second);
                }
            };
            if (const Scene *scene = state.find(id)) {
                add(scene->layers);
                for (const auto &[canvas, layers] : scene->canvasLayers)
                    add(layers);
            }
        }
        return sources;
    };
    const double progress = state.transitionProgress(time);
    const bool moving = progress < 1.0;
    const TransitionLevels levels = transition_levels(state.transition, progress);
    const bool pastPoint = progress >= transition_point(state.transition);
    const OnAir entering = pastPoint ? OnAir::PastPoint : OnAir::Entering;
    std::set<SourceId> program = shown(state.program);
    std::set<SourceId> leaving = moving ? shown(state.transition.from) : std::set<SourceId>{};
    const bool swaps = state.transitionActive && state.previewAfter && state.previewAfter != state.preview;
    std::set<SourceId> preview = state.previewEnabled ? shown(state.preview) : std::set<SourceId>{};
    std::set<SourceId> previewNext = state.previewEnabled && swaps ? shown(state.previewAfter) : preview;
    const auto level = [&](bool before, bool after) {
        return before && after ? levels.both : before ? levels.out : after ? levels.in : 0.0f;
    };

    /* A projected scene keeps its media open and running, as the preview does. */
    std::set<SourceId> projected;
    {
        std::vector<SceneId> scenes;
        {
            std::lock_guard lock(m_ringMutex);
            for (const auto &[id, projector] : m_projectors)
                if (projector->spec.kind == ProjectorSpec::Kind::Scene)
                    scenes.push_back(projector->spec.scene);
        }
        for (const SceneId scene : scenes)
            projected.merge(shown(scene));
    }

    /* A scene shown in a title's Scene Mask is where the title is: on the
     * program while the title is cued there, else kept open. */
    std::map<SceneId, std::vector<SourceId>> feeds;
    {
        std::lock_guard lock(m_feedMutex);
        feeds = m_feedUsers;
    }

    /* What the downstream keyer holds is on the program too, as loud as it
     * shows. */
    std::map<SourceId, float> keyed;
    for (const DownstreamKey &key : state.keys) {
        const float shows = key.level(time);
        if (shows <= 0.0f && key.to <= 0.0f)
            continue;
        const std::set<SourceId> in = key.scene ? shown(key.scene) : std::set<SourceId>{key.source};
        if (!key.scene)
            drawn.insert(key.source);
        for (const SourceId id : in)
            keyed[id] = std::max(keyed[id], shows);
    }

    /* A title in a source preview (the source settings, the sources dock)
     * is shown too: the title server draws only titles in use. So is a file
     * that is closed while nothing shows it. */
    std::vector<SourceId> previewed;
    {
        std::lock_guard lock(m_previewMutex);
        previewed = m_previewIds;
    }
    const auto isPreviewed = [&](SourceId id) {
        return std::find(previewed.begin(), previewed.end(), id) != previewed.end();
    };

    /* The 9:16 designs run only while a tall canvas is looked at or sent. */
    bool tall = false;
    if (!state.tallViews.empty()) {
        const auto isTall = [&](CanvasId id) {
            const Canvas size = state.canvasSize(state.hasCanvas(id) ? id : kMainCanvas);
            return size.height > size.width;
        };
        tall = isTall(state.viewCanvas);
        {
            std::lock_guard lock(m_sinkMutex);
            for (const auto &sink : m_sinks) {
                const media::VideoFeed feed = sink->feed();
                tall = tall || (feed.kind == media::VideoFeed::Kind::Canvas && isTall(CanvasId(feed.id)));
            }
        }
        std::lock_guard lock(m_ringMutex);
        for (const auto &[id, projector] : m_projectors)
            tall = tall || (projector->spec.kind != ProjectorSpec::Kind::Scene && isTall(projector->spec.canvas));
    }
    if (tall)
        for (const auto &[base, view] : state.tallViews) {
            for (std::set<SourceId> *set : {&program, &leaving, &preview, &previewNext, &projected, &drawn})
                if (set->count(base))
                    set->insert(view);
            if (const auto found = keyed.find(base); found != keyed.end())
                keyed[view] = found->second;
        }

    std::lock_guard lock(m_sourceMutex);
    /* Inputs nest (a camera view in a window, pictures in that set): a few
     * rounds reach the innermost. */
    for (int round = 0; round < 3; ++round) {
        /* The scenes standing inside a virtual set are where the set is. */
        for (const auto &[id, source] : m_sources) {
            const auto *set = dynamic_cast<const VirtualSetSource *>(source.get());
            if (!set)
                continue;
            for (const SceneId scene : set->inputScenes()) {
                const std::set<SourceId> in = shown(scene);
                if (program.count(id) || keyed.count(id))
                    program.insert(in.begin(), in.end());
                if (leaving.count(id))
                    leaving.insert(in.begin(), in.end());
                if (preview.count(id))
                    preview.insert(in.begin(), in.end());
                if (previewNext.count(id))
                    previewNext.insert(in.begin(), in.end());
                if (projected.count(id))
                    projected.insert(in.begin(), in.end());
            }
        }
        for (const auto &[scene, users] : feeds) {
            bool onProgram = false, wasOnProgram = false, onPreview = false, nextOnPreview = false;
            /* A title shown nowhere keeps nothing running: its windows (set
             * cameras, live scenes) would be drawn every frame for nobody. */
            bool shownSomewhere = false;
            for (const SourceId user : users) {
                shownSomewhere = shownSomewhere || program.count(user) || keyed.count(user) || leaving.count(user) ||
                                 preview.count(user) || previewNext.count(user) || projected.count(user) ||
                                 isPreviewed(user);
                const auto found = m_sources.find(user);
                const auto *title =
                    found == m_sources.end() ? nullptr : dynamic_cast<const TitleSource *>(found->second.get());
                if (!title)
                    continue;
                const MotionCueStatus cue = title->cueStatus();
                onProgram = onProgram || ((program.count(user) || keyed.count(user)) && (cue.active || cue.pending));
                wasOnProgram = wasOnProgram || (leaving.count(user) && (cue.active || cue.pending));
                onPreview = onPreview || preview.count(user);
                nextOnPreview = nextOnPreview || previewNext.count(user);
            }
            std::set<SourceId> inScene = shown(scene);
            if (onPreview)
                preview.insert(inScene.begin(), inScene.end());
            if (nextOnPreview)
                previewNext.insert(inScene.begin(), inScene.end());
            if (onProgram)
                program.insert(inScene.begin(), inScene.end());
            if (wasOnProgram)
                leaving.insert(inScene.begin(), inScene.end());
            if (shownSomewhere)
                projected.merge(inScene);
        }
    }
    const bool waits = sources_held();
    for (const auto &[id, source] : m_sources) {
        if (!source)
            continue;
        const bool in = program.count(id) > 0, out = leaving.count(id) > 0;
        const auto key = keyed.find(id);
        const bool held = key != keyed.end();
        /* A stinger's video plays while its transition runs; it is kept open
         * the rest of the time. */
        if (std::find(state.stingers.begin(), state.stingers.end(), id) != state.stingers.end()) {
            const bool plays = moving && state.transition.media == id;
            source->presence()->program.set(time, plays ? 1.0f - state.black(time) : 0.0f);
            source->presence()->preview.set(time, 0.0f);
            source->setOnAir(plays ? OnAir::On : OnAir::Off, time);
            source->setInUse(true);
            continue;
        }
        source->presence()->program.set(time, waits ? 0.0f
                                                    : std::max(moving ? level(out, in) : in ? 1.0f : 0.0f,
                                                               held ? key->second : 0.0f) * (1.0f - state.black(time)));
        const bool cued = preview.count(id) > 0, cuedNext = previewNext.count(id) > 0;
        source->presence()->preview.set(time, waits ? 0.0f : swaps ? level(cued, cuedNext) : cued ? 1.0f : 0.0f);
        /* What leaves goes on until it is gone: its sound goes out with the
         * transition. */
        source->setOnAir(waits ? OnAir::Off : held || out || (in && !moving) ? OnAir::On : in ? entering : OnAir::Off, time);
        const bool pictured = drawn.count(id) || !elsewhere.count(id);
        source->setInUse((pictured && (held || in || out || cued || cuedNext ||
                                       projected.count(id) > 0)) ||
                         ((source->kind() == SourceKind::Title || source->kind() == SourceKind::Media ||
                           source->kind() == SourceKind::Camera) &&
                          isPreviewed(id)));
    }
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

std::vector<MotionTitle> Engine::motionRowUpdates()
{
    std::lock_guard lock(m_motionMutex);
    return m_motion ? m_motion->takeRowUpdates() : std::vector<MotionTitle>{};
}

std::vector<MotionTitle> Engine::motionTitles(std::string *error)
{
    return motion()->titles(15000, error);
}

bool Engine::cueTitle(SourceId id, bool on, int row, bool reload)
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
        title->cue(row, reload);
    else
        title->uncue();
    return true;
}

bool Engine::updateMediaSettings(SourceId id, const SourceSettings &settings)
{
    std::shared_ptr<Source> source;
    {
        std::lock_guard lock(m_sourceMutex);
        const auto found = m_sources.find(id);
        if (found != m_sources.end())
            source = found->second;
    }
    auto media = std::dynamic_pointer_cast<MediaSource>(source);
    if (!media)
        return false;
    media->apply(media_settings(settings));
    return true;
}

bool Engine::updateCameraSettings(SourceId id, const SourceSettings &settings)
{
    const auto camera = std::dynamic_pointer_cast<CameraSource>(source(id));
    if (camera)
        camera->apply(camera_settings(settings));
    return camera != nullptr;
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
                m_retiredOutputs.push_back({texture, retireAt, interfaceReadsDoneLocked()});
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

Engine::OutputFrame Engine::latest(EngineOutput output, int projector) const
{
    std::lock_guard lock(m_ringMutex);
    OutputFrame frame;
    frame.serial = m_serial.load();
    if (projector) {
        const auto found = m_projectors.find(projector);
        if (found == m_projectors.end())
            return frame;
        const Projector &p = *found->second;
        frame.slot = p.latest;
        frame.width = p.width;
        frame.height = p.height;
        frame.generation = p.generation;
        if (frame.slot >= 0) {
            frame.texture = p.ring.textures[frame.slot].Get();
            frame.fenceValue = p.states[frame.slot].producedValue;
        }
        return frame;
    }
    frame.slot = m_latestSlot.load();
    frame.width = m_ringWidth;
    frame.height = m_ringHeight;
    frame.generation = m_generation.load();
    if (frame.slot >= 0) {
        frame.texture = m_rings[int(output)].textures[frame.slot].Get();
        frame.fenceValue = m_slotStates[frame.slot].producedValue;
    }
    return frame;
}

void Engine::beginInterfaceRead(int slot, int projector)
{
    std::lock_guard lock(m_ringMutex);
    if (slot < 0 || slot >= kOutputSlots)
        return;
    if (!projector)
        m_slotStates[slot].interfacePending = true;
    else if (const auto found = m_projectors.find(projector); found != m_projectors.end())
        found->second->states[slot].interfacePending = true;
}

int Engine::freeSlotLocked(const std::array<SlotState, kOutputSlots> &states, int latest) const
{
    const std::uint64_t done = m_interfaceFence->GetCompletedValue();
    for (int i = 1; i <= kOutputSlots; ++i) {
        const int slot = (latest + i + kOutputSlots) % kOutputSlots;
        if (slot != latest && !states[slot].interfacePending && states[slot].interfaceValue <= done)
            return slot;
    }
    return -1;
}

void Engine::noteHeldLocked(double &since, int slot, double time, int projector)
{
    if (slot < 0) {
        if (since <= 0)
            since = time;
        return;
    }
    if (since > 0 && time - since > 0.2) {
        const std::string what = projector ? "projector " + std::to_string(projector) : std::string("preview and program monitors");
        char line[256];
        std::snprintf(line, sizeof line, "window pictures held back %.1f s (%s): the interface had not finished reading",
                      time - since, what.c_str());
        m_lateLog.add(line);
    }
    since = 0;
}

std::uint64_t Engine::interfaceReadsDoneLocked() const
{
    /* A read may have begun and not been signalled yet: the interface's next
     * signal, on its queue after that read, covers it. Nothing read yet (an
     * interface not on this device): nothing to wait for. */
    return m_interfaceValue ? m_interfaceValue + 1 : 0;
}

void Engine::completeInterfaceReads(int projector, ID3D12CommandQueue *queue)
{
    std::lock_guard lock(m_ringMutex);
    std::array<SlotState, kOutputSlots> *slots = &m_slotStates;
    if (projector) {
        const auto found = m_projectors.find(projector);
        if (found == m_projectors.end())
            return;
        slots = &found->second->states;
    }
    bool any = false;
    for (const SlotState &state : *slots)
        any = any || state.interfacePending;
    if (!any)
        return;
    const std::uint64_t value = ++m_interfaceValue;
    for (SlotState &state : *slots) {
        if (state.interfacePending) {
            state.interfacePending = false;
            state.interfaceValue = value;
        }
    }
    /* Under the lock: the fence's values are signalled in their order. */
    queue->Signal(m_interfaceFence.Get(), value);
}

ID3D12Resource *Engine::outputTexture(EngineOutput output, int slot, int projector) const
{
    std::lock_guard lock(m_ringMutex);
    if (slot < 0 || slot >= kOutputSlots)
        return nullptr;
    if (!projector)
        return m_rings[int(output)].textures[slot].Get();
    const auto found = m_projectors.find(projector);
    return found == m_projectors.end() ? nullptr : found->second->ring.textures[slot].Get();
}

void Engine::setProjector(int id, const ProjectorSpec &spec)
{
    std::lock_guard lock(m_ringMutex);
    auto &projector = m_projectors[id];
    if (!projector)
        projector = std::make_shared<Projector>();
    projector->spec = spec;
}

void Engine::removeProjector(int id)
{
    std::lock_guard lock(m_ringMutex);
    const auto found = m_projectors.find(id);
    if (found == m_projectors.end())
        return;
    /* The render thread retires its textures. */
    m_removedProjectors.push_back(found->second);
    m_projectors.erase(found);
}

std::vector<Engine::ProjectorDraw> Engine::dueProjectors(const RenderState &state, double time)
{
    std::vector<ProjectorDraw> draws;
    std::lock_guard lock(m_ringMutex);
    const std::uint64_t retireAt = m_context->pendingFrameFenceValue() + 8;
    const auto retire = [&](Projector &p) {
        for (auto &texture : p.ring.textures)
            if (texture)
                m_retiredOutputs.push_back({std::move(texture), retireAt, interfaceReadsDoneLocked()});
    };
    for (const auto &projector : m_removedProjectors)
        retire(*projector);
    m_removedProjectors.clear();

    const double tick = 1.0 / std::max<std::uint32_t>(1, state.canvas.fps);
    for (const auto &[id, projector] : m_projectors) {
        Projector &p = *projector;
        if (p.spec.fps > 0) {
            if (time < p.nextDue - tick / 2)
                continue;
            p.nextDue += 1.0 / p.spec.fps;
            if (p.nextDue < time)
                p.nextDue = time + 1.0 / p.spec.fps;
        }
        const Canvas canvas = state.canvasSize(state.hasCanvas(p.spec.canvas) ? p.spec.canvas : kMainCanvas);
        if (!canvas.width || !canvas.height)
            continue;
        std::uint32_t width = canvas.width, height = canvas.height;
        if (p.spec.width && p.spec.height) {
            const double scale = std::min(double(p.spec.width) / canvas.width, double(p.spec.height) / canvas.height);
            width = std::max<std::uint32_t>(2, std::uint32_t(canvas.width * scale + 0.5)) & ~1u;
            height = std::max<std::uint32_t>(2, std::uint32_t(canvas.height * scale + 0.5)) & ~1u;
        }
        if (width != p.width || height != p.height) {
            retire(p);
            D3D12_CLEAR_VALUE clear{};
            clear.Format = kSdrFormat;
            clear.Color[3] = 1.0f;
            for (auto &texture : p.ring.textures)
                texture = create_texture_2d(m_context->device(), width, height, kSdrFormat,
                                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, L"Flux Broadcaster projector",
                                            D3D12_HEAP_FLAG_NONE, &clear);
            p.width = width;
            p.height = height;
            p.latest = -1;
            p.states = {};
            p.generation = ++m_projectorGeneration;
        }
        const int slot = freeSlotLocked(p.states, p.latest);
        noteHeldLocked(p.heldSince, slot, time, id);
        if (slot < 0)
            continue;
        draws.push_back({projector, p.spec, p.ring.textures[slot].Get(), width, height, slot});
    }
    return draws;
}

void Engine::addProjectorPasses(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state, CanvasId view,
                                const Compositor::Targets &targets, const Compositor::SourceLookup &lookup,
                                const CanvasPicture &canvasPicture, const std::vector<ProjectorDraw> &draws)
{
    for (const ProjectorDraw &draw : draws) {
        const ProjectorSpec &spec = draw.spec;
        const CanvasId canvas = state.hasCanvas(spec.canvas) ? spec.canvas : kMainCanvas;
        const RGTextureDesc desc{draw.width, draw.height, kCanvasFormat};
        /* Without studio mode the preview is the program. */
        const bool preview = spec.kind == ProjectorSpec::Kind::Preview && state.previewEnabled;
        const Canvas size = state.canvasSize(canvas);
        RGHandle picture;
        if (spec.kind == ProjectorSpec::Kind::Scene) {
            picture = graph.createTexture(desc, "Projector scene");
            m_compositor.buildScene(frame, state, spec.scene, canvas, picture, draw.width, draw.height, lookup, true);
        } else {
            /* The canvas as composited once this frame: scaled down to a
             * smaller projector, or up by the monitor pass's sampling. A
             * preview of another canvas is composited for the projector. */
            if ((canvas == view || !preview) && same_shape(size, draw.width, draw.height))
                picture = canvas == view && preview
                              ? targets.preview
                              : canvasPicture(canvas, true, true, draw.width, draw.height);
            if (picture.valid()) {
                if (draw.width < size.width && draw.height < size.height)
                    picture = addScalePass(graph, picture, draw.width, draw.height);
            } else {
                Compositor::Targets own;
                own.program = graph.createTexture(desc, "Projector program");
                if (preview)
                    own.preview = graph.createTexture(desc, "Projector preview");
                m_compositor.buildCanvas(frame, state, canvas, own, draw.width, draw.height, lookup, true);
                picture = preview ? own.preview : own.program;
            }
        }
        const RGHandle target = graph.importTexture(draw.texture, {draw.width, draw.height, kSdrFormat},
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Projector");
        addMonitorPass(graph, picture, target);
    }
}

void Engine::setTitleOptions(SourceId id, const std::string &json)
{
    if (auto title = std::dynamic_pointer_cast<TitleSource>(source(id)))
        title->setOptions(json);
}

std::string Engine::sceneFeedName(SceneId id)
{
    return "fxb-scene-" + std::to_string(id);
}

void Engine::setSceneFeeds(std::map<SceneId, std::vector<SourceId>> feeds)
{
    std::lock_guard lock(m_feedMutex);
    m_feedUsers = std::move(feeds);
}

void Engine::addSceneFeedPasses(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state,
                                const Compositor::SourceLookup &lookup)
{
    std::vector<SceneId> wanted;
    {
        std::lock_guard lock(m_feedMutex);
        for (const auto &[scene, users] : m_feedUsers)
            if (state.find(scene))
                wanted.push_back(scene);
    }
    if (wanted.empty() && m_feedRings.empty())
        return;
    const std::shared_ptr<MotionLink> link = motion();
    const Canvas canvas = state.canvasSize(kMainCanvas);
    const std::uint64_t retireAt = frame.frameFenceValue + 8;
    const auto retire = [&](SceneFeedRing &ring) {
        std::lock_guard lock(m_ringMutex);
        for (auto &texture : ring.textures)
            if (texture)
                m_retiredOutputs.push_back({std::move(texture), retireAt, interfaceReadsDoneLocked()});
    };
    /* Another title server (another scene collection): it has none of them. */
    if (m_feedLink.lock() != link) {
        for (auto &[scene, ring] : m_feedRings)
            retire(ring);
        m_feedRings.clear();
        m_feedLink = link;
    }
    for (auto it = m_feedRings.begin(); it != m_feedRings.end();) {
        if (std::find(wanted.begin(), wanted.end(), it->first) != wanted.end()) {
            ++it;
            continue;
        }
        link->removeSceneFeed(sceneFeedName(it->first));
        retire(it->second);
        it = m_feedRings.erase(it);
    }
    if (!canvas.width || !canvas.height)
        return;
    ID3D12Device *device = m_context->device();
    const double time = frame.timeSeconds;
    for (const SceneId scene : wanted) {
        SceneFeedRing &ring = m_feedRings[scene];
        if (ring.width != canvas.width || ring.height != canvas.height) {
            retire(ring);
            std::array<HANDLE, 4> handles{};
            D3D12_CLEAR_VALUE clear{};
            clear.Format = kSdrFormat;
            clear.Color[3] = 1.0f;
            bool ok = true;
            for (int i = 0; i < 3; ++i) {
                ring.textures[i] = create_texture_2d(
                    device, canvas.width, canvas.height, kSdrFormat,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS,
                    D3D12_RESOURCE_STATE_COMMON, L"Flux Broadcaster mask scene", D3D12_HEAP_FLAG_SHARED, &clear);
                ok = ok && SUCCEEDED(device->CreateSharedHandle(ring.textures[i].Get(), nullptr, GENERIC_ALL,
                                                                nullptr, &handles[i]));
            }
            ok = ok && SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&ring.ready))) &&
                 SUCCEEDED(device->CreateSharedHandle(ring.ready.Get(), nullptr, GENERIC_ALL, nullptr, &handles[3]));
            ring.width = canvas.width;
            ring.height = canvas.height;
            ring.serial = 0;
            if (!ok) {
                for (HANDLE handle : handles)
                    if (handle)
                        CloseHandle(handle);
                ring.ready.Reset();
                continue;
            }
            link->setSceneFeed(sceneFeedName(scene), ring.width, ring.height, handles);
        }
        if (!ring.ready)
            continue;
        /* Transparent where the scene draws nothing: the mask then shows what
         * the graphic has behind it, not black. */
        RGTextureDesc desc{ring.width, ring.height, kCanvasFormat};
        desc.clear = {0, 0, 0, 0};
        const RGHandle picture = graph.createTexture(desc, "Mask scene");
        m_compositor.buildScene(frame, state, scene, kMainCanvas, picture, ring.width, ring.height, lookup, true,
                                0.0f);
        ++ring.serial;
        const RGHandle target = graph.importTexture(ring.textures[ring.serial % 3].Get(),
                                                    {ring.width, ring.height, kSdrFormat},
                                                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                    "Mask scene feed");
        addMonitorPass(graph, picture, target, true, true);
        /* The picture's tick goes with it (3 x its microseconds on the QPC
         * clock + the texture's index), so that the title server shows the
         * same one whenever in its own tick it gets to draw. */
        const std::uint64_t tickUs = std::uint64_t(media::shared_seconds(time) * 1e6 + 0.5);
        frame.afterSubmit.emplace_back(ring.ready, tickUs * 3 + ring.serial % 3);
    }
}

EngineStats Engine::stats() const
{
    double graphics = 0;
    std::pair<std::uint32_t, std::uint32_t> shaders;
    {
        std::lock_guard lock(m_motionMutex);
        if (m_motion) {
            graphics = m_motion->gpuFrameMs();
            shaders = m_motion->shaders();
        }
    }
    if (const auto own = flux::render::ShaderProgress::instance().state(); own.worth_showing()) {
        shaders.first += own.done;
        shaders.second += own.total;
    }
    std::lock_guard lock(m_statsMutex);
    EngineStats result = m_stats;
    result.gpuGraphicsMs = graphics;
    result.shadersDone = shaders.first;
    result.shadersTotal = shaders.second;
    result.gpuFrameMs += graphics;
    return result;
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
        SceneThumbnail thumb;
        if (!readBack(slot, thumb))
            continue;
        thumb.serial = m_thumbSerial.load() + 1;
        std::lock_guard lock(m_thumbMutex);
        m_thumbs[slot.scene] = std::move(thumb);
        changed = true;
    }
    {
        std::lock_guard lock(m_thumbMutex);
        changed |= std::erase_if(m_thumbs, [&](const auto &entry) { return !state.find(entry.first); }) > 0;
    }
    std::erase_if(m_thumbDrawn, [&](const auto &entry) { return !state.find(entry.first); });
    if (changed)
        ++m_thumbSerial;

    /* Oldest first: the newest picture of a source is the one kept. */
    std::vector<ThumbSlot *> arrived;
    for (ThumbSlot &slot : m_previewSlots)
        if (slot.pending && slot.fence <= completed)
            arrived.push_back(&slot);
    std::sort(arrived.begin(), arrived.end(),
              [](const ThumbSlot *a, const ThumbSlot *b) { return a->fence < b->fence; });
    bool previewed = false;
    for (ThumbSlot *done : arrived) {
        ThumbSlot &slot = *done;
        SceneThumbnail picture;
        if (!readBack(slot, picture))
            continue;
        picture.serial = m_previewSerial.load() + 1;
        std::lock_guard lock(m_previewMutex);
        if (std::find(m_previewIds.begin(), m_previewIds.end(), slot.source) != m_previewIds.end()) {
            m_previews[slot.source] = std::move(picture);
            previewed = true;
        }
    }
    if (previewed) {
        ++m_previewSerial;
        std::function<void()> listener;
        {
            std::lock_guard lock(m_previewMutex);
            listener = m_previewListener;
        }
        if (listener)
            listener();
    }
}

bool Engine::readBack(ThumbSlot &slot, SceneThumbnail &out)
{
    slot.pending = false;
    out.width = slot.width;
    out.height = slot.height;
    out.rgba.resize(std::size_t(slot.width) * slot.height * 4);
    const D3D12_RANGE range{0, std::size_t(slot.rowPitch) * slot.height};
    void *mapped = nullptr;
    if (FAILED(slot.readback->Map(0, &range, &mapped)))
        return false;
    for (std::uint32_t y = 0; y < slot.height; ++y)
        std::memcpy(out.rgba.data() + std::size_t(y) * slot.width * 4,
                    static_cast<const std::uint8_t *>(mapped) + std::size_t(y) * slot.rowPitch,
                    std::size_t(slot.width) * 4);
    const D3D12_RANGE noWrite{0, 0};
    slot.readback->Unmap(0, &noWrite);
    return true;
}

/* An 8-bit texture to draw into (resting in COPY_SOURCE) and a readback
 * buffer for it, at this size. */
bool Engine::ensureReadback(ThumbSlot &slot, std::uint32_t width, std::uint32_t height, const wchar_t *name)
{
    if (slot.width == width && slot.height == height && slot.texture && slot.readback)
        return true;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = kSdrFormat;
    clear.Color[3] = 1.0f;
    slot.texture = create_texture_2d(m_context->device(), width, height, kSdrFormat,
                                     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE, name,
                                     D3D12_HEAP_FLAG_NONE, &clear);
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
    if (FAILED(m_context->device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                            IID_PPV_ARGS(&slot.readback)))) {
        slot.texture.Reset();
        slot.width = slot.height = 0;
        return false;
    }
    slot.width = width;
    slot.height = height;
    return true;
}

void Engine::copyToReadback(ID3D12GraphicsCommandList *list, const ThumbSlot &slot)
{
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = slot.texture.Get();
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION destination{};
    destination.pResource = slot.readback.Get();
    destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint.Footprint = {kSdrFormat, slot.width, slot.height, 1, slot.rowPitch};
    list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
}

void Engine::takeScreenshot(EngineOutput output, std::function<void(SceneThumbnail &&)> done)
{
    std::lock_guard lock(m_shotMutex);
    m_shotsWanted[std::size_t(output)].push_back(std::move(done));
}

std::vector<const Engine::ThumbSlot *> Engine::addScreenshotPasses(RenderGraph &graph,
                                                                  const Compositor::Targets &targets)
{
    std::vector<const ThumbSlot *> used;
    std::lock_guard lock(m_shotMutex);
    for (std::size_t i = 0; i < m_shots.size(); ++i) {
        Shot &shot = m_shots[i];
        if (shot.slot.pending || m_shotsWanted[i].empty() ||
            !ensureReadback(shot.slot, m_ringWidth, m_ringHeight, L"Flux Broadcaster screenshot"))
            continue;
        const RGHandle target = graph.importTexture(shot.slot.texture.Get(), {m_ringWidth, m_ringHeight, kSdrFormat},
                                                    D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                    "Screenshot");
        /* Without studio mode the preview is the program. */
        addMonitorPass(graph, i == 1 && targets.preview.valid() ? targets.preview : targets.program, target);
        shot.done = std::move(m_shotsWanted[i]);
        m_shotsWanted[i].clear();
        used.push_back(&shot.slot);
    }
    return used;
}

void Engine::collectScreenshots()
{
    for (Shot &shot : m_shots) {
        if (!shot.slot.pending || m_context->completedFrameValue() < shot.slot.fence)
            continue;
        SceneThumbnail picture;
        if (!readBack(shot.slot, picture))
            picture = {};
        for (std::size_t i = 0; i < shot.done.size(); ++i)
            shot.done[i](i + 1 < shot.done.size() ? SceneThumbnail(picture) : std::move(picture));
        shot.done.clear();
    }
}

void Engine::setThumbnailInterval(double seconds)
{
    m_thumbInterval = seconds < 0.0 ? -1.0 : seconds;
}

void Engine::refreshThumbnails()
{
    m_thumbRefresh = true;
}

void Engine::setSourcePreviews(std::vector<SourceId> ids)
{
    std::lock_guard lock(m_previewMutex);
    m_previewIds = std::move(ids);
    std::erase_if(m_previews, [&](const auto &entry) {
        return std::find(m_previewIds.begin(), m_previewIds.end(), entry.first) == m_previewIds.end();
    });
}

bool Engine::sourcePreview(SourceId id, SceneThumbnail &out) const
{
    std::lock_guard lock(m_previewMutex);
    const auto found = m_previews.find(id);
    if (found == m_previews.end())
        return false;
    out = found->second;
    return true;
}

void Engine::setSourcePreviewListener(std::function<void()> listener)
{
    std::lock_guard lock(m_previewMutex);
    m_previewListener = std::move(listener);
}

/* Every frame while previews are asked for, the next sources in turn that
 * have a picture into free slots, whole and at their own aspect. */
std::vector<Engine::ThumbSlot *> Engine::addSourcePreviewPasses(
    RenderGraph &graph, SourceFrameContext &frame, const std::map<SourceId, std::shared_ptr<Source>> &sources,
    const Compositor::SourceLookup &lookup)
{
    std::vector<SourceId> ids;
    {
        std::lock_guard lock(m_previewMutex);
        ids = m_previewIds;
    }
    std::vector<ThumbSlot *> used;
    const std::uint32_t longest =
        ids.size() > std::size_t(kSourcePreviewsAFrame) ? kManySourcePreviewsSize : kSourcePreviewSize;
    for (std::size_t tried = 0; tried < ids.size() && used.size() < std::size_t(kSourcePreviewsAFrame); ++tried) {
        const SourceId id = ids[m_previewNext++ % ids.size()];
        const auto found = sources.find(id);
        if (found == sources.end() || !found->second)
            continue;
        const std::uint32_t sw = found->second->width(), sh = found->second->height();
        if (!sw || !sh)
            continue;
        const auto free = std::find_if(m_previewSlots.begin(), m_previewSlots.end(), [&](const ThumbSlot &slot) {
            return !slot.pending && std::find(used.begin(), used.end(), &slot) == used.end();
        });
        if (free == m_previewSlots.end())
            break;
        ThumbSlot &slot = *free;
        const double scale = std::min(1.0, double(longest) / double(std::max(sw, sh)));
        const std::uint32_t width = std::max<std::uint32_t>(2, std::uint32_t(sw * scale + 0.5)) & ~1u;
        const std::uint32_t height = std::max<std::uint32_t>(2, std::uint32_t(sh * scale + 0.5)) & ~1u;
        if (!ensureReadback(slot, width, height, L"Flux Broadcaster source preview"))
            break;
        slot.source = id;
        const RGHandle canvasTexture = graph.createTexture({width, height, kCanvasFormat}, "Source preview canvas");
        m_compositor.buildSource(frame, id, canvasTexture, width, height, lookup, true, 0.0f);
        const RGHandle target = graph.importTexture(slot.texture.Get(), {width, height, kSdrFormat},
                                                    D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                    "Source preview");
        addMonitorPass(graph, canvasTexture, target, true);
        used.push_back(&slot);
    }
    return used;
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
    if (m_thumbRefresh.exchange(false))
        m_thumbDrawn.clear();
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
    /* The next scene in turn that is due: not drawn within the interval
     * (negative: not drawn yet, or since a refresh). */
    const double interval = m_thumbInterval.load();
    SceneId scene = 0;
    for (std::size_t tried = 0; tried < state.scenes.size() && !scene; ++tried) {
        const SceneId candidate = state.scenes[m_thumbNext++ % state.scenes.size()].id;
        const auto drawn = m_thumbDrawn.find(candidate);
        if (drawn == m_thumbDrawn.end() || (interval >= 0.0 && frame.timeSeconds - drawn->second >= interval))
            scene = candidate;
    }
    if (!scene)
        return nullptr;
    if (!ensureReadback(slot, width, height, L"Flux Broadcaster scene thumbnail"))
        return nullptr;
    m_thumbDrawn[scene] = frame.timeSeconds;
    slot.scene = scene;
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
    {
        /* The GPU is done with them: to the reaper, never destroyed here. */
        const std::uint64_t completed = m_context->completedFrameValue();
        std::vector<std::shared_ptr<Source>> done;
        std::erase_if(m_graveyard, [&](auto &entry) {
            if (entry.second > completed)
                return false;
            done.push_back(std::move(entry.first));
            return true;
        });
        if (!done.empty()) {
            {
                std::lock_guard lock(m_reaperMutex);
                for (auto &source : done)
                    m_reaperQueue.push_back(std::move(source));
            }
            m_reaperWake.notify_one();
        }
    }
    collectThumbnails(state);
    collectScreenshots();
    {
        std::lock_guard lock(m_ringMutex);
        const std::uint64_t interfaceDone = m_interfaceFence->GetCompletedValue();
        std::erase_if(m_retiredOutputs, [&](const RetiredOutput &entry) {
            return entry.frame <= m_context->completedFrameValue() && entry.interfaceReads <= interfaceDone;
        });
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
    m_lateNote.waitMs = double(qpc() - cpuStart) * 1000.0 / double(m_tickFrequency);
    m_context->beginGpuTimer(list);

    RenderGraph graph(*m_context, *m_pool);

    /* The monitors' picture this frame, when the interface has one free. */
    int slot = -1;
    {
        std::lock_guard lock(m_ringMutex);
        slot = freeSlotLocked(m_slotStates, m_latestSlot.load());
        noteHeldLocked(m_monitorHeldSince, slot, time, 0);
    }
    /* The monitors are 8-bit sRGB views of linear canvases composited in
     * the frame. */
    const RGTextureDesc monitorDesc{m_ringWidth, m_ringHeight, kSdrFormat};
    const auto importMonitor = [&](int ring, const char *name) {
        return slot < 0 ? RGHandle{}
                        : graph.importTexture(m_rings[ring].textures[slot].Get(), monitorDesc,
                                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, name);
    };
    const RGHandle programMonitor = importMonitor(0, "Program monitor");
    const RGHandle previewMonitor = importMonitor(1, "Preview monitor");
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
    PluginVideoFilters::instance().beginFrame(*m_context, state);
    NvidiaVideoEffects::instance().beginFrame(*m_context);
    m_compositor.beginFrame(state);
    /* The monitors are SDR: HDR sources are tone mapped in this canvas. */
    m_compositor.buildCanvas(frame, state, view, targets, m_ringWidth, m_ringHeight, lookup, true);
    if (programMonitor.valid())
        addMonitorPass(graph, targets.program, programMonitor);
    if (previewMonitor.valid() && targets.preview.valid())
        addMonitorPass(graph, targets.preview, previewMonitor);
    ThumbSlot *thumbSlot = addThumbnailPass(graph, frame, state, view, lookup);
    const std::vector<ThumbSlot *> previewSlots = addSourcePreviewPasses(graph, frame, sources, lookup);
    const std::vector<const ThumbSlot *> shotSlots = addScreenshotPasses(graph, targets);
    VirtualSetSource::warmViews(frame);
    const std::vector<ProjectorDraw> projected = dueProjectors(state, time);

    /* Encoders: each feed (canvas or source, at a size) is rendered once and
     * converted to the colour format of every sink that takes it. */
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
    struct SinkDraw {
        media::VideoFrameSink *sink;
        ID3D12Resource *texture;
        media::VideoColor color;
        FeedKey key;
    };
    std::vector<SinkDraw> sinkDraws;
    for (const auto &sink : sinks) {
        ID3D12Resource *texture = sink->beginFrame(time);
        if (!texture)
            continue;
        const D3D12_RESOURCE_DESC desc = texture->GetDesc();
        const media::VideoColor color = sink->color();
        sinkDraws.push_back({sink.get(), texture, color,
                             FeedKey{sink->feed(), std::uint32_t(desc.Width), std::uint32_t(desc.Height),
                                     !media::is_hdr(color)}});
    }

    /* A canvas is composited once a frame at its own size for the outputs
     * of its shape that show it at that size or smaller, which scale it down:
     * when that pays, with an output at its size or two or more smaller sizes
     * (else the one is composited at its own size). The viewed canvas is the
     * program monitor's, composited anyway. The keys are in all but a clean
     * feed. */
    using PictureKey = std::tuple<CanvasId, bool, bool>;
    std::map<PictureKey, RGHandle> pictures{{{view, true, true}, targets.program}};
    std::map<PictureKey, std::set<std::pair<std::uint32_t, std::uint32_t>>> sizes;
    for (const SinkDraw &draw : sinkDraws) {
        const FeedKey &key = draw.key;
        if (key.feed.kind != media::VideoFeed::Kind::Canvas)
            continue;
        const Canvas size = state.canvasSize(CanvasId(key.feed.id));
        if (key.width <= size.width && key.height <= size.height && same_shape(size, key.width, key.height))
            sizes[{CanvasId(key.feed.id), key.sdr, !key.feed.clean}].insert({key.width, key.height});
    }
    for (const ProjectorDraw &draw : projected) {
        const CanvasId canvas = state.hasCanvas(draw.spec.canvas) ? draw.spec.canvas : kMainCanvas;
        const bool preview = draw.spec.kind == ProjectorSpec::Kind::Preview && state.previewEnabled;
        if (draw.spec.kind != ProjectorSpec::Kind::Scene && (canvas == view || !preview) &&
            same_shape(state.canvasSize(canvas), draw.width, draw.height))
            sizes[{canvas, true, true}].insert({draw.width, draw.height});
    }
    const CanvasPicture canvasPicture = [&](CanvasId canvas, bool toneMapHdr, bool keys, std::uint32_t width,
                                            std::uint32_t height) -> RGHandle {
        const PictureKey key{canvas, toneMapHdr, keys};
        if (const auto found = pictures.find(key); found != pictures.end())
            return found->second;
        const Canvas size = state.canvasSize(canvas);
        const auto wanted = sizes.find(key);
        if ((width != size.width || height != size.height) && (wanted == sizes.end() || wanted->second.size() < 2))
            return {};
        const RGHandle picture = graph.createTexture({size.width, size.height, kCanvasFormat}, "Canvas");
        m_compositor.buildCanvas(frame, state, canvas, {picture, {}}, size.width, size.height, lookup, toneMapHdr,
                                 keys);
        pictures.emplace(key, picture);
        return picture;
    };

    addProjectorPasses(graph, frame, state, view, targets, lookup, canvasPicture, projected);
    addSceneFeedPasses(graph, frame, state, lookup);

    std::map<FeedKey, RGHandle> feeds;
    std::vector<media::VideoFrameSink *> drawnSinks;
    for (const SinkDraw &draw : sinkDraws) {
        const FeedKey &key = draw.key;
        auto found = feeds.find(key);
        if (found == feeds.end()) {
            RGHandle handle;
            const bool canvasFeed = key.feed.kind == media::VideoFeed::Kind::Canvas;
            const Canvas size = canvasFeed ? state.canvasSize(CanvasId(key.feed.id)) : Canvas{};
            if (canvasFeed && key.width <= size.width && key.height <= size.height &&
                same_shape(size, key.width, key.height))
                handle = canvasPicture(CanvasId(key.feed.id), key.sdr, !key.feed.clean, key.width, key.height);
            if (handle.valid()) {
                if (key.width != size.width || key.height != size.height)
                    handle = addScalePass(graph, handle, key.width, key.height);
            } else {
                handle = graph.createTexture({key.width, key.height, kCanvasFormat}, "Feed");
                if (canvasFeed)
                    m_compositor.buildCanvas(frame, state, CanvasId(key.feed.id), {handle, {}}, key.width,
                                             key.height, lookup, key.sdr, !key.feed.clean);
                else if (key.feed.kind == media::VideoFeed::Kind::Scene)
                    m_compositor.buildScene(frame, state, SceneId(key.feed.id), kMainCanvas, handle, key.width,
                                            key.height, lookup, key.sdr);
                else if (key.feed.kind == media::VideoFeed::Kind::Preview) {
                    /* Without studio mode the preview is the program. */
                    Compositor::Targets own;
                    own.program = state.previewEnabled ? graph.createTexture({key.width, key.height, kCanvasFormat},
                                                                             "Feed program")
                                                       : handle;
                    if (state.previewEnabled)
                        own.preview = handle;
                    m_compositor.buildCanvas(frame, state, CanvasId(key.feed.id), own, key.width, key.height, lookup,
                                             key.sdr);
                } else
                    m_compositor.buildSource(frame, SourceId(key.feed.id), handle, key.width, key.height, lookup,
                                             key.sdr);
            }
            found = feeds.emplace(key, handle).first;
        }
        const RGHandle input = graph.importTexture(
            draw.texture,
            {key.width, key.height, media::is_10bit(draw.color) ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12},
            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON, "Encoder input");
        addConversionPass(graph, found->second, input, draw.color, key.width, key.height);
        drawnSinks.push_back(draw.sink);
    }
    const long long buildEnd = qpc();
    m_lateNote.buildMs = double(buildEnd - cpuStart) * 1000.0 / double(m_tickFrequency) - m_lateNote.waitMs;
    m_lateNote.slowest = m_compositor.slowestSource();
    for (const auto &finish : frame.beforeExecute)
        finish();
    /* Mostly the wait for the title server's frames. */
    const long long sourcesEnd = qpc();
    m_lateNote.sourcesMs = double(sourcesEnd - buildEnd) * 1000.0 / double(m_tickFrequency);
    graph.execute(list);
    if (thumbSlot)
        copyToReadback(list, *thumbSlot);
    for (const ThumbSlot *used : previewSlots)
        copyToReadback(list, *used);
    for (const ThumbSlot *used : shotSlots)
        copyToReadback(list, *used);
    PluginVideoFilters::instance().record(list);
    NvidiaVideoEffects::instance().record(list);

    m_context->endGpuTimer(list);
    const std::uint64_t fence = m_context->endFrame();
    std::vector<ThumbSlot *> readBacks = previewSlots;
    if (thumbSlot)
        readBacks.push_back(thumbSlot);
    for (ThumbSlot *used : readBacks) {
        used->fence = fence;
        used->pending = true;
    }
    for (Shot &shot : m_shots)
        for (const ThumbSlot *used : shotSlots)
            if (used == &shot.slot) {
                shot.slot.fence = fence;
                shot.slot.pending = true;
            }
    PluginVideoFilters::instance().submitted(fence);
    NvidiaVideoEffects::instance().submitted(fence);
    for (const auto &[signal, value] : frame.afterSubmit)
        m_context->queue()->Signal(signal.Get(), value);
    m_pool->endFrame(fence);
    for (media::VideoFrameSink *sink : drawnSinks)
        sink->endFrame(m_context->frameFence(), fence);

    /* Published after submission, with the fence value the interface's
     * queue waits for before sampling. */
    {
        std::lock_guard lock(m_ringMutex);
        if (slot >= 0) {
            m_slotStates[slot].producedValue = fence;
            m_latestSlot = slot;
        }
        for (const ProjectorDraw &draw : projected) {
            draw.projector->states[draw.slot].producedValue = fence;
            draw.projector->latest = draw.slot;
        }
    }
    ++m_serial;

    const double cpuMs = double(qpc() - cpuStart) * 1000.0 / double(m_tickFrequency);
    m_lateNote.submitMs = double(qpc() - sourcesEnd) * 1000.0 / double(m_tickFrequency);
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
        /* How late the thread woke for this tick. */
        const double wokeLateMs = double(std::max(0ll, frameStart - next)) * 1000.0 / double(m_tickFrequency);
        m_lateNote = {};
        t_slowSourceNote.clear();
        try {
            /* The nominal time of the tick, not the time the thread woke:
             * encoders stamp frames with it. */
            const double time = media::seconds_from_qpc(next);
            updateOnAir(current, time);
            m_lateNote.onAirMs = double(qpc() - frameStart) * 1000.0 / double(m_tickFrequency);
            renderFrame(current, time);
        } catch (const std::exception &) {
            /* A failed frame (device removed, out of memory) is skipped;
             * stats show the drop. */
            m_lateLog.add("a frame failed (device removed or out of memory)");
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
            /* One line for each: which tick, how long the frame took and
             * where the time went: waking, on-air update, waiting for the GPU
             * to free a frame, building (and the slowest source in it),
             * waiting for sources' pictures, executing and submitting. */
            if (missed > 0) {
                double gpuMs = 0;
                {
                    std::lock_guard lock(m_statsMutex);
                    gpuMs = m_stats.gpuFrameMs;
                }
                char line[384];
                std::snprintf(line, sizeof line,
                              "%.3f s\t%lld missed\tframe %.1f ms (woke late %.1f, on air %.1f, GPU wait %.1f, "
                              "build %.1f [slowest source %llu %s %.1f], sources wait %.1f, execute %.1f)\t"
                              "GPU frame %.1f ms",
                              media::seconds_from_qpc(frameStart), missed,
                              double(now - frameStart) * 1000.0 / double(m_tickFrequency), wokeLateMs,
                              m_lateNote.onAirMs, m_lateNote.waitMs, m_lateNote.buildMs,
                              (unsigned long long)m_lateNote.slowest.id,
                              m_lateNote.slowest.id ? source_kind_id(m_lateNote.slowest.kind) : "-",
                              m_lateNote.slowest.ms, m_lateNote.sourcesMs, m_lateNote.submitMs, gpuMs);
                m_lateLog.add(t_slowSourceNote.empty() ? line : (std::string(line) + "\t" + t_slowSourceNote).c_str());
            }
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
