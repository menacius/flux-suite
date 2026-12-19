#pragma once

/* Plugins (sdk/include/flux-broadcaster-plugin.h): DLLs with a C ABI that
 * add audio filters, sources and remote API requests.
 *
 * The manager loads them at start-up, before the scene collection, and
 * keeps what they registered. Audio filters reach the mixer through
 * media::set_extra_audio_filters; sources are SourceKind::Plugin with the
 * plugin's source id in the "plugin" setting; remote requests go through
 * callVendor. Plugins stay loaded until the program ends. */

#include "../sources/queued-video-source.h"

#include "flux-broadcaster-plugin.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

struct PluginParam {
    std::string key, label, unit;
    double min = 0, max = 1, step = 0.01, defaultValue = 0;
};

struct PluginInfo {
    std::string name;  /* the DLL's file name, without .dll */
    std::string path;
    bool loaded = false;
    std::string error; /* why it did not load */
    std::vector<std::string> offers; /* "audio filter Tremolo", "source Plasma", "vendor example" */
};

struct PluginAudioFilterKind {
    std::string id, label, plugin;
    std::vector<PluginParam> params;
};

struct PluginSourceKind {
    std::string id, label, plugin;
    std::vector<PluginParam> params;
    bool hasAudio = false;
};

class PluginManager {
public:
    static PluginManager &instance();

    /* Loads every *.dll of the folder (missing folder: nothing). */
    void loadFolder(const std::string &folderUtf8);
    /* Unloads every plugin; sources and filters made by them must be gone. */
    void unloadAll();

    std::vector<PluginInfo> plugins() const;
    std::vector<PluginAudioFilterKind> audioFilterKinds() const;
    std::vector<PluginSourceKind> sourceKinds() const;
    bool hasSourceKind(const std::string &id) const;

    /* Remote API: CallVendorRequest. found is false for an unknown vendor. */
    bool callVendor(const std::string &vendor, const std::string &requestType, const std::string &requestJson,
                    std::string &responseJson, std::string &comment, bool &found);
    /* Where VendorEvents go (the remote server); any thread. */
    using VendorEventSink =
        std::function<void(const std::string &vendor, const std::string &eventType, const std::string &eventJson)>;
    void setVendorEventSink(VendorEventSink sink);

    /* Plugin log lines go here as well as to %TEMP%\flux-broadcaster-plugins.log. */
    std::vector<std::string> recentLog() const;

    /* Internal, for the host functions and the objects plugins make. */
    struct Plugin;
    struct AudioFilterEntry;
    struct SourceEntry;
    const AudioFilterEntry *audioFilter(const std::string &id) const;
    const SourceEntry *source(const std::string &id) const;
    void log(const Plugin *plugin, int level, const std::string &message);
    void vendorEvent(const std::string &vendor, const std::string &type, const std::string &json);
    bool registerAudioFilter(Plugin *plugin, const FluxAudioFilterInfo *info);
    bool registerSource(Plugin *plugin, const FluxSourceInfo *info);
    bool registerVendor(Plugin *plugin, const char *vendor, FluxVendorRequestHandler handler);

private:
    PluginManager();
    ~PluginManager();
    void loadOne(const std::wstring &path);

    mutable std::mutex m_mutex;
    std::vector<std::unique_ptr<Plugin>> m_plugins;
    std::vector<PluginInfo> m_failed;
    std::map<std::string, std::unique_ptr<AudioFilterEntry>> m_audioFilters;
    std::map<std::string, std::unique_ptr<SourceEntry>> m_sources;
    struct Vendor {
        Plugin *plugin;
        FluxVendorRequestHandler handler;
    };
    std::map<std::string, Vendor> m_vendors;
    VendorEventSink m_vendorSink;
    std::vector<std::string> m_log;
    bool m_hooked = false;
};

/* A source made by a plugin. Without the plugin installed it shows nothing
 * and says so. Settings: "plugin" (the plugin's source id) and one number
 * per parameter, by key. */
class PluginSource final : public QueuedVideoSource {
public:
    PluginSource(const std::string &kindId, const SourceSettings &settings);
    ~PluginSource() override;

    SourceKind kind() const override { return SourceKind::Plugin; }
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override;

    /* From the plugin, any thread. */
    void pushVideo(const FluxVideoFrame &frame);
    void pushAudio(const float *samples, std::uint32_t frames, double time);
    void setStatus(const std::string &status);

    /* What the plugin pushes to (FluxSourceHandle): this source, until it goes. */
    struct Handle {
        PluginSource *source = nullptr;
    };

private:
    class Audio;
    std::string m_kindId;
    const PluginManager::SourceEntry *m_entry = nullptr;
    void *m_instance = nullptr;
    std::unique_ptr<Handle> m_handle;
    std::shared_ptr<Audio> m_audio;
    mutable std::mutex m_statusMutex;
    std::string m_status;
};

} // namespace flux::broadcaster::engine
