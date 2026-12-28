#include "plugin-manager.h"

#include "video-filters.h"

#include "../media/audio-filters.h"
#include "../media/media-clock.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>

namespace flux::broadcaster::engine {

namespace {

std::string narrow(const std::wstring &wide)
{
    if (wide.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string &utf8)
{
    if (utf8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), n);
    return out;
}

std::string text(const char *s)
{
    return s ? std::string(s) : std::string();
}

std::vector<PluginParam> copy_params(const FluxParam *params, std::uint32_t count)
{
    std::vector<PluginParam> out;
    for (std::uint32_t i = 0; params && i < count; ++i) {
        PluginParam p;
        p.key = text(params[i].key);
        p.label = text(params[i].label);
        p.unit = text(params[i].unit);
        p.min = params[i].min;
        p.max = params[i].max;
        p.step = params[i].step;
        p.defaultValue = params[i].default_value;
        if (!p.key.empty())
            out.push_back(std::move(p));
    }
    return out;
}

template <typename Values>
std::vector<double> param_values(const std::vector<PluginParam> &params, const Values &lookup)
{
    std::vector<double> values;
    values.reserve(params.size());
    for (const PluginParam &p : params)
        values.push_back(std::clamp(lookup(p), std::min(p.min, p.max), std::max(p.min, p.max)));
    return values;
}

const char *level_name(int level)
{
    switch (level) {
    case FLUX_LOG_DEBUG: return "debug";
    case FLUX_LOG_WARNING: return "warning";
    case FLUX_LOG_ERROR: return "error";
    default: return "info";
    }
}

} // namespace

struct PluginManager::Plugin {
    FluxHost host{};   /* first: host functions cast back to the Plugin */
    PluginManager *manager = nullptr;
    PluginInfo info;
    HMODULE module = nullptr;
    void *data = nullptr;
    FluxPluginUnload unload = nullptr;
    bool loading = false;
};

struct PluginManager::AudioFilterEntry {
    PluginAudioFilterKind kind;
    FluxAudioFilterInfo info{};
    Plugin *plugin = nullptr;
};

struct PluginManager::SourceEntry {
    PluginSourceKind kind;
    FluxSourceInfo info{};
    Plugin *plugin = nullptr;
};

/* ---- host functions ---- */

namespace {

PluginManager::Plugin *plugin_of(const FluxHost *host)
{
    return reinterpret_cast<PluginManager::Plugin *>(const_cast<FluxHost *>(host));
}

void host_log(const FluxHost *host, int level, const char *message)
{
    if (host)
        plugin_of(host)->manager->log(plugin_of(host), level, text(message));
}

double host_now(const FluxHost *)
{
    return media::now_seconds();
}

int host_register_audio_filter(const FluxHost *host, const FluxAudioFilterInfo *info)
{
    return host && plugin_of(host)->manager->registerAudioFilter(plugin_of(host), info) ? 1 : 0;
}

int host_register_source(const FluxHost *host, const FluxSourceInfo *info)
{
    return host && plugin_of(host)->manager->registerSource(plugin_of(host), info) ? 1 : 0;
}

int host_register_vendor(const FluxHost *host, const char *vendor, FluxVendorRequestHandler handler)
{
    return host && plugin_of(host)->manager->registerVendor(plugin_of(host), vendor, handler) ? 1 : 0;
}

void host_emit_vendor_event(const FluxHost *host, const char *vendor, const char *type, const char *json)
{
    if (host)
        plugin_of(host)->manager->vendorEvent(text(vendor), text(type), json ? json : "{}");
}

int host_register_dock(const FluxHost *host, const FluxDockInfo *info)
{
    return host && plugin_of(host)->manager->registerDock(plugin_of(host), info) ? 1 : 0;
}

int host_register_settings_page(const FluxHost *host, const FluxSettingsPageInfo *info)
{
    return host && plugin_of(host)->manager->registerSettingsPage(plugin_of(host), info) ? 1 : 0;
}

void host_show_settings_page(const FluxHost *host, const char *id)
{
    if (!host || !id)
        return;
    const auto &show = plugin_of(host)->manager->appServices().showSettings;
    if (show)
        show(plugin_of(host)->info.name, id);
}

int host_register_video_filter(const FluxHost *host, const FluxVideoFilterInfo *info)
{
    return host && plugin_of(host)->manager->registerVideoFilter(plugin_of(host), info) ? 1 : 0;
}

int host_describe_plugin(const FluxHost *host, const FluxPluginInfo *info)
{
    return host && plugin_of(host)->manager->describePlugin(plugin_of(host), info) ? 1 : 0;
}

void host_list_actions(const FluxHost *host, void *context, void (*item)(void *context, const FluxAction *action))
{
    if (!host || !item)
        return;
    if (const auto &list = plugin_of(host)->manager->appServices().actions)
        for (const PluginAction &action : list()) {
            const FluxAction out{sizeof(FluxAction),   action.id.c_str(),    action.group.c_str(),
                                 action.label.c_str(), action.state.c_str(), action.holds ? 1u : 0u};
            item(context, &out);
        }
}

int host_run_action(const FluxHost *host, const char *id, int pressed)
{
    if (!host || !id)
        return 0;
    const auto &run = plugin_of(host)->manager->appServices().runAction;
    return run && run(id, pressed != 0) ? 1 : 0;
}

void host_list_states(const FluxHost *host, void *context,
                      void (*item)(void *context, const char *id, const char *group, const char *label))
{
    if (!host || !item)
        return;
    if (const auto &list = plugin_of(host)->manager->appServices().states)
        for (const PluginState &state : list())
            item(context, state.id.c_str(), state.group.c_str(), state.label.c_str());
}

int host_state(const FluxHost *host, const char *id)
{
    if (!host || !id)
        return -1;
    const auto &state = plugin_of(host)->manager->appServices().state;
    return state ? state(id) : -1;
}

int host_register_automation(const FluxHost *host, const FluxAutomationInfo *info)
{
    return host && plugin_of(host)->manager->registerAutomation(plugin_of(host), info) ? 1 : 0;
}

int host_register_action(const FluxHost *host, const FluxActionInfo *info)
{
    return host && plugin_of(host)->manager->registerAction(plugin_of(host), info) ? 1 : 0;
}

void host_automation_changed(const FluxHost *host)
{
    if (!host)
        return;
    if (const auto &changed = plugin_of(host)->manager->appServices().automationChanged)
        changed();
}

const char *host_collection(const FluxHost *)
{
    static std::string name; /* the interface thread only */
    const auto &ask = PluginManager::instance().appServices().collection;
    name = ask ? ask() : std::string();
    return name.c_str();
}

const char *host_data_folder(const FluxHost *host)
{
    static std::string folder; /* the interface thread only */
    const auto &ask = PluginManager::instance().appServices().dataFolder;
    folder = host && ask ? ask(plugin_of(host)->info.name) : std::string();
    return folder.c_str();
}

const char *host_language(const FluxHost *)
{
    /* The same for the life of the app: kept once. */
    static const std::string language = [] {
        const auto &ask = PluginManager::instance().appServices().language;
        return ask ? ask() : std::string("en");
    }();
    return language.c_str();
}

void host_set_dock_badge(const FluxHost *host, const char *dock, uint32_t badge, uint32_t alternate)
{
    if (!host || !dock)
        return;
    const auto &set = plugin_of(host)->manager->appServices().setDockBadge;
    if (set)
        set(plugin_of(host)->info.name, dock, badge, alternate);
}

FluxCapture *host_capture_start(const FluxHost *host, const FluxCaptureInfo *info)
{
    if (!host || !info || info->size < sizeof(FluxCaptureInfo))
        return nullptr;
    const auto &start = plugin_of(host)->manager->appServices().captureStart;
    return start ? static_cast<FluxCapture *>(start(plugin_of(host)->info.name, *info)) : nullptr;
}

void host_capture_stop(const FluxHost *host, FluxCapture *capture)
{
    if (!host || !capture)
        return;
    if (const auto &stop = plugin_of(host)->manager->appServices().captureStop)
        stop(capture);
}

void host_list(const FluxHost *host, std::uint32_t kind, void *context,
               void (*item)(void *context, const char *id, const char *name))
{
    if (!host || !item)
        return;
    if (const auto &list = plugin_of(host)->manager->appServices().list)
        for (const auto &[id, name] : list(plugin_of(host)->info.name, kind))
            item(context, id.c_str(), name.c_str());
}

int host_add_source(const FluxHost *host, const char *source_id, const char *name, const FluxSetting *settings,
                    std::uint32_t count)
{
    if (!host || !source_id)
        return 0;
    const auto &add = plugin_of(host)->manager->appServices().addSource;
    if (!add)
        return 0;
    SourceSettings values;
    for (std::uint32_t i = 0; settings && i < count; ++i)
        if (settings[i].key && *settings[i].key)
            values[settings[i].key] = text(settings[i].value);
    return add(plugin_of(host)->info.name, source_id, text(name), values) ? 1 : 0;
}

} // namespace

namespace {

void host_push_video(FluxSourceHandle *handle, const FluxVideoFrame *frame)
{
    auto *h = reinterpret_cast<PluginSource::Handle *>(handle);
    if (h && h->source && frame && frame->size >= sizeof(FluxVideoFrame))
        h->source->pushVideo(*frame);
}

void host_push_audio(FluxSourceHandle *handle, const float *samples, std::uint32_t frames, double time)
{
    auto *h = reinterpret_cast<PluginSource::Handle *>(handle);
    if (h && h->source && samples && frames > 0)
        h->source->pushAudio(samples, frames, time);
}

void host_set_status(FluxSourceHandle *handle, const char *status)
{
    auto *h = reinterpret_cast<PluginSource::Handle *>(handle);
    if (h && h->source)
        h->source->setStatus(text(status));
}

} // namespace

/* ---- the manager ---- */

PluginManager &PluginManager::instance()
{
    static PluginManager manager;
    return manager;
}

PluginManager::PluginManager() = default;

PluginManager::~PluginManager()
{
    /* Plugins stay loaded to the end: unloading a DLL while static
     * destructors run elsewhere is not worth the risk. */
    for (auto &plugin : m_plugins)
        plugin->module = nullptr;
}

void PluginManager::loadFolder(const std::string &folderUtf8)
{
    if (!m_hooked) {
        m_hooked = true;
        media::set_extra_audio_filters(
            [](const media::AudioFilterSpec &spec) -> std::unique_ptr<media::AudioFilter> {
                const AudioFilterEntry *entry = PluginManager::instance().audioFilter(spec.kind);
                if (!entry)
                    return nullptr;
                class Filter final : public media::AudioFilter {
                public:
                    Filter(const AudioFilterEntry *entry, void *instance) : m_entry(entry), m_instance(instance) {}
                    ~Filter() override { m_entry->info.destroy(m_instance); }
                    void process(float *samples, std::uint32_t frames) override
                    {
                        m_entry->info.process(m_instance, samples, frames);
                    }

                private:
                    const AudioFilterEntry *m_entry;
                    void *m_instance;
                };
                const std::vector<double> values = param_values(entry->kind.params, [&spec](const PluginParam &p) {
                    const auto found = spec.values.find(p.key);
                    return found == spec.values.end() ? p.defaultValue : found->second;
                });
                void *instance = entry->info.create(entry->plugin->data, values.data());
                if (!instance)
                    return nullptr;
                return std::make_unique<Filter>(entry, instance);
            },
            [](const std::string &kind) { return PluginManager::instance().audioFilter(kind) != nullptr; });
    }
    std::error_code ec;
    const std::filesystem::path folder(widen(folderUtf8));
    if (!std::filesystem::is_directory(folder, ec))
        return;
    std::vector<std::wstring> files;
    for (const auto &entry : std::filesystem::directory_iterator(folder, ec))
        if (entry.is_regular_file() && _wcsicmp(entry.path().extension().c_str(), L".dll") == 0)
            files.push_back(entry.path().wstring());
    std::sort(files.begin(), files.end());
    for (const std::wstring &file : files)
        loadOne(file);
}

void PluginManager::loadOne(const std::wstring &path)
{
    auto plugin = std::make_unique<Plugin>();
    plugin->manager = this;
    plugin->info.path = narrow(path);
    plugin->info.name = narrow(std::filesystem::path(path).stem().wstring());
    {
        std::lock_guard lock(m_mutex);
        for (const auto &loaded : m_plugins)
            if (_stricmp(loaded->info.name.c_str(), plugin->info.name.c_str()) == 0) {
                plugin->info.error = "A plugin of that name is already loaded (" + loaded->info.path + ")";
                m_failed.push_back(plugin->info);
                return;
            }
        if (std::any_of(m_disabled.begin(), m_disabled.end(), [&](const std::string &name) {
                return _stricmp(name.c_str(), plugin->info.name.c_str()) == 0;
            })) {
            plugin->info.disabled = true;
            m_failed.push_back(plugin->info);
            return;
        }
    }

    FluxHost &host = plugin->host;
    host.size = sizeof(FluxHost);
    host.api_version = FLUX_PLUGIN_API_VERSION;
    host.host_version = FLUX_BROADCASTER_SEMANTIC_VERSION;
    host.log = host_log;
    host.now = host_now;
    host.register_audio_filter = host_register_audio_filter;
    host.register_source = host_register_source;
    host.register_vendor = host_register_vendor;
    host.push_video = host_push_video;
    host.push_audio = host_push_audio;
    host.set_status = host_set_status;
    host.emit_vendor_event = host_emit_vendor_event;
    host.register_dock = host_register_dock;
    host.capture_start = host_capture_start;
    host.capture_stop = host_capture_stop;
    host.list = host_list;
    host.add_source = host_add_source;
    host.register_settings_page = host_register_settings_page;
    host.show_settings_page = host_show_settings_page;
    host.set_dock_badge = host_set_dock_badge;
    host.language = host_language;
    host.register_video_filter = host_register_video_filter;
    host.describe_plugin = host_describe_plugin;
    host.list_actions = host_list_actions;
    host.run_action = host_run_action;
    host.list_states = host_list_states;
    host.state = host_state;
    host.register_automation = host_register_automation;
    host.automation_changed = host_automation_changed;
    host.collection = host_collection;
    host.data_folder = host_data_folder;
    host.register_action = host_register_action;

    /* Its own folder first for its dependencies. */
    plugin->module = LoadLibraryExW(path.c_str(), nullptr,
                                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!plugin->module) {
        plugin->info.error = "Windows could not load it (error " + std::to_string(GetLastError()) + ")";
        std::lock_guard lock(m_mutex);
        m_failed.push_back(plugin->info);
        return;
    }
    const auto load = reinterpret_cast<FluxPluginLoad>(GetProcAddress(plugin->module, "flux_plugin_load"));
    plugin->unload = reinterpret_cast<FluxPluginUnload>(GetProcAddress(plugin->module, "flux_plugin_unload"));
    if (!load) {
        FreeLibrary(plugin->module);
        plugin->info.error = "Not a Flux Broadcaster plugin (no flux_plugin_load)";
        std::lock_guard lock(m_mutex);
        m_failed.push_back(plugin->info);
        return;
    }

    Plugin *raw = plugin.get();
    {
        std::lock_guard lock(m_mutex);
        m_plugins.push_back(std::move(plugin));
    }
    raw->loading = true;
    int version = 0;
    try {
        version = load(&raw->host, &raw->data);
    } catch (...) {
        version = -1;
    }
    raw->loading = false;
    if (version != FLUX_PLUGIN_API_VERSION) {
        /* Take back whatever it registered. */
        std::lock_guard lock(m_mutex);
        for (auto it = m_audioFilters.begin(); it != m_audioFilters.end();)
            it = it->second->plugin == raw ? m_audioFilters.erase(it) : std::next(it);
        for (auto it = m_sources.begin(); it != m_sources.end();)
            it = it->second->plugin == raw ? m_sources.erase(it) : std::next(it);
        std::erase_if(m_videoFilters, [raw](const auto &f) { return f.second->pluginData == &raw->data; });
        for (auto it = m_vendors.begin(); it != m_vendors.end();)
            it = it->second.plugin == raw ? m_vendors.erase(it) : std::next(it);
        std::erase_if(m_docks, [raw](const DockEntry &d) { return d.plugin == raw; });
        std::erase_if(m_settingsPages, [raw](const SettingsEntry &p) { return p.plugin == raw; });
        std::erase_if(m_automations, [raw](const AutomationEntry &a) { return a.plugin == raw; });
        std::erase_if(m_hotkeys, [raw](const HotkeyEntry &h) { return h.plugin == raw; });
        raw->info.error = version == -1 ? std::string("It failed while loading")
                          : version == 0 ? std::string("It declined to load")
                                         : "It is built for API version " + std::to_string(version) + ", this is " +
                                               std::to_string(FLUX_PLUGIN_API_VERSION);
        if (version > 0 && raw->unload)
            raw->unload(raw->data);
        FreeLibrary(raw->module);
        m_failed.push_back(raw->info);
        m_plugins.erase(std::find_if(m_plugins.begin(), m_plugins.end(), [raw](const auto &p) { return p.get() == raw; }));
        return;
    }
    raw->info.loaded = true;
    log(raw, FLUX_LOG_INFO, "loaded from " + raw->info.path);
}

void PluginManager::unloadAll()
{
    PluginVideoFilters::instance().clear();
    std::vector<std::unique_ptr<Plugin>> plugins;
    {
        std::lock_guard lock(m_mutex);
        m_audioFilters.clear();
        m_sources.clear();
        m_videoFilters.clear();
        m_vendors.clear();
        m_docks.clear();
        m_settingsPages.clear();
        m_automations.clear();
        m_hotkeys.clear();
        plugins.swap(m_plugins);
    }
    for (auto &plugin : plugins) {
        if (plugin->unload)
            plugin->unload(plugin->data);
        if (plugin->module)
            FreeLibrary(plugin->module);
    }
}

bool PluginManager::registerAudioFilter(Plugin *plugin, const FluxAudioFilterInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxAudioFilterInfo) || !info->id || !*info->id ||
        !info->create || !info->destroy || !info->process)
        return false;
    std::lock_guard lock(m_mutex);
    if (m_audioFilters.count(info->id) || media::audio_filter_kind_known_builtin(info->id))
        return false;
    auto entry = std::make_unique<AudioFilterEntry>();
    entry->info = *info;
    entry->plugin = plugin;
    entry->kind.id = info->id;
    entry->kind.label = info->label ? info->label : info->id;
    entry->kind.plugin = plugin->info.name;
    entry->kind.params = copy_params(info->params, info->param_count);
    plugin->info.offers.push_back("audio filter " + entry->kind.label);
    m_audioFilters.emplace(info->id, std::move(entry));
    return true;
}

bool PluginManager::registerVideoFilter(Plugin *plugin, const FluxVideoFilterInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxVideoFilterInfo) || !info->id || !*info->id ||
        !info->create || !info->destroy || !info->set || !info->wants_picture || !info->picture || !info->regions)
        return false;
    std::lock_guard lock(m_mutex);
    if (m_videoFilters.count(info->id))
        return false;
    auto entry = std::make_unique<PluginVideoFilterEntry>();
    entry->info = *info;
    entry->pluginData = &plugin->data;
    entry->kind.id = info->id;
    entry->kind.label = info->label ? info->label : info->id;
    entry->kind.plugin = plugin->info.name;
    entry->kind.flags = info->flags;
    for (std::uint32_t i = 0; info->params && i < info->param_count; ++i) {
        const FluxFilterParam &from = info->params[i];
        PluginFilterParam p;
        p.key = text(from.key);
        p.label = text(from.label);
        p.unit = text(from.unit);
        p.type = from.type;
        p.min = from.min;
        p.max = from.max;
        p.step = from.step;
        p.defaultValue = from.default_value;
        for (std::uint32_t o = 0; from.options && o < from.option_count; ++o)
            p.options.push_back(text(from.options[o]));
        /* Kept even without a key: the values are in the order of params. */
        entry->kind.params.push_back(std::move(p));
    }
    plugin->info.offers.push_back("video filter " + entry->kind.label);
    m_videoFilters.emplace(info->id, std::move(entry));
    return true;
}

std::vector<PluginVideoFilterKind> PluginManager::videoFilterKinds() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginVideoFilterKind> list;
    for (const auto &[id, entry] : m_videoFilters)
        list.push_back(entry->kind);
    return list;
}

const PluginVideoFilterEntry *PluginManager::videoFilter(const std::string &id) const
{
    std::lock_guard lock(m_mutex);
    const auto found = m_videoFilters.find(id);
    return found == m_videoFilters.end() ? nullptr : found->second.get();
}

bool PluginManager::registerSource(Plugin *plugin, const FluxSourceInfo *info)
{
    /* Plugins built against an older header pass the shorter structure. */
    if (!plugin->loading || !info || info->size < offsetof(FluxSourceInfo, create_with_settings))
        return false;
    FluxSourceInfo copy{};
    std::memcpy(&copy, info, std::min<std::size_t>(info->size, sizeof copy));
    if (!copy.id || !*copy.id || (!copy.create && !copy.create_with_settings) || !copy.destroy)
        return false;
    std::lock_guard lock(m_mutex);
    if (m_sources.count(info->id))
        return false;
    auto entry = std::make_unique<SourceEntry>();
    entry->info = copy;
    entry->plugin = plugin;
    entry->kind.id = info->id;
    entry->kind.label = info->label ? info->label : info->id;
    entry->kind.plugin = plugin->info.name;
    entry->kind.params = copy_params(info->params, info->param_count);
    entry->kind.hasAudio = info->has_audio != 0;
    plugin->info.offers.push_back("source " + entry->kind.label);
    m_sources.emplace(info->id, std::move(entry));
    return true;
}

bool PluginManager::describePlugin(Plugin *plugin, const FluxPluginInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxPluginInfo))
        return false;
    std::lock_guard lock(m_mutex);
    plugin->info.title = text(info->name);
    plugin->info.icon = text(info->icon);
    plugin->info.version = text(info->version);
    plugin->info.author = text(info->author);
    plugin->info.description = text(info->description);
    return true;
}

bool PluginManager::registerVendor(Plugin *plugin, const char *vendor, FluxVendorRequestHandler handler)
{
    if (!plugin->loading || !vendor || !*vendor || !handler)
        return false;
    std::lock_guard lock(m_mutex);
    if (m_vendors.count(vendor))
        return false;
    m_vendors.emplace(vendor, Vendor{plugin, handler});
    plugin->info.offers.push_back(std::string("remote requests of vendor ") + vendor);
    return true;
}

bool PluginManager::registerDock(Plugin *plugin, const FluxDockInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxDockInfo) || !info->id || !*info->id ||
        !info->qml_url || !*info->qml_url)
        return false;
    std::lock_guard lock(m_mutex);
    for (const DockEntry &entry : m_docks)
        if (entry.plugin == plugin && entry.dock.id == info->id)
            return false;
    const std::string title = info->title && *info->title ? info->title : info->id;
    m_docks.push_back(
        {plugin, {plugin->info.name, info->id, title, text(info->icon), info->qml_url}, info->backend});
    plugin->info.offers.push_back("dock " + title);
    return true;
}

std::vector<PluginDock> PluginManager::docks() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginDock> list;
    for (const DockEntry &entry : m_docks)
        list.push_back(entry.dock);
    return list;
}

void *PluginManager::dockBackend(const std::string &plugin, const std::string &id) const
{
    void *(*backend)(void *) = nullptr;
    void *data = nullptr;
    {
        std::lock_guard lock(m_mutex);
        for (const DockEntry &entry : m_docks)
            if (entry.dock.plugin == plugin && entry.dock.id == id) {
                backend = entry.backend;
                data = entry.plugin->data;
            }
    }
    return backend ? backend(data) : nullptr;
}

bool PluginManager::registerAction(Plugin *plugin, const FluxActionInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxActionInfo) || !info->id || !*info->id || !info->run)
        return false;
    std::lock_guard lock(m_mutex);
    for (const HotkeyEntry &entry : m_hotkeys)
        if (entry.plugin == plugin && entry.what.id == info->id)
            return false;
    const std::string label = info->label && *info->label ? info->label : info->id;
    m_hotkeys.push_back({plugin,
                         {plugin->info.name, info->id, label, info->default_keys ? info->default_keys : "",
                          info->holds != 0},
                         info->run});
    return true;
}

std::vector<PluginHotkey> PluginManager::hotkeys() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginHotkey> list;
    for (const HotkeyEntry &entry : m_hotkeys)
        list.push_back(entry.what);
    return list;
}

void PluginManager::runHotkey(const std::string &plugin, const std::string &id, bool pressed) const
{
    void (*run)(void *, const char *, int) = nullptr;
    void *data = nullptr;
    {
        std::lock_guard lock(m_mutex);
        for (const HotkeyEntry &entry : m_hotkeys)
            if (entry.what.plugin == plugin && entry.what.id == id) {
                run = entry.run;
                data = entry.plugin->data;
            }
    }
    if (run)
        run(data, id.c_str(), pressed ? 1 : 0);
}

bool PluginManager::registerSettingsPage(Plugin *plugin, const FluxSettingsPageInfo *info)
{
    /* Plugins built against an older header pass the shorter structure. */
    if (!plugin->loading || !info || info->size < offsetof(FluxSettingsPageInfo, qml_url))
        return false;
    FluxSettingsPageInfo copy{};
    std::memcpy(&copy, info, std::min<std::size_t>(info->size, sizeof copy));
    const std::string url = text(copy.qml_url);
    if (!copy.id || !*copy.id || (url.empty() && (!copy.describe || !copy.change)))
        return false;
    std::lock_guard lock(m_mutex);
    for (const SettingsEntry &entry : m_settingsPages)
        if (entry.plugin == plugin && entry.page.id == info->id)
            return false;
    const std::string title = info->title && *info->title ? info->title : info->id;
    m_settingsPages.push_back({plugin, {plugin->info.name, info->id, title, url}, copy});
    plugin->info.offers.push_back("settings page " + title);
    return true;
}

std::vector<PluginPage> PluginManager::settingsPages() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginPage> list;
    for (const SettingsEntry &entry : m_settingsPages)
        list.push_back(entry.page);
    return list;
}

void *PluginManager::settingsBackend(const std::string &plugin, const std::string &id) const
{
    void *(*backend)(void *) = nullptr;
    void *data = nullptr;
    {
        std::lock_guard lock(m_mutex);
        for (const SettingsEntry &entry : m_settingsPages)
            if (entry.page.plugin == plugin && entry.page.id == id) {
                backend = entry.info.backend;
                data = entry.plugin->data;
            }
    }
    return backend ? backend(data) : nullptr;
}

namespace {

/* What a describe callback is given: `page` is a vector of fields. */
void add_field(void *page, const FluxField *field)
{
    if (!field || field->size < sizeof(FluxField))
        return;
    PluginSettingsField out;
    out.type = field->type;
    out.key = text(field->key);
    out.label = text(field->label);
    out.value = text(field->value);
    out.placeholder = text(field->placeholder);
    for (std::uint32_t i = 0; field->choices && i < field->choice_count; ++i)
        out.choices.emplace_back(text(field->choices[i].value), text(field->choices[i].label));
    out.enabled = field->disabled == 0;
    static_cast<std::vector<PluginSettingsField> *>(page)->push_back(std::move(out));
}

/* Points into `settings`. */
std::vector<FluxSetting> setting_table(const SourceSettings &settings)
{
    std::vector<FluxSetting> table;
    for (const auto &[key, value] : settings)
        table.push_back({key.c_str(), value.c_str()});
    return table;
}

} // namespace

bool PluginManager::registerAutomation(Plugin *plugin, const FluxAutomationInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxAutomationInfo) || !info->id || !*info->id ||
        info->kind > FLUX_AUTOMATION_ACTION || !info->describe)
        return false;
    const bool action = info->kind == FLUX_AUTOMATION_ACTION;
    if (action ? !info->run : !info->test)
        return false;
    std::lock_guard lock(m_mutex);
    for (const AutomationEntry &entry : m_automations)
        if (entry.plugin == plugin && entry.what.id == info->id && entry.what.action == action)
            return false;
    const std::string label = info->label && *info->label ? info->label : info->id;
    m_automations.push_back({plugin, {plugin->info.name, info->id, label, action}, *info});
    plugin->info.offers.push_back((action ? "automation action " : "automation condition ") + label);
    return true;
}

std::vector<PluginAutomation> PluginManager::automations() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginAutomation> list;
    for (const AutomationEntry &entry : m_automations)
        list.push_back(entry.what);
    return list;
}

PluginManager::AutomationEntry PluginManager::automation(const std::string &plugin, const std::string &id,
                                                         bool action) const
{
    std::lock_guard lock(m_mutex);
    for (const AutomationEntry &entry : m_automations)
        if (entry.what.plugin == plugin && entry.what.id == id && entry.what.action == action)
            return entry;
    return {};
}

bool PluginManager::hasAutomation(const std::string &plugin, const std::string &id, bool action) const
{
    return automation(plugin, id, action).plugin != nullptr;
}

std::vector<PluginSettingsField> PluginManager::describeAutomation(const std::string &plugin, const std::string &id,
                                                                   bool action, const SourceSettings &settings) const
{
    std::vector<PluginSettingsField> fields;
    if (const AutomationEntry entry = automation(plugin, id, action); entry.plugin) {
        const std::vector<FluxSetting> table = setting_table(settings);
        entry.info.describe(entry.plugin->data, table.data(), std::uint32_t(table.size()), &fields, add_field);
    }
    return fields;
}

bool PluginManager::testAutomation(const std::string &plugin, const std::string &id,
                                   const SourceSettings &settings) const
{
    const AutomationEntry entry = automation(plugin, id, false);
    if (!entry.plugin)
        return false;
    const std::vector<FluxSetting> table = setting_table(settings);
    return entry.info.test(entry.plugin->data, table.data(), std::uint32_t(table.size())) != 0;
}

void PluginManager::runAutomation(const std::string &plugin, const std::string &id,
                                  const SourceSettings &settings) const
{
    const AutomationEntry entry = automation(plugin, id, true);
    if (!entry.plugin)
        return;
    const std::vector<FluxSetting> table = setting_table(settings);
    entry.info.run(entry.plugin->data, table.data(), std::uint32_t(table.size()));
}

/* The callbacks run without the mutex: they may call back into the host. */
std::vector<PluginSettingsField> PluginManager::describeSettings(const std::string &plugin,
                                                                const std::string &id) const
{
    SettingsEntry found{};
    {
        std::lock_guard lock(m_mutex);
        for (const SettingsEntry &entry : m_settingsPages)
            if (entry.page.plugin == plugin && entry.page.id == id)
                found = entry;
    }
    std::vector<PluginSettingsField> fields;
    if (found.plugin && found.info.describe)
        found.info.describe(found.plugin->data, &fields, add_field);
    return fields;
}

void PluginManager::changeSetting(const std::string &plugin, const std::string &id, const std::string &key,
                                  const std::string &value)
{
    SettingsEntry found{};
    {
        std::lock_guard lock(m_mutex);
        for (const SettingsEntry &entry : m_settingsPages)
            if (entry.page.plugin == plugin && entry.page.id == id)
                found = entry;
    }
    if (found.plugin && found.info.change)
        found.info.change(found.plugin->data, key.c_str(), value.c_str());
}

std::vector<PluginInfo> PluginManager::plugins() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginInfo> list;
    for (const auto &plugin : m_plugins) {
        PluginInfo info = plugin->info;
        /* One that does not say who it is: its first dock or settings page,
         * or the only thing it offers. */
        const auto take = [&info](const std::string &title, const std::string &icon) {
            if (info.title.empty())
                info.title = title;
            if (info.icon.empty())
                info.icon = icon;
        };
        for (const DockEntry &entry : m_docks)
            if (entry.plugin == plugin.get())
                take(entry.dock.title, entry.dock.icon);
        for (const SettingsEntry &entry : m_settingsPages)
            if (entry.plugin == plugin.get())
                take(entry.page.title, {});
        if (info.offers.size() == 1) {
            for (const auto &[id, entry] : m_videoFilters)
                if (entry->kind.plugin == info.name)
                    take(entry->kind.label, {});
            for (const auto &[id, entry] : m_audioFilters)
                if (entry->kind.plugin == info.name)
                    take(entry->kind.label, {});
            for (const auto &[id, entry] : m_sources)
                if (entry->kind.plugin == info.name)
                    take(entry->kind.label, {});
        }
        take(info.name, {});
        list.push_back(std::move(info));
    }
    for (PluginInfo info : m_failed) {
        info.title = info.name;
        list.push_back(std::move(info));
    }
    return list;
}

std::vector<PluginAudioFilterKind> PluginManager::audioFilterKinds() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginAudioFilterKind> list;
    for (const auto &[id, entry] : m_audioFilters)
        list.push_back(entry->kind);
    return list;
}

std::vector<PluginSourceKind> PluginManager::sourceKinds() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginSourceKind> list;
    for (const auto &[id, entry] : m_sources)
        list.push_back(entry->kind);
    return list;
}

bool PluginManager::hasSourceKind(const std::string &id) const
{
    std::lock_guard lock(m_mutex);
    return m_sources.count(id) != 0;
}

const PluginManager::AudioFilterEntry *PluginManager::audioFilter(const std::string &id) const
{
    std::lock_guard lock(m_mutex);
    const auto found = m_audioFilters.find(id);
    return found == m_audioFilters.end() ? nullptr : found->second.get();
}

const PluginManager::SourceEntry *PluginManager::source(const std::string &id) const
{
    std::lock_guard lock(m_mutex);
    const auto found = m_sources.find(id);
    return found == m_sources.end() ? nullptr : found->second.get();
}

bool PluginManager::callVendor(const std::string &vendor, const std::string &requestType,
                               const std::string &requestJson, std::string &responseJson, std::string &comment,
                               bool &found)
{
    Vendor entry{};
    {
        std::lock_guard lock(m_mutex);
        const auto it = m_vendors.find(vendor);
        found = it != m_vendors.end();
        if (!found)
            return false;
        entry = it->second;
    }
    struct Responder {
        std::string *json;
    } responder{&responseJson};
    const char *why = nullptr;
    int ok = 0;
    try {
        ok = entry.handler(entry.plugin->data, requestType.c_str(), requestJson.c_str(), &responder,
                           [](void *r, const char *json) { *static_cast<Responder *>(r)->json = json ? json : ""; },
                           &why);
    } catch (...) {
        ok = 0;
        why = "The plugin failed";
    }
    comment = text(why);
    return ok != 0;
}

void PluginManager::setVendorEventSink(VendorEventSink sink)
{
    std::lock_guard lock(m_mutex);
    m_vendorSink = std::move(sink);
}

void PluginManager::vendorEvent(const std::string &vendor, const std::string &type, const std::string &json)
{
    VendorEventSink sink;
    {
        std::lock_guard lock(m_mutex);
        sink = m_vendorSink;
    }
    if (sink)
        sink(vendor, type, json);
}

void PluginManager::log(const Plugin *plugin, int level, const std::string &message)
{
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &local);
    const std::string line = std::string(stamp) + " [" + (plugin ? plugin->info.name : std::string("host")) + "] " +
                             level_name(level) + ": " + message;
    {
        std::lock_guard lock(m_mutex);
        m_log.push_back(line);
        if (m_log.size() > 200)
            m_log.erase(m_log.begin(), m_log.begin() + 50);
    }
    wchar_t temp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n > 0 && n < MAX_PATH) {
        FILE *file = nullptr;
        if (_wfopen_s(&file, (std::wstring(temp) + L"flux-broadcaster-plugins.log").c_str(), L"a") == 0 && file) {
            std::fprintf(file, "%s\n", line.c_str());
            std::fclose(file);
        }
    }
}

std::vector<std::string> PluginManager::recentLog() const
{
    std::lock_guard lock(m_mutex);
    return m_log;
}

/* ---- sources ---- */

class PluginSource::Audio final : public media::AudioInput {
public:
    std::string status() const override { return "Plugin"; }
    void pushBlock(const float *samples, std::uint32_t frames, double time)
    {
        /* Below 0: right after the previous block, or now if that is long past. */
        const double now = media::now_seconds();
        if (time < 0)
            time = (m_next > 0 && m_next > now - 0.25) ? m_next : now;
        push(samples, frames, time);
        m_next = time + double(frames) / 48000.0;
    }

private:
    double m_next = 0;
};

PluginSource::PluginSource(const std::string &kindId, const SourceSettings &settings) : m_kindId(kindId)
{
    setGpuName("the plugin source " + kindId);
    m_entry = PluginManager::instance().source(kindId);
    if (!m_entry) {
        m_status = "The plugin for " + (kindId.empty() ? std::string("this source") : kindId) + " is not installed or is turned off";
        return;
    }
    if (m_entry->kind.hasAudio)
        m_audio = std::make_shared<Audio>();
    m_handle = std::make_unique<Handle>();
    m_handle->source = this;
    const std::vector<double> values = param_values(m_entry->kind.params, [&settings](const PluginParam &p) {
        const auto found = settings.find(p.key);
        return found == settings.end() || found->second.empty() ? p.defaultValue : std::atof(found->second.c_str());
    });
    auto *handle = reinterpret_cast<FluxSourceHandle *>(m_handle.get());
    if (m_entry->info.create_with_settings) {
        std::vector<FluxSetting> text;
        for (const auto &[key, value] : settings)
            text.push_back({key.c_str(), value.c_str()});
        m_instance = m_entry->info.create_with_settings(m_entry->plugin->data, handle, values.data(), text.data(),
                                                        std::uint32_t(text.size()));
    } else {
        m_instance = m_entry->info.create(m_entry->plugin->data, handle, values.data());
    }
    if (!m_instance)
        m_status = "The plugin could not start it";
}

PluginSource::~PluginSource()
{
    if (m_instance)
        m_entry->info.destroy(m_instance);
    if (m_handle)
        m_handle->source = nullptr;
}

std::string PluginSource::status() const
{
    std::lock_guard lock(m_statusMutex);
    if (!m_status.empty())
        return m_status;
    if (width() > 0)
        return std::to_string(width()) + "\xC3\x97" + std::to_string(height()); /* × */
    return "Waiting for pictures";
}

std::shared_ptr<media::AudioInput> PluginSource::audio() const
{
    return m_audio;
}

void PluginSource::setStatus(const std::string &status)
{
    std::lock_guard lock(m_statusMutex);
    m_status = status;
}

void PluginSource::pushVideo(const FluxVideoFrame &in)
{
    if (in.width == 0 || in.height == 0 || in.width > 8192 || in.height > 8192 || !in.planes[0])
        return;
    QueuedFrame frame;
    frame.width = in.width;
    frame.height = in.height;
    frame.time = in.time < 0 ? media::now_seconds() : in.time;
    if (in.format == FLUX_PIXEL_NV12) {
        if ((in.width & 1) || (in.height & 1) || !in.planes[1])
            return;
        frame.format = QueuedFrame::Format::Nv12;
        frame.data = takeBuffer(std::size_t(in.width) * in.height * 3 / 2);
        std::uint8_t *out = frame.data.data();
        for (std::uint32_t y = 0; y < in.height; ++y)
            std::memcpy(out + std::size_t(y) * in.width, in.planes[0] + std::size_t(y) * in.strides[0], in.width);
        out += std::size_t(in.width) * in.height;
        for (std::uint32_t y = 0; y < in.height / 2; ++y)
            std::memcpy(out + std::size_t(y) * in.width, in.planes[1] + std::size_t(y) * in.strides[1], in.width);
    } else if (in.format == FLUX_PIXEL_BGRA || in.format == FLUX_PIXEL_BGRX) {
        frame.format = in.format == FLUX_PIXEL_BGRA ? QueuedFrame::Format::Bgra : QueuedFrame::Format::Bgrx;
        const std::size_t row = std::size_t(in.width) * 4;
        frame.data = takeBuffer(row * in.height);
        for (std::uint32_t y = 0; y < in.height; ++y)
            std::memcpy(frame.data.data() + y * row, in.planes[0] + std::size_t(y) * in.strides[0], row);
    } else {
        return;
    }
    submitFrame(std::move(frame));
}

void PluginSource::pushAudio(const float *samples, std::uint32_t frames, double time)
{
    if (m_audio)
        m_audio->pushBlock(samples, frames, time);
}

} // namespace flux::broadcaster::engine
