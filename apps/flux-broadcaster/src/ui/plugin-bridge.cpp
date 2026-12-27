#include "plugin-bridge.h"
#include "language.h"

#include "engine-controller.h"
#include "output-controller.h"
#include "scene-switcher.h"
#include "teleprompter-controller.h"
#include "workspace.h"

#include "engine/d3d12/d3d12-context.h"
#include "engine/engine.h"
#include "engine/media/media-clock.h"
#include "engine/plugins/plugin-manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QObject>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using namespace flux::broadcaster::engine;
namespace media = flux::broadcaster::media;

namespace {

/* A feed rendered to NV12, copied back to memory on a thread and queue of its
 * own, and handed to the plugin. */
class CaptureSink final : public media::VideoFrameSink {
public:
    CaptureSink(D3D12Context &context, const media::VideoFeed &feed, std::uint32_t width, std::uint32_t height,
                double fps, const FluxCaptureInfo &info)
        : m_feed(feed), m_width(width), m_height(height), m_interval(fps > 0 ? 1.0 / fps : 0.0),
          m_callback(info.video), m_context(info.context)
    {
        ID3D12Device *device = context.device();
        D3D12_COMMAND_QUEUE_DESC queue{};
        queue.Type = D3D12_COMMAND_LIST_TYPE_COPY;
        throw_if_failed(device->CreateCommandQueue(&queue, IID_PPV_ARGS(&m_queue)), "CreateCommandQueue (capture)");
        throw_if_failed(device->CreateCommandAllocator(queue.Type, IID_PPV_ARGS(&m_allocator)),
                        "CreateCommandAllocator (capture)");
        throw_if_failed(device->CreateCommandList(0, queue.Type, m_allocator.Get(), nullptr, IID_PPV_ARGS(&m_list)),
                        "CreateCommandList (capture)");
        m_list->Close();
        throw_if_failed(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_copyFence)),
                        "CreateFence (capture)");
        for (Slot &slot : m_slots) {
            slot.texture = create_texture_2d(device, width, height, DXGI_FORMAT_NV12,
                                             D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON,
                                             L"Flux Broadcaster plugin capture");
        }
        const D3D12_RESOURCE_DESC desc = m_slots[0].texture->GetDesc();
        std::uint64_t bytes = 0;
        device->GetCopyableFootprints(&desc, 0, 2, 0, m_planes.data(), nullptr, nullptr, &bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = bytes;
        buffer.Height = 1;
        buffer.DepthOrArraySize = 1;
        buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        throw_if_failed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                        IID_PPV_ARGS(&m_readback)),
                        "CreateCommittedResource (capture)");
        m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        m_thread = std::thread([this] { run(); });
    }

    ~CaptureSink() override
    {
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_wake.notify_all();
        m_thread.join();
        CloseHandle(m_event);
    }

    media::VideoFeed feed() const override { return m_feed; }
    media::VideoColor color() const override { return media::VideoColor::Sdr; }

    ID3D12Resource *beginFrame(double time) override
    {
        if (m_recording >= 0)
            m_slots[m_recording].busy = false;
        m_recording = -1;
        /* Half a millisecond early counts, so 30 of 60 is every other one. */
        if (time + 0.0005 < m_next)
            return nullptr;
        for (int i = 0; i < int(m_slots.size()); ++i) {
            if (m_slots[i].busy.exchange(true))
                continue;
            m_next = m_next + m_interval > time ? m_next + m_interval : time + m_interval;
            m_recording = i;
            m_time = time;
            return m_slots[i].texture.Get();
        }
        return nullptr;
    }

    void endFrame(ID3D12Fence *fence, std::uint64_t value) override
    {
        if (m_recording < 0)
            return;
        const int slot = std::exchange(m_recording, -1);
        if (!fence) {
            m_slots[slot].busy = false;
            return;
        }
        {
            std::lock_guard lock(m_mutex);
            m_pending.push_back({slot, fence, value, m_time});
        }
        m_wake.notify_one();
    }

private:
    struct Slot {
        ComPtr<ID3D12Resource> texture;
        std::atomic<bool> busy{false};
    };
    struct Pending {
        int slot;
        ID3D12Fence *fence;
        std::uint64_t value;
        double time;
    };

    void run()
    {
        SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster plugin capture");
        for (;;) {
            Pending next;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stopping || !m_pending.empty(); });
                if (m_stopping)
                    break;
                next = m_pending.front();
                m_pending.pop_front();
            }
            deliver(next);
            m_slots[next.slot].busy = false;
        }
    }

    void deliver(const Pending &pending)
    {
        if (FAILED(m_allocator->Reset()) || FAILED(m_list->Reset(m_allocator.Get(), nullptr)))
            return;
        for (UINT plane = 0; plane < 2; ++plane) {
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.pResource = m_slots[pending.slot].texture.Get();
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = plane;
            to.pResource = m_readback.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint = m_planes[plane];
            m_list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        if (FAILED(m_list->Close()))
            return;
        m_queue->Wait(pending.fence, pending.value);
        ID3D12CommandList *lists[] = {m_list.Get()};
        m_queue->ExecuteCommandLists(1, lists);
        m_queue->Signal(m_copyFence.Get(), ++m_copyValue);
        if (m_copyFence->GetCompletedValue() < m_copyValue) {
            m_copyFence->SetEventOnCompletion(m_copyValue, m_event);
            if (WaitForSingleObject(m_event, 2000) != WAIT_OBJECT_0)
                return;
        }
        std::uint8_t *data = nullptr;
        if (FAILED(m_readback->Map(0, nullptr, reinterpret_cast<void **>(&data))))
            return;
        FluxVideoFrame frame{};
        frame.size = sizeof frame;
        frame.format = FLUX_PIXEL_NV12;
        frame.width = m_width;
        frame.height = m_height;
        for (int plane = 0; plane < 2; ++plane) {
            frame.planes[plane] = data + m_planes[plane].Offset;
            frame.strides[plane] = m_planes[plane].Footprint.RowPitch;
        }
        frame.time = pending.time;
        m_callback(m_context, &frame);
        const D3D12_RANGE nothing{0, 0};
        m_readback->Unmap(0, &nothing);
    }

    const media::VideoFeed m_feed;
    const std::uint32_t m_width, m_height;
    const double m_interval;
    void (*const m_callback)(void *, const FluxVideoFrame *);
    void *const m_context;

    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12CommandAllocator> m_allocator;
    ComPtr<ID3D12GraphicsCommandList> m_list;
    ComPtr<ID3D12Fence> m_copyFence;
    std::uint64_t m_copyValue = 0;
    HANDLE m_event = nullptr;
    std::array<Slot, 4> m_slots;
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, 2> m_planes{};
    ComPtr<ID3D12Resource> m_readback;

    /* Render thread */
    int m_recording = -1;
    double m_time = 0;
    double m_next = 0;

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<Pending> m_pending;
    bool m_stopping = false;
    std::thread m_thread;
};

struct Capture {
    std::string plugin;
    std::uint32_t audioFrom = FLUX_CAPTURE_NONE;
    std::string audioId;
    bool excludeOwn = false;
    std::shared_ptr<CaptureSink> sink;
    int tap = 0;
};

} // namespace

/* A friend of the controllers. */
class PluginBridge final : public QObject {
public:
    static PluginBridge &instance()
    {
        static PluginBridge *bridge = new PluginBridge;
        return *bridge;
    }

    void *start(const std::string &plugin, const FluxCaptureInfo &info)
    {
        EngineController *controller = EngineController::instance();
        OutputController *outputs = OutputController::instance();
        Engine *engine = EngineController::engine();
        if (!controller || !outputs || !engine)
            return nullptr;
        watch(controller);
        auto capture = std::make_unique<Capture>();
        capture->plugin = plugin;
        capture->audioFrom = info.audio ? info.audio_from : FLUX_CAPTURE_NONE;
        capture->audioId = info.audio_id ? info.audio_id : "";
        capture->excludeOwn = info.exclude_own_audio != 0;

        if (info.video && info.video_from != FLUX_CAPTURE_NONE) {
            media::VideoFeed feed;
            const std::uint64_t id = info.video_id ? std::strtoull(info.video_id, nullptr, 10) : 0;
            std::pair<std::uint32_t, std::uint32_t> size{engine->canvas().width, engine->canvas().height};
            if (info.video_from == FLUX_CAPTURE_PREVIEW) {
                feed.kind = media::VideoFeed::Kind::Preview;
            } else if (info.video_from == FLUX_CAPTURE_SCENE) {
                if (!controller->findScene(SceneId(id)))
                    return nullptr;
                feed = {media::VideoFeed::Kind::Scene, id};
            } else if (info.video_from == FLUX_CAPTURE_SOURCE) {
                if (!controller->findSource(SourceId(id)))
                    return nullptr;
                feed = {media::VideoFeed::Kind::Source, id};
                const auto natural = engine->feedSize(feed);
                if (natural.first && natural.second)
                    size = natural;
            }
            double scale = 1.0;
            if (info.max_width && info.max_height)
                scale = std::min({1.0, double(info.max_width) / size.first, double(info.max_height) / size.second});
            const auto even = [](double v) { return std::max(2u, std::uint32_t(v + 0.5) & ~1u); };
            try {
                capture->sink = std::make_shared<CaptureSink>(engine->context(), feed, even(size.first * scale),
                                                              even(size.second * scale), info.fps, info);
            } catch (const std::exception &) {
                return nullptr;
            }
        }
        if (capture->audioFrom != FLUX_CAPTURE_NONE) {
            const auto callback = info.audio;
            void *context = info.context;
            capture->tap = outputs->m_manager->mixer().addTap(
                tapSpec(*capture),
                [callback, context](const float *samples, std::uint32_t frames, double time) {
                    callback(context, samples, frames, time);
                });
        }
        Capture *raw = capture.get();
        m_captures.emplace(raw, std::move(capture));
        updateSinks();
        return raw;
    }

    void stop(void *handle)
    {
        const auto found = m_captures.find(static_cast<Capture *>(handle));
        if (found == m_captures.end())
            return;
        std::unique_ptr<Capture> capture = std::move(found->second);
        m_captures.erase(found);
        OutputController *outputs = OutputController::instance();
        if (!outputs)
            return;
        if (capture->tap)
            outputs->m_manager->mixer().removeTap(capture->tap);
        /* Returns once the render thread has let go of the sink. */
        updateSinks();
    }

    std::vector<std::pair<std::string, std::string>> list(const std::string &plugin, std::uint32_t kind)
    {
        std::vector<std::pair<std::string, std::string>> out;
        EngineController *controller = EngineController::instance();
        Engine *engine = EngineController::engine();
        if (!controller || !engine)
            return out;
        if (kind == FLUX_LIST_SCENES) {
            for (const Scene &scene : controller->m_scenes)
                out.emplace_back(std::to_string(scene.id), scene.name);
            return out;
        }
        for (const auto &record : controller->m_sources) {
            if (ownSource(record.settings, plugin))
                continue;
            const std::shared_ptr<Source> source = engine->source(record.id);
            if (!source)
                continue;
            const bool sound = source->audio() != nullptr;
            const bool picture = record.kind != SourceKind::AudioInput && record.kind != SourceKind::AudioOutput &&
                                 record.kind != SourceKind::AudioApplication;
            if (kind == FLUX_LIST_AUDIO_SOURCES ? sound : picture)
                out.emplace_back(std::to_string(record.id), record.name.toStdString());
        }
        return out;
    }

    bool addSource(const std::string &plugin, const std::string &sourceId, const std::string &name,
                   const SourceSettings &given)
    {
        EngineController *controller = EngineController::instance();
        if (!controller)
            return false;
        bool own = false;
        for (const PluginSourceKind &kind : PluginManager::instance().sourceKinds())
            own = own || (kind.id == sourceId && kind.plugin == plugin);
        const Scene *scene = controller->findScene(controller->editSceneId());
        if (!own || !scene)
            return false;
        SourceSettings settings = given;
        settings["plugin"] = sourceId;
        for (const auto &record : controller->m_sources) {
            if (record.kind != SourceKind::Plugin)
                continue;
            const bool same = std::all_of(settings.begin(), settings.end(), [&record](const auto &setting) {
                const auto found = record.settings.find(setting.first);
                return found != record.settings.end() && found->second == setting.second;
            });
            if (!same)
                continue;
            const std::vector<Layer> *layers = controller->editLayers();
            const std::vector<Layer> &shown = layers ? *layers : scene->layers;
            const SourceId id = record.id;
            if (std::none_of(shown.begin(), shown.end(), [id](const Layer &l) { return l.source == id; }))
                controller->addLayer(id);
            return true;
        }
        const QString wanted = controller->uniqueSourceName(QString::fromStdString(name), 0);
        const SourceId created = controller->createSource(SourceKind::Plugin, settings, wanted);
        controller->addLayer(created);
        return created != 0;
    }

    std::vector<PluginAction> actions() const
    {
        std::vector<PluginAction> out;
        if (EngineController *controller = EngineController::instance())
            for (const QVariant &entry : controller->m_pluginActions) {
                const QVariantMap action = entry.toMap();
                const auto text = [&action](const char *key) {
                    return action.value(QLatin1String(key)).toString().toStdString();
                };
                out.push_back({text("id"), text("group"), text("label"), text("state"),
                               action.value(QStringLiteral("holds")).toBool()});
            }
        return out;
    }

    bool runAction(const std::string &id, bool pressed)
    {
        EngineController *controller = EngineController::instance();
        if (!controller)
            return false;
        const QString wanted = QString::fromStdString(id);
        /* Let go: also of an action that is gone by now. */
        bool known = !pressed;
        for (const QVariant &entry : controller->m_pluginActions) {
            const QVariantMap action = entry.toMap();
            known = known || (action.value(QStringLiteral("id")).toString() == wanted &&
                              action.value(QStringLiteral("enabled")).toBool());
        }
        if (known)
            emit controller->pluginActionRequested(wanted, pressed);
        return known;
    }

    /* The states go by the ids of the actions they belong to
     * (qml/HotkeyActions.qml names the state of each action). */
    std::vector<PluginState> states() const
    {
        std::vector<PluginState> out;
        EngineController *controller = EngineController::instance();
        OutputController *outputs = OutputController::instance();
        if (!controller || !outputs)
            return out;
        const auto named = [](const char *text) { return QCoreApplication::translate("PluginStates", text); };
        const auto add = [&out](const QString &id, const QString &group, const QString &label) {
            out.push_back({id.toStdString(), group.toStdString(), label.toStdString()});
        };
        const QString general = named(QT_TRANSLATE_NOOP("PluginStates", "Broadcast"));
        add(QStringLiteral("live"), general, named(QT_TRANSLATE_NOOP("PluginStates", "On air (Go Live)")));
        add(QStringLiteral("streaming"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Streaming")));
        add(QStringLiteral("recording"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Recording")));
        add(QStringLiteral("replay"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Replay buffer running")));
        add(QStringLiteral("studio"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Studio mode on")));
        add(QStringLiteral("transitioning"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Transition running")));
        add(QStringLiteral("transitionTable"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Transition table on")));
        add(QStringLiteral("black"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Faded to black")));
        add(QStringLiteral("prompter"), general, named(QT_TRANSLATE_NOOP("PluginStates", "Teleprompter running")));

        const QString group = named(QT_TRANSLATE_NOOP("PluginStates", "Outputs"));
        for (const QVariant &entry : outputs->outputs()) {
            const QVariantMap output = entry.toMap();
            add(QStringLiteral("output.") + output.value(QStringLiteral("id")).toString(), group,
                named(QT_TRANSLATE_NOOP("PluginStates", "%1: running")).arg(output.value(QStringLiteral("name")).toString()));
        }
        const QVariantMap targets = controller->hotkeyTargets();
        for (const QVariant &entry : targets.value(QStringLiteral("scenes")).toList()) {
            const QVariantMap scene = entry.toMap();
            const QString id = scene.value(QStringLiteral("id")).toString();
            const QString heading = named(QT_TRANSLATE_NOOP("PluginStates", "Scene: %1")).arg(scene.value(QStringLiteral("name")).toString());
            add(QStringLiteral("scene.%1.program").arg(id), heading, named(QT_TRANSLATE_NOOP("PluginStates", "On the program")));
            add(QStringLiteral("scene.%1.preview").arg(id), heading, named(QT_TRANSLATE_NOOP("PluginStates", "In the preview")));
            for (const QVariant &item : scene.value(QStringLiteral("items")).toList())
                add(QStringLiteral("item.%1.%2").arg(id, item.toMap().value(QStringLiteral("source")).toString()), heading,
                    named(QT_TRANSLATE_NOOP("PluginStates", "“%1” is shown")).arg(item.toMap().value(QStringLiteral("name")).toString()));
        }
        const QString sources = named(QT_TRANSLATE_NOOP("PluginStates", "Sources"));
        for (const auto &record : controller->m_sources)
            add(QStringLiteral("source.%1.program").arg(record.id), sources,
                named(QT_TRANSLATE_NOOP("PluginStates", "“%1” is on the program")).arg(record.name));
        const QString audio = named(QT_TRANSLATE_NOOP("PluginStates", "Audio"));
        for (const QVariant &entry : outputs->allChannels()) {
            const QVariantMap channel = entry.toMap();
            add(QStringLiteral("audio.%1.muted").arg(channel.value(QStringLiteral("source")).toString()), audio,
                named(QT_TRANSLATE_NOOP("PluginStates", "%1: muted")).arg(channel.value(QStringLiteral("name")).toString()));
        }
        const QString media = named(QT_TRANSLATE_NOOP("PluginStates", "Media"));
        for (const QVariant &entry : targets.value(QStringLiteral("media")).toList())
            add(QStringLiteral("media.%1.playing").arg(entry.toMap().value(QStringLiteral("source")).toString()), media,
                named(QT_TRANSLATE_NOOP("PluginStates", "%1: playing")).arg(entry.toMap().value(QStringLiteral("name")).toString()));
        const QString keyer = named(QT_TRANSLATE_NOOP("PluginStates", "Downstream Keyer"));
        const QString on = named(QT_TRANSLATE_NOOP("PluginStates", "%1: on"));
        for (const QVariant &entry : controller->keyGroups())
            add(QStringLiteral("keygroup.") + entry.toMap().value(QStringLiteral("group")).toString(), keyer,
                on.arg(entry.toMap().value(QStringLiteral("name")).toString()));
        for (const QVariant &entry : controller->keys())
            if (const QVariantMap key = entry.toMap(); key.value(QStringLiteral("group")).toInt() == 0)
                add(keyState(key), keyer, on.arg(key.value(QStringLiteral("name")).toString()));
        const QString graphics = named(QT_TRANSLATE_NOOP("PluginStates", "Graphics"));
        for (const QVariant &entry : controller->graphics())
            add(QStringLiteral("graphic.") + entry.toMap().value(QStringLiteral("id")).toString(), graphics,
                named(QT_TRANSLATE_NOOP("PluginStates", "%1: on air")).arg(entry.toMap().value(QStringLiteral("name")).toString()));
        for (const QVariant &entry : controller->cameras()) {
            const QVariantMap camera = entry.toMap();
            add(QStringLiteral("camera.%1.%2").arg(camera.value(QStringLiteral("source")).toString(),
                                                    camera.value(QStringLiteral("camera")).toString()),
                named(QT_TRANSLATE_NOOP("PluginStates", "Cameras: %1")).arg(camera.value(QStringLiteral("sourceName")).toString()),
                named(QT_TRANSLATE_NOOP("PluginStates", "%1: on the program")).arg(camera.value(QStringLiteral("name")).toString()));
        }
        if (const SceneSwitcher *switcher = SceneSwitcher::instance()) {
            const QString macros = named(QT_TRANSLATE_NOOP("PluginStates", "Scene Automations"));
            for (const QVariant &entry : switcher->macros())
                add(QStringLiteral("macro.") + entry.toMap().value(QStringLiteral("id")).toString(), macros,
                    named(QT_TRANSLATE_NOOP("PluginStates", "%1: its conditions are true")).arg(entry.toMap().value(QStringLiteral("name")).toString()));
        }
        return out;
    }

    int state(const std::string &wanted) const
    {
        EngineController *controller = EngineController::instance();
        OutputController *outputs = OutputController::instance();
        if (!controller || !outputs)
            return -1;
        const QString id = QString::fromStdString(wanted);
        if (id == QLatin1String("live"))
            return outputs->live();
        if (id == QLatin1String("streaming"))
            return outputs->streaming();
        if (id == QLatin1String("recording"))
            return outputs->recording();
        if (id == QLatin1String("studio"))
            return controller->studioMode();
        if (id == QLatin1String("transitioning"))
            return controller->transitioning();
        if (id == QLatin1String("transitionTable"))
            return controller->property("transitionTableEnabled").toBool();
        if (id == QLatin1String("black"))
            return controller->fadedToBlack();
        if (id == QLatin1String("prompter")) {
            const Teleprompter *prompter = Teleprompter::instance();
            return prompter ? int(prompter->playing()) : 0;
        }
        if (id == QLatin1String("replay")) {
            for (const QVariant &entry : outputs->outputs())
                if (entry.toMap().value(QStringLiteral("kind")).toString() == QLatin1String("replay") &&
                    outputs->outputActive(entry.toMap().value(QStringLiteral("id")).toString()))
                    return 1;
            return 0;
        }
        const QString kind = id.section(QLatin1Char('.'), 0, 0), rest = id.section(QLatin1Char('.'), 1);
        const QString first = rest.section(QLatin1Char('.'), 0, 0), second = rest.section(QLatin1Char('.'), 1);
        if (kind == QLatin1String("output"))
            return outputs->outputActive(rest);
        if (kind == QLatin1String("scene")) {
            if (!controller->findScene(SceneId(first.toULongLong())))
                return -1;
            return first.toInt() == (second == QLatin1String("preview")
                                         ? (controller->studioMode() ? controller->previewSceneId() : 0)
                                         : controller->programSceneId());
        }
        if (kind == QLatin1String("item"))
            return controller->sceneItemState(first.toInt(), second.toInt());
        if (kind == QLatin1String("source"))
            return controller->findSource(SourceId(first.toULongLong())) ? int(controller->sourceShown(first.toInt(), false))
                                                                         : -1;
        if (kind == QLatin1String("audio")) {
            const QString source = rest.section(QLatin1Char('.'), 0, -2);
            for (const QVariant &entry : outputs->allChannels())
                if (entry.toMap().value(QStringLiteral("source")).toString() == source)
                    return entry.toMap().value(QStringLiteral("muted")).toBool();
        } else if (kind == QLatin1String("media")) {
            const QVariantMap media = controller->mediaState(first.toInt());
            if (!media.isEmpty())
                return !media.value(QStringLiteral("paused")).toBool() && !media.value(QStringLiteral("ended")).toBool();
        } else if (kind == QLatin1String("keygroup")) {
            for (const QVariant &entry : controller->keyGroups())
                if (entry.toMap().value(QStringLiteral("group")).toString() == rest)
                    return entry.toMap().value(QStringLiteral("on")).toBool();
        } else if (kind == QLatin1String("key")) {
            for (const QVariant &entry : controller->keys())
                if (const QVariantMap key = entry.toMap();
                    key.value(QStringLiteral("group")).toInt() == 0 && keyState(key) == id)
                    return key.value(QStringLiteral("on")).toBool();
        } else if (kind == QLatin1String("graphic")) {
            for (const QVariant &entry : controller->graphics())
                if (entry.toMap().value(QStringLiteral("id")).toString() == rest)
                    return entry.toMap().value(QStringLiteral("active")).toBool();
        } else if (kind == QLatin1String("camera")) {
            const QVariantMap camera = controller->cameraState(first.toInt(), second);
            if (!camera.isEmpty())
                return camera.value(QStringLiteral("inProgram")).toBool();
        } else if (kind == QLatin1String("macro")) {
            if (const SceneSwitcher *switcher = SceneSwitcher::instance())
                for (const QVariant &entry : switcher->macros())
                    if (entry.toMap().value(QStringLiteral("id")).toString() == rest)
                        return switcher->active().contains(QVariant(rest.toInt()));
        }
        return -1;
    }

private:
    /* By what it shows, as its hotkeys: key numbers are not kept. */
    static QString keyState(const QVariantMap &key)
    {
        const bool scene = key.value(QStringLiteral("kind")).toString() == QLatin1String("scene");
        return QStringLiteral("key.%1.%2").arg(scene ? QStringLiteral("scene") : QStringLiteral("source"),
                                                key.value(scene ? QStringLiteral("scene") : QStringLiteral("source")).toString());
    }

    PluginBridge()
    {
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
            while (!m_captures.empty())
                stop(m_captures.begin()->first);
        });
    }

    static bool ownSource(const SourceSettings &settings, const std::string &plugin)
    {
        const auto found = settings.find("plugin");
        if (found == settings.end())
            return false;
        for (const PluginSourceKind &kind : PluginManager::instance().sourceKinds())
            if (kind.id == found->second)
                return kind.plugin == plugin;
        return false;
    }

    /* Which channels a capture's sound is made of; again after every change
     * of the sources or scenes. */
    media::AudioTapSpec tapSpec(const Capture &capture) const
    {
        EngineController *controller = EngineController::instance();
        media::AudioTapSpec spec;
        if (capture.excludeOwn)
            for (const auto &record : controller->m_sources)
                if (ownSource(record.settings, capture.plugin))
                    spec.exclude.insert(std::to_string(record.id));
        if (capture.audioFrom == FLUX_CAPTURE_PROGRAM ||
            (capture.audioFrom == FLUX_CAPTURE_PREVIEW && !controller->m_studioMode))
            return spec;
        spec.listedOnly = true;
        if (capture.audioFrom == FLUX_CAPTURE_SOURCE) {
            spec.only.insert(capture.audioId);
            spec.exclude.clear(); /* the one asked for */
            return spec;
        }
        const SceneId scene = capture.audioFrom == FLUX_CAPTURE_PREVIEW
                                  ? controller->m_preview
                                  : SceneId(std::strtoull(capture.audioId.c_str(), nullptr, 10));
        for (const SourceId id : controller->sceneSources(scene))
            spec.only.insert(std::to_string(id));
        for (const EngineController::AudioSourceInfo &info : controller->audioSources())
            if (info.global)
                spec.only.insert(std::to_string(info.id));
        return spec;
    }

    void watch(EngineController *controller)
    {
        if (m_watching)
            return;
        m_watching = true;
        const auto refresh = [this] {
            if (OutputController *outputs = OutputController::instance())
                for (const auto &[raw, capture] : m_captures)
                    if (capture->tap)
                        outputs->m_manager->mixer().setTap(capture->tap, tapSpec(*capture));
        };
        connect(controller, &EngineController::audioSourcesChanged, this, refresh);
        connect(controller, &EngineController::scenesChanged, this, refresh);
    }

    void updateSinks()
    {
        std::vector<std::shared_ptr<media::VideoFrameSink>> sinks;
        for (const auto &[raw, capture] : m_captures)
            if (capture->sink)
                sinks.push_back(capture->sink);
        OutputController::instance()->m_manager->setExtraSinks(std::move(sinks));
    }

    std::map<Capture *, std::unique_ptr<Capture>> m_captures;
    bool m_watching = false;
};

namespace flux::broadcaster::ui {

void install_plugin_services()
{
    PluginAppServices services;
    services.captureStart = [](const std::string &plugin, const FluxCaptureInfo &info) {
        return PluginBridge::instance().start(plugin, info);
    };
    services.captureStop = [](void *capture) { PluginBridge::instance().stop(capture); };
    services.list = [](const std::string &plugin, std::uint32_t kind) {
        return PluginBridge::instance().list(plugin, kind);
    };
    services.addSource = [](const std::string &plugin, const std::string &sourceId, const std::string &name,
                            const SourceSettings &settings) {
        return PluginBridge::instance().addSource(plugin, sourceId, name, settings);
    };
    services.showSettings = [](const std::string &plugin, const std::string &id) {
        if (EngineController *controller = EngineController::instance())
            emit controller->pluginSettingsRequested(QString::fromStdString("plugin:" + plugin + "/" + id));
    };
    services.setDockBadge = [](const std::string &plugin, const std::string &dock, std::uint32_t badge,
                               std::uint32_t alternate) {
        if (EngineController *controller = EngineController::instance())
            controller->setPluginDockBadge(QString::fromStdString("plugin:" + plugin + "/" + dock), int(badge),
                                           int(alternate));
    };
    services.actions = [] { return PluginBridge::instance().actions(); };
    services.runAction = [](const std::string &id, bool pressed) { return PluginBridge::instance().runAction(id, pressed); };
    services.states = [] { return PluginBridge::instance().states(); };
    services.state = [](const std::string &id) { return PluginBridge::instance().state(id); };
    services.automationChanged = [] {
        if (SceneSwitcher *switcher = SceneSwitcher::instance())
            switcher->look();
    };
    services.collection = [] { return Workspace::instance()->collection().toStdString(); };
    services.dataFolder = [](const std::string &plugin) {
        const QString folder =
            Workspace::instance()->dataRoot() + QStringLiteral("/plugin-config/") + QString::fromStdString(plugin);
        QDir().mkpath(folder);
        return folder.toStdString();
    };
    services.language = [] { return Languages::instance()->current().toStdString(); };
    PluginManager::instance().setAppServices(std::move(services));
}

} // namespace flux::broadcaster::ui
