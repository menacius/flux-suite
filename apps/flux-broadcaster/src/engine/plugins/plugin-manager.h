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
    /* As it describes itself, else from what it offers (plugins()). icon: one
     * of the app's names, "qrc:/...", or empty. */
    std::string title, icon, version, author, description;
    bool loaded = false;
    bool disabled = false; /* turned off by the user: the DLL was not loaded */
    std::string error; /* why it did not load */
    std::vector<std::string> offers; /* "audio filter Tremolo", "source Plasma", "vendor example" */
};

struct PluginAudioFilterKind {
    std::string id, label, plugin;
    std::vector<PluginParam> params;
};

struct PluginFilterParam {
    std::string key, label, unit;
    std::uint32_t type = 0; /* FluxParamType */
    double min = 0, max = 1, step = 0.01, defaultValue = 0;
    std::vector<std::string> options;
};

struct PluginVideoFilterKind {
    std::string id, label, plugin;
    std::vector<PluginFilterParam> params;
    std::uint32_t flags = 0; /* FluxVideoFilterFlags */
};

/* A registered video filter: the plugin's calls and its data. */
struct PluginVideoFilterEntry {
    PluginVideoFilterKind kind;
    FluxVideoFilterInfo info{};
    void *const *pluginData = nullptr; /* the plugin's, known once it has loaded */
};

struct PluginPage {
    std::string plugin, id, title, qmlUrl;
};

/* A plugin's type of condition or action in Scene Automations. */
struct PluginAutomation {
    std::string plugin, id, label;
    bool action = false; /* else a condition */
};

struct PluginAction {
    std::string id, group, label, state;
    bool holds = false;
};

/* A command a plugin registered for hotkeys. keys: its default, or empty. */
struct PluginHotkey {
    std::string plugin, id, label, keys;
    bool holds = false;
};

struct PluginState {
    std::string id, group, label;
};

struct PluginDock {
    std::string plugin, id, title, icon, qmlUrl;
};

struct PluginSettingsField {
    std::uint32_t type = 0;
    std::string key, label, value, placeholder;
    std::vector<std::pair<std::string, std::string>> choices; /* value, label */
    bool enabled = true;
};

/* What only the application can do for a plugin; set by the interface. Every
 * call is on the interface thread; plugin is the DLL's name. */
struct PluginAppServices {
    std::function<void *(const std::string &plugin, const FluxCaptureInfo &info)> captureStart;
    std::function<void(void *capture)> captureStop;
    std::function<std::vector<std::pair<std::string, std::string>>(const std::string &plugin, std::uint32_t kind)> list;
    std::function<bool(const std::string &plugin, const std::string &sourceId, const std::string &name,
                       const SourceSettings &settings)>
        addSource;
    std::function<void(const std::string &plugin, const std::string &id)> showSettings;
    std::function<void(const std::string &plugin, const std::string &dock, std::uint32_t badge, std::uint32_t alternate)>
        setDockBadge;
    std::function<std::string()> language;
    std::function<std::vector<PluginAction>()> actions;
    std::function<bool(const std::string &id, bool pressed)> runAction;
    std::function<std::vector<PluginState>()> states;
    std::function<int(const std::string &id)> state;
    std::function<void()> automationChanged;
    std::function<std::string()> collection;
    std::function<std::string(const std::string &plugin)> dataFolder;
};

struct PluginSourceKind {
    std::string id, label, plugin;
    std::vector<PluginParam> params;
    bool hasAudio = false;
};

class PluginManager {
public:
    static PluginManager &instance();

    /* The plugins (DLL names, any case) loadFolder leaves alone. */
    void setDisabled(const std::vector<std::string> &names) { m_disabled = names; }
    /* Loads every *.dll of the folder (missing folder: nothing). */
    void loadFolder(const std::string &folderUtf8);
    /* Unloads every plugin; sources and filters made by them must be gone. */
    void unloadAll();

    std::vector<PluginInfo> plugins() const;
    std::vector<PluginAudioFilterKind> audioFilterKinds() const;
    std::vector<PluginSourceKind> sourceKinds() const;
    std::vector<PluginVideoFilterKind> videoFilterKinds() const;
    /* nullptr when no loaded plugin has it; stays until unloadAll. */
    const PluginVideoFilterEntry *videoFilter(const std::string &id) const;
    bool hasSourceKind(const std::string &id) const;
    std::vector<PluginDock> docks() const;
    void *dockBackend(const std::string &plugin, const std::string &id) const; /* a QObject* */
    std::vector<PluginPage> settingsPages() const;
    std::vector<PluginSettingsField> describeSettings(const std::string &plugin, const std::string &id) const;
    void changeSetting(const std::string &plugin, const std::string &id, const std::string &key,
                       const std::string &value);
    void *settingsBackend(const std::string &plugin, const std::string &id) const; /* a QObject* */
    std::vector<PluginAutomation> automations() const;
    /* False when the plugin is missing or off. */
    bool hasAutomation(const std::string &plugin, const std::string &id, bool action) const;
    std::vector<PluginSettingsField> describeAutomation(const std::string &plugin, const std::string &id, bool action,
                                                        const SourceSettings &settings) const;
    bool testAutomation(const std::string &plugin, const std::string &id, const SourceSettings &settings) const;
    void runAutomation(const std::string &plugin, const std::string &id, const SourceSettings &settings) const;
    std::vector<PluginHotkey> hotkeys() const;
    void runHotkey(const std::string &plugin, const std::string &id, bool pressed) const;
    void setAppServices(PluginAppServices services) { m_services = std::move(services); }
    const PluginAppServices &appServices() const { return m_services; }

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
    bool registerDock(Plugin *plugin, const FluxDockInfo *info);
    bool registerSettingsPage(Plugin *plugin, const FluxSettingsPageInfo *info);
    bool registerVideoFilter(Plugin *plugin, const FluxVideoFilterInfo *info);
    bool describePlugin(Plugin *plugin, const FluxPluginInfo *info);
    bool registerAutomation(Plugin *plugin, const FluxAutomationInfo *info);
    bool registerAction(Plugin *plugin, const FluxActionInfo *info);

private:
    PluginManager();
    ~PluginManager();
    void loadOne(const std::wstring &path);

    mutable std::mutex m_mutex;
    std::vector<std::unique_ptr<Plugin>> m_plugins;
    std::vector<PluginInfo> m_failed; /* and those turned off */
    std::vector<std::string> m_disabled;
    std::map<std::string, std::unique_ptr<AudioFilterEntry>> m_audioFilters;
    std::map<std::string, std::unique_ptr<SourceEntry>> m_sources;
    std::map<std::string, std::unique_ptr<PluginVideoFilterEntry>> m_videoFilters;
    struct Vendor {
        Plugin *plugin;
        FluxVendorRequestHandler handler;
    };
    std::map<std::string, Vendor> m_vendors;
    struct DockEntry {
        Plugin *plugin;
        PluginDock dock;
        void *(*backend)(void *);
    };
    std::vector<DockEntry> m_docks;
    struct SettingsEntry {
        Plugin *plugin;
        PluginPage page;
        FluxSettingsPageInfo info;
    };
    std::vector<SettingsEntry> m_settingsPages;
    struct AutomationEntry {
        Plugin *plugin = nullptr;
        PluginAutomation what;
        FluxAutomationInfo info{};
    };
    /* A copy: its callbacks run without the mutex. No plugin: not there. */
    AutomationEntry automation(const std::string &plugin, const std::string &id, bool action) const;
    std::vector<AutomationEntry> m_automations;
    struct HotkeyEntry {
        Plugin *plugin;
        PluginHotkey what;
        void (*run)(void *, const char *, int);
    };
    std::vector<HotkeyEntry> m_hotkeys;
    PluginAppServices m_services;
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
