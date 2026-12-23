#include "plugin-manager.h"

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
        for (auto it = m_vendors.begin(); it != m_vendors.end();)
            it = it->second.plugin == raw ? m_vendors.erase(it) : std::next(it);
        std::erase_if(m_docks, [raw](const DockEntry &d) { return d.plugin == raw; });
        std::erase_if(m_settingsPages, [raw](const SettingsEntry &p) { return p.plugin == raw; });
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
    std::vector<std::unique_ptr<Plugin>> plugins;
    {
        std::lock_guard lock(m_mutex);
        m_audioFilters.clear();
        m_sources.clear();
        m_vendors.clear();
        m_docks.clear();
        m_settingsPages.clear();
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

bool PluginManager::registerSettingsPage(Plugin *plugin, const FluxSettingsPageInfo *info)
{
    if (!plugin->loading || !info || info->size < sizeof(FluxSettingsPageInfo) || !info->id || !*info->id ||
        !info->describe || !info->change)
        return false;
    std::lock_guard lock(m_mutex);
    for (const SettingsEntry &entry : m_settingsPages)
        if (entry.plugin == plugin && entry.page.id == info->id)
            return false;
    const std::string title = info->title && *info->title ? info->title : info->id;
    m_settingsPages.push_back({plugin, {plugin->info.name, info->id, title}, *info});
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
    if (!found.plugin)
        return fields;
    found.info.describe(found.plugin->data, &fields, [](void *page, const FluxField *field) {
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
    });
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
    if (found.plugin)
        found.info.change(found.plugin->data, key.c_str(), value.c_str());
}

std::vector<PluginInfo> PluginManager::plugins() const
{
    std::lock_guard lock(m_mutex);
    std::vector<PluginInfo> list;
    for (const auto &plugin : m_plugins)
        list.push_back(plugin->info);
    list.insert(list.end(), m_failed.begin(), m_failed.end());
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
        m_status = "The plugin for " + (kindId.empty() ? std::string("this source") : kindId) + " is not installed";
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
