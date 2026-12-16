#include "broadcaster-title-server.h"

#include "standalone-editor-host.h"
#include "standalone-obs-graphics-runtime.h"

#include "cache-manager.h"
#include "editor-host-interfaces.h"
#include "effect-extension-catalog.h"
#include "effect-runtime.h"
#include "obs-title-preview-renderer.h"
#include "title-assets.h"
#include "title-data.h"
#include "title-localization.h"
#include "title-preview-renderer.h"
#include "title-source.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFontDatabase>
#include <QTimer>

#include <obs.h>
#include <util/platform.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>

#if defined(_WIN32)
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <fcntl.h>
#include <io.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kProtocolVersion = 1;
constexpr int kTextures = 3;

std::vector<std::string> split_tabs(const std::string &line)
{
    std::vector<std::string> fields;
    std::string field;
    std::istringstream stream(line);
    while (std::getline(stream, field, '\t'))
        fields.push_back(field);
    return fields;
}

std::string clean(std::string text)
{
    for (char &c : text)
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
    return text;
}

void send_line(const std::string &line)
{
    /* The main thread and the graphics thread both write. */
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

/* DXGI index of the adapter with this LUID ("high:low" in hex), the order
 * libobs enumerates in; 0 when it is not found. */
std::uint32_t adapter_index_for_luid(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char(':'));
    if (parts.size() != 2)
        return 0;
    bool okHigh = false, okLow = false;
    const LONG high = LONG(parts[0].toLongLong(&okHigh, 16));
    const DWORD low = DWORD(parts[1].toULongLong(&okLow, 16));
    if (!okHigh || !okLow)
        return 0;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return 0;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (desc.AdapterLuid.HighPart == high && desc.AdapterLuid.LowPart == low)
            return index;
    }
    return 0;
}

struct Attached {
    std::string key;
    obs_source_t *source = nullptr;
    gs_texrender_t *texrender = nullptr;
    std::uint32_t width = 0, height = 0;
    ComPtr<ID3D11Texture2D> textures[kTextures];
    HANDLE textureHandles[kTextures] = {};
    ComPtr<ID3D11Fence> ready;
    HANDLE readyHandle = nullptr;
    ComPtr<ID3D11Fence> release;
    std::uint64_t serial = 0;
    std::string lastStatus;
    int lastState = 0; /* 0 off, 1 on air, 2 outro */
};

class TitleServer {
public:
    explicit TitleServer(std::uint32_t fps) : fps_(fps) {}

    bool start(std::string *error)
    {
        obs_enter_graphics();
        auto *device = static_cast<ID3D11Device *>(gs_get_device_obj());
        if (device) {
            device->QueryInterface(IID_PPV_ARGS(&device_));
            device->GetImmediateContext(&context_);
            if (context_)
                context_.As(&context4_);
        }
        obs_leave_graphics();
        if (!device_ || !context4_) {
            *error = "The graphics device has no shared-fence support (D3D11.4).";
            return false;
        }
        obs_add_main_render_callback(&TitleServer::render_callback, this);
        return true;
    }

    void stop()
    {
        obs_remove_main_render_callback(&TitleServer::render_callback, this);
        std::vector<std::string> keys;
        {
            std::lock_guard lock(mutex_);
            for (const auto &[key, value] : attached_)
                keys.push_back(key);
        }
        for (const auto &key : keys)
            detach(key);
    }

    void handle(const std::string &line)
    {
        const auto fields = split_tabs(line);
        if (fields.empty())
            return;
        std::fprintf(stderr, "[title server] %.3f command: %s\n", os_gettime_ns() / 1e9, line.c_str());
        const std::string &command = fields[0];
        if (command == "list")
            list();
        else if (command == "attach" && fields.size() >= 4)
            attach(fields[1], fields[2], std::strtoull(fields[3].c_str(), nullptr, 10));
        else if (command == "detach" && fields.size() >= 2)
            detach(fields[1]);
        else if (command == "cue" && fields.size() >= 3)
            with_source(fields[1], [&](obs_source_t *source) { title_source_cue(source, std::atoi(fields[2].c_str())); });
        else if (command == "uncue" && fields.size() >= 2)
            with_source(fields[1], [](obs_source_t *source) { title_source_uncue(source); });
        else if (command == "quit")
            QCoreApplication::quit();
    }

    /* Main thread, every 50 ms: cue state of every title, when it changed. */
    void publish_status()
    {
        std::vector<std::string> lines;
        {
            std::lock_guard lock(mutex_);
            for (auto &[key, title] : attached_) {
                const TitleSourceCueStatus status = title_source_cue_status(title->source);
                char remaining[32];
                std::snprintf(remaining, sizeof(remaining), "%.1f", status.remaining_seconds);
                const std::string line = "status\t" + key + "\t" + (status.active ? "1" : "0") + "\t" +
                                         (status.ending ? "1" : "0") + "\t" + (status.pending ? "1" : "0") +
                                         "\t" + remaining;
                if (line != title->lastStatus) {
                    title->lastStatus = line;
                    lines.push_back(line);
                    std::fprintf(stderr, "[title server] %.3f %s\n", os_gettime_ns() / 1e9, line.c_str());
                }
            }
        }
        for (const auto &line : lines)
            send_line(line);
    }

private:
    template <typename F> void with_source(const std::string &key, F &&action)
    {
        std::lock_guard lock(mutex_);
        const auto found = attached_.find(key);
        if (found != attached_.end())
            action(found->second->source);
    }

    void list()
    {
        for (const auto &title : TitleDataStore::instance().titles()) {
            if (!title)
                continue;
            char duration[32];
            std::snprintf(duration, sizeof(duration), "%.3f", title->duration);
            send_line("title\t" + clean(title->id) + "\t" + clean(title->name) + "\t" +
                      std::to_string(title->width) + "\t" + std::to_string(title->height) + "\t" + duration);
        }
        send_line("titles-end");
    }

    void attach(const std::string &key, const std::string &titleId, std::uint64_t releaseHandle)
    {
        detach(key);
        const auto fail = [&](const std::string &message) {
            if (releaseHandle)
                CloseHandle(HANDLE(releaseHandle));
            send_line("failed\t" + key + "\t" + clean(message));
        };
        /* A title id from the store, or a title file (.fxm, .fxmt), which
         * is imported into the store first. */
        std::shared_ptr<Title> title = TitleDataStore::instance().get_title(titleId);
        if (!title && QFileInfo::exists(QString::fromStdString(titleId))) {
            std::string import_error;
            title = TitleDataStore::instance().import_title(titleId, &import_error, nullptr);
            if (!title) {
                fail("Could not import the title: " + import_error);
                return;
            }
        }
        if (!title) {
            fail("Title not found");
            return;
        }
        auto entry = std::make_unique<Attached>();
        entry->key = key;
        entry->width = std::uint32_t(std::max(1, title->width));
        entry->height = std::uint32_t(std::max(1, title->height));

        obs_enter_graphics();
        bool ok = device_->OpenSharedFence(HANDLE(releaseHandle), IID_PPV_ARGS(&entry->release)) == S_OK &&
                  device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&entry->ready)) == S_OK &&
                  entry->ready->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &entry->readyHandle) == S_OK;
        for (int index = 0; ok && index < kTextures; ++index) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = entry->width;
            desc.Height = entry->height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
            ComPtr<IDXGIResource1> resource;
            ok = device_->CreateTexture2D(&desc, nullptr, &entry->textures[index]) == S_OK &&
                 entry->textures[index].As(&resource) == S_OK &&
                 resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                              nullptr, &entry->textureHandles[index]) == S_OK;
        }
        if (ok)
            entry->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        obs_leave_graphics();
        CloseHandle(HANDLE(releaseHandle)); /* the fence keeps its own reference */
        if (!ok || !entry->texrender) {
            release_resources(*entry);
            send_line("failed\t" + key + "\t" + "Could not create the shared textures");
            return;
        }

        obs_data_t *settings = obs_data_create();
        obs_data_set_string(settings, PROP_TITLE_ID, title->id.c_str());
        const std::string name = "Flux Broadcaster " + key;
        entry->source = obs_source_create("flux_motion_source", name.c_str(), settings, nullptr);
        obs_data_release(settings);
        if (!entry->source) {
            release_resources(*entry);
            fail("Could not create the title source");
            return;
        }
        /* On air from the title source's point of view: it plays, takes
         * cues and renders like a source in OBS's program. */
        obs_source_inc_active(entry->source);
        obs_source_inc_showing(entry->source);

        const std::string reply = "attached\t" + key + "\t" + std::to_string(entry->width) + "\t" +
                                  std::to_string(entry->height) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[0])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[1])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[2])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->readyHandle));
        {
            std::lock_guard lock(mutex_);
            attached_[key] = std::move(entry);
        }
        send_line(reply);
    }

    void detach(const std::string &key)
    {
        std::unique_ptr<Attached> entry;
        {
            /* The render callback holds the graphics context while it walks
             * the list; taking it here waits for a frame in progress. */
            obs_enter_graphics();
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found != attached_.end()) {
                entry = std::move(found->second);
                attached_.erase(found);
            }
            obs_leave_graphics();
        }
        if (!entry)
            return;
        if (entry->source) {
            obs_source_dec_showing(entry->source);
            obs_source_dec_active(entry->source);
            obs_source_release(entry->source);
            entry->source = nullptr;
        }
        release_resources(*entry);
    }

    void release_resources(Attached &entry)
    {
        obs_enter_graphics();
        if (entry.texrender)
            gs_texrender_destroy(entry.texrender);
        entry.texrender = nullptr;
        for (auto &texture : entry.textures)
            texture.Reset();
        entry.ready.Reset();
        entry.release.Reset();
        obs_leave_graphics();
        for (HANDLE &handle : entry.textureHandles) {
            if (handle)
                CloseHandle(handle);
            handle = nullptr;
        }
        if (entry.readyHandle)
            CloseHandle(entry.readyHandle);
        entry.readyHandle = nullptr;
    }

    static void render_callback(void *param, uint32_t, uint32_t)
    {
        static_cast<TitleServer *>(param)->render();
    }

    /* libobs graphics thread, once per video frame, with the graphics
     * context held. */
    void render()
    {
        std::lock_guard lock(mutex_);
        bool submitted = false;
        for (auto &[key, entry] : attached_) {
            const std::uint64_t next = entry->serial + 1;
            /* Writing serial s reuses the index of s - 3: only once the
             * broadcaster has seen s - 2 can no frame of its still read it. */
            if (next > 2 && entry->release->GetCompletedValue() + 2 < next)
                continue;
            gs_texrender_reset(entry->texrender);
            if (!gs_texrender_begin(entry->texrender, entry->width, entry->height))
                continue;
            vec4 transparent;
            vec4_zero(&transparent);
            gs_clear(GS_CLEAR_COLOR, &transparent, 0.0f, 0);
            gs_ortho(0.0f, float(entry->width), 0.0f, float(entry->height), -100.0f, 100.0f);
            gs_blend_state_push();
            gs_reset_blend_state();
            obs_source_video_render(entry->source);
            gs_blend_state_pop();
            gs_texrender_end(entry->texrender);

            gs_texture_t *texture = gs_texrender_get_texture(entry->texrender);
            auto *source = texture ? static_cast<ID3D11Texture2D *>(gs_texture_get_obj(texture)) : nullptr;
            if (!source)
                continue;
            context_->CopyResource(entry->textures[next % kTextures].Get(), source);
            context4_->Signal(entry->ready.Get(), next);
            entry->serial = next;
            submitted = true;
            /* The first frame drawn in a new cue state (on air, outro, off):
             * the broadcaster measures when it reaches the program. */
            const TitleSourceCueStatus cue = title_source_cue_status(entry->source);
            const int state = !cue.active ? 0 : cue.ending ? 2 : 1;
            if (state != entry->lastState) {
                entry->lastState = state;
                send_line("cue-frame\t" + key + "\t" + std::to_string(next) + "\t" + std::to_string(state));
            }
        }
        if (submitted)
            context_->Flush();
    }

    std::uint32_t fps_;
    ComPtr<ID3D11Device5> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11DeviceContext4> context4_;
    std::mutex mutex_;
    std::map<std::string, std::unique_ptr<Attached>> attached_;
};

} // namespace

int run_broadcaster_title_server(const QString &obs_bin_root, const QString &config_root,
                                 const QString &project_scope, const QString &data_root,
                                 const QString &adapter_luid, double fps)
{
    if (_setmode(_fileno(stdout), _O_BINARY) == -1 || _setmode(_fileno(stdin), _O_BINARY) == -1)
        return 40;

    /* Without a store of its own, use the Flux Motion editor's: titles made
     * there show up here. */
    if (config_root.isEmpty())
        QCoreApplication::setApplicationName(QStringLiteral("Flux Motion"));
    const QString standalone_data_root = fxm::editor::resolve_standalone_data_root(data_root);
    fxm::editor::StandaloneEditorHost editor_host(nullptr);
    fxm::editor::StandaloneAssetPathProvider asset_paths(standalone_data_root.toStdString());
    fxm::editor::StandaloneHostContextProvider host_context(config_root.toStdString(),
                                                            project_scope.toStdString());
    fxm::editor::StandaloneFrameRateProvider frame_rate;
    fxm::editor::StandaloneLogger logger;
    fxm::editor::StandaloneTranslationProvider translations(standalone_data_root.toStdString());
    fxm::set_logger(&logger);
    fxm::set_host_context_provider(&host_context);
    fxm::set_asset_path_provider(&asset_paths);
    fxm_set_asset_path_provider(&asset_paths);
    fxm_set_translation_provider(&translations);
    fxm::editor_host::set_editor_host(&editor_host);
    fxm::set_frame_rate_provider(&frame_rate);
    TitleDataStore::instance().load();

    const std::uint32_t rate = std::uint32_t(std::clamp(std::lround(fps > 0 ? fps : 60.0), 1L, 240L));
    int result = 0;
    {
        auto graphics = std::make_unique<fxm::editor::StandaloneObsGraphicsRuntime>(
            obs_bin_root, 1920, 1080, rate, 1, adapter_index_for_luid(adapter_luid));
        if (!graphics->ready()) {
            std::fprintf(stderr, "%s\n", graphics->error().toUtf8().constData());
            result = 41;
        } else {
            /* Title sources output audio; libobs needs an audio pipeline for
             * them even though this process does not play it. */
            obs_audio_info audio{};
            audio.samples_per_sec = 48000;
            audio.speakers = SPEAKERS_STEREO;
            obs_reset_audio(&audio);

            fxm::rendering::set_title_preview_renderer(&fxm::obs_plugin::obs_title_preview_renderer());
            FxmEffectExtensionCatalog::instance().reload();
            QFontDatabase fonts;
            (void)fonts.families();
            (void)builtin_effect_descriptors();
            title_source_register();

            TitleServer server(rate);
            std::string error;
            if (!server.start(&error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                result = 42;
            } else {
                /* Commands arrive on stdin; a reader thread hands each line
                 * to the main thread. End of input means the broadcaster
                 * closed: quit. */
                std::thread reader([&server] {
                    char buffer[4096];
                    while (std::fgets(buffer, sizeof(buffer), stdin)) {
                        std::string line(buffer);
                        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
                            line.pop_back();
                        QMetaObject::invokeMethod(
                            QCoreApplication::instance(), [&server, line] { server.handle(line); },
                            Qt::QueuedConnection);
                    }
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [] { QCoreApplication::quit(); },
                                              Qt::QueuedConnection);
                });
                reader.detach();

                QTimer status;
                QObject::connect(&status, &QTimer::timeout, [&server] { server.publish_status(); });
                status.start(50);
                send_line("ready\t" + std::to_string(kProtocolVersion));
                QCoreApplication::exec();
                status.stop();
                server.stop();
            }
            release_title_gpu_render_resources();
            CacheManager::instance().shutdownWorker();
            FxmEffectExtensionCatalog::instance().shutdown();
            fxm::rendering::set_title_preview_renderer(nullptr);
        }
    }
    TitleDataStore::instance().shutdownSaveWorker();
    fxm::editor_host::set_editor_host(nullptr);
    fxm::set_asset_path_provider(nullptr);
    fxm::set_host_context_provider(nullptr);
    fxm::set_logger(nullptr);
    /* The reader thread may still block on stdin; leave without joining. */
    std::fflush(stdout);
    _exit(result);
}

#else

int run_broadcaster_title_server(const QString &, const QString &, const QString &, const QString &,
                                 const QString &, double)
{
    return 40;
}

#endif
