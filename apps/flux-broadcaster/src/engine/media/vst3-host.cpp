#include "vst3-host.h"

#include "engine/safe-mode.h"

#include "audio-input.h"

#include <algorithm>

namespace flux::broadcaster::media {

static Vst3Finder g_finder;

void vst3_set_finder(Vst3Finder finder) { g_finder = std::move(finder); }

std::shared_ptr<Vst3Plugin> vst3_find(const std::string &owner, std::uint64_t uid, const std::string &path,
                                      const std::string &classId, const std::string &state)
{
    return g_finder ? g_finder(owner, uid, path, classId, state) : vst3_acquire(owner, uid, path, classId, state);
}

} // namespace flux::broadcaster::media

#ifndef FLUX_HAVE_VST3

namespace flux::broadcaster::media {
bool vst3_available() { return false; }
std::vector<Vst3Class> vst3_probe(const std::string &) { return {}; }
std::shared_ptr<Vst3Plugin> vst3_acquire(const std::string &, std::uint64_t, const std::string &, const std::string &,
                                         const std::string &)
{
    return nullptr;
}
void vst3_next_block() {}
void vst3_collect() {}
bool vst3_editor_open(const std::string &, std::uint64_t) { return false; }
std::string vst3_state(const std::string &, std::uint64_t) { return {}; }
void vst3_set_state(const std::string &, std::uint64_t, const std::string &) {}
bool vst3_open_editor(const std::string &, std::uint64_t, void *, const std::string &) { return false; }
std::vector<Vst3Change> vst3_take_changes() { return {}; }
void vst3_share_state(const std::string &, std::uint64_t, const std::string &) {}
void vst3_shutdown() {}
} // namespace flux::broadcaster::media

#else

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>

namespace flux::broadcaster::media {

namespace {

using namespace Steinberg;
using namespace Steinberg::Vst;

std::atomic<std::uint64_t> g_block{1};

void host_context()
{
    static HostApplication *host = [] {
        auto *made = new HostApplication(); /* lives as long as the program */
        PluginContextFactory::instance().setPluginContext(made);
        return made;
    }();
    (void)host;
}

/* Modules stay loaded: plugins do not expect to be unloaded and back. */
VST3::Hosting::Module::Ptr load_module(const std::string &path)
{
    static std::map<std::string, VST3::Hosting::Module::Ptr> modules;
    if (const auto found = modules.find(path); found != modules.end())
        return found->second;
    host_context();
    std::string error;
    auto module = VST3::Hosting::Module::create(path, error);
    if (!module) {
        std::fprintf(stderr, "[vst3] %s: %s\n", path.c_str(), error.c_str());
        return nullptr;
    }
    modules[path] = module;
    return module;
}

bool is_effect(const VST3::Hosting::ClassInfo &info)
{
    if (info.category() != kVstAudioEffectClass)
        return false;
    const auto &kinds = info.subCategories();
    return std::find(kinds.begin(), kinds.end(), "Instrument") == kinds.end();
}

const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(const char *data, std::size_t size)
{
    std::string out;
    for (std::size_t i = 0; i < size; i += 3) {
        std::uint32_t v = std::uint32_t(std::uint8_t(data[i])) << 16;
        if (i + 1 < size)
            v |= std::uint32_t(std::uint8_t(data[i + 1])) << 8;
        if (i + 2 < size)
            v |= std::uint8_t(data[i + 2]);
        out += kDigits[v >> 18 & 63];
        out += kDigits[v >> 12 & 63];
        out += i + 1 < size ? kDigits[v >> 6 & 63] : '=';
        out += i + 2 < size ? kDigits[v & 63] : '=';
    }
    return out;
}

std::string from_base64(const std::string &text)
{
    std::string out;
    std::uint32_t v = 0;
    int bits = 0;
    for (const char c : text) {
        const char *at = c ? std::char_traits<char>::find(kDigits, 64, c) : nullptr;
        if (!at)
            continue;
        v = (v << 6) | std::uint32_t(at - kDigits);
        if ((bits += 6) >= 8) {
            bits -= 8;
            out += char(v >> bits & 255);
        }
    }
    return out;
}

class Plugin final : public Vst3Plugin, public IComponentHandler, public IPlugFrame {
public:
    ~Plugin() override
    {
        closeEditor();
        if (m_processor)
            m_processor->setProcessing(false);
        if (m_component && m_active)
            m_component->setActive(false);
        if (m_controller)
            m_controller->setComponentHandler(nullptr);
        m_processor = nullptr;
        m_controller = nullptr;
        m_component = nullptr;
        m_provider.reset(); /* disconnects and terminates */
    }

    bool load(const std::string &path, const std::string &classId, const std::string &state)
    {
        m_module = load_module(path);
        if (!m_module)
            return false;
        const auto &factory = m_module->getFactory();
        for (const auto &info : factory.classInfos()) {
            if (info.ID().toString() != classId || info.category() != kVstAudioEffectClass)
                continue;
            m_provider = std::make_unique<PlugProvider>(factory, info, true);
            if (!m_provider->initialize())
                return false;
            m_component = m_provider->getComponentPtr();
            m_controller = m_provider->getControllerPtr();
            break;
        }
        if (!m_component)
            return false;
        m_processor = FUnknownPtr<IAudioProcessor>(m_component);
        if (!m_processor || m_processor->canProcessSampleSize(kSample32) != kResultTrue)
            return false;
        if (m_controller)
            m_controller->setComponentHandler(this);
        restore(state);

        const int32 inputs = m_component->getBusCount(kAudio, kInput);
        const int32 outputs = m_component->getBusCount(kAudio, kOutput);
        if (inputs < 1 || outputs < 1)
            return false;
        std::vector<SpeakerArrangement> in(std::size_t(inputs), SpeakerArr::kStereo),
            out(std::size_t(outputs), SpeakerArr::kStereo);
        m_processor->setBusArrangements(in.data(), inputs, out.data(), outputs);

        ProcessSetup setup{kRealtime, kSample32, int32(kAudioBlock), double(kAudioRate)};
        if (m_processor->setupProcessing(setup) != kResultOk)
            return false;
        const auto buses = [&](BusDirection direction, int32 count, std::vector<Bus> &list) {
            list.resize(std::size_t(count));
            for (int32 i = 0; i < count; ++i) {
                SpeakerArrangement arrangement = SpeakerArr::kStereo;
                m_processor->getBusArrangement(direction, i, arrangement);
                Bus &bus = list[std::size_t(i)];
                const int32 channels = std::max<int32>(1, SpeakerArr::getChannelCount(arrangement));
                bus.samples.assign(std::size_t(channels), std::vector<float>(kAudioBlock));
                for (auto &channel : bus.samples)
                    bus.pointers.push_back(channel.data());
            }
        };
        buses(kInput, inputs, m_inputs);
        buses(kOutput, outputs, m_outputs);
        m_component->activateBus(kAudio, kInput, 0, true);
        m_component->activateBus(kAudio, kOutput, 0, true);
        m_active = m_component->setActive(true) == kResultOk;
        if (m_active)
            m_processor->setProcessing(true);
        return m_active;
    }

    void useSidechain(bool on) override
    {
        if (on == m_sidechain || m_inputs.size() < 2)
            return;
        std::lock_guard lock(m_processMutex);
        m_sidechain = on;
        m_processor->setProcessing(false);
        m_component->setActive(false);
        m_component->activateBus(kAudio, kInput, 1, on);
        m_active = m_component->setActive(true) == kResultOk;
        m_processor->setProcessing(true);
    }

    void process(float *samples, std::uint32_t frames, const float *key) override
    {
        const std::uint64_t block = g_block.load();
        frames = std::min(frames, kAudioBlock);
        if (block == m_lastBlock) {
            std::copy_n(m_last.begin(), std::min(m_last.size(), std::size_t(frames) * kAudioChannels), samples);
            return;
        }
        std::unique_lock lock(m_processMutex, std::try_to_lock);
        if (!lock.owns_lock() || !m_active)
            return; /* being changed: the sound goes by */
        const auto fill = [frames](Bus &bus, const float *from) {
            for (std::size_t c = 0; c < bus.samples.size(); ++c) {
                for (std::uint32_t i = 0; i < frames; ++i) {
                    const float *frame = from ? from + std::size_t(i) * kAudioChannels : nullptr;
                    bus.samples[c][i] = !frame               ? 0.0f
                                        : bus.samples.size() == 1 ? (frame[0] + frame[1]) * 0.5f
                                        : c < kAudioChannels ? frame[c]
                                                             : 0.0f;
                }
            }
        };
        for (std::size_t b = 0; b < m_inputs.size(); ++b)
            fill(m_inputs[b], b == 0 ? samples : b == 1 && m_sidechain ? key : nullptr);

        const auto buffers = [](std::vector<Bus> &list, std::vector<AudioBusBuffers> &out) {
            out.resize(list.size());
            for (std::size_t b = 0; b < list.size(); ++b) {
                out[b].numChannels = int32(list[b].pointers.size());
                out[b].silenceFlags = 0;
                out[b].channelBuffers32 = list[b].pointers.data();
            }
        };
        buffers(m_inputs, m_inBuffers);
        buffers(m_outputs, m_outBuffers);

        m_changes.clearQueue();
        {
            std::lock_guard edits(m_editMutex);
            for (const auto &[id, value] : m_edits) {
                int32 at = 0, point = 0;
                if (IParamValueQueue *queue = m_changes.addParameterData(id, at))
                    queue->addPoint(0, value, point);
            }
            m_edits.clear();
        }

        ProcessContext context{};
        context.state = ProcessContext::kPlaying;
        context.sampleRate = double(kAudioRate);
        context.projectTimeSamples = m_position;
        m_position += frames;

        ProcessData data;
        data.processMode = kRealtime;
        data.symbolicSampleSize = kSample32;
        data.numSamples = int32(frames);
        data.numInputs = int32(m_inBuffers.size());
        data.numOutputs = int32(m_outBuffers.size());
        data.inputs = m_inBuffers.data();
        data.outputs = m_outBuffers.data();
        data.inputParameterChanges = &m_changes;
        data.processContext = &context;
        if (m_processor->process(data) != kResultOk)
            return;
        const Bus &out = m_outputs.front();
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float left = out.samples[0][i];
            samples[std::size_t(i) * kAudioChannels] = left;
            samples[std::size_t(i) * kAudioChannels + 1] = out.samples.size() > 1 ? out.samples[1][i] : left;
        }
        m_last.assign(samples, samples + std::size_t(frames) * kAudioChannels);
        m_lastBlock = block;
    }

    std::string state()
    {
        std::string text;
        MemoryStream component;
        if (m_component->getState(&component) == kResultOk)
            text = base64(component.getData(), std::size_t(component.getSize()));
        MemoryStream controller;
        if (m_controller && m_controller->getState(&controller) == kResultOk)
            text += "." + base64(controller.getData(), std::size_t(controller.getSize()));
        return text;
    }

    bool editorOpen() const { return m_window != nullptr; }
    bool takeDirty() { return m_dirty.exchange(false); }

    bool openEditor(void *parent, const std::string &title)
    {
        if (m_window) {
            ShowWindow(m_window, SW_RESTORE);
            SetForegroundWindow(m_window);
            return true;
        }
        if (!m_controller)
            return false;
        m_view = owned(m_controller->createView(ViewType::kEditor));
        if (!m_view || m_view->isPlatformTypeSupported(kPlatformTypeHWND) != kResultTrue) {
            m_view = nullptr;
            return false;
        }
        static const wchar_t *const kClass = L"FluxBroadcasterVst3Editor";
        static const bool registered = [] {
            WNDCLASSEXW info{sizeof(info)};
            info.lpfnWndProc = &Plugin::windowProc;
            info.hInstance = GetModuleHandleW(nullptr);
            info.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            info.hIcon = LoadIconW(info.hInstance, MAKEINTRESOURCEW(1));
            info.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
            info.lpszClassName = kClass;
            return RegisterClassExW(&info) != 0;
        }();
        if (!registered)
            return false;
        std::wstring wide(std::size_t(MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, wide.data(), int(wide.size()));
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN |
                            (m_view->canResize() == kResultTrue ? WS_THICKFRAME : 0);
        m_window = CreateWindowExW(0, kClass, wide.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT, 400, 300,
                                   HWND(parent), nullptr, GetModuleHandleW(nullptr), this);
        if (!m_window) {
            m_view = nullptr;
            return false;
        }
        if (FUnknownPtr<IPlugViewContentScaleSupport> scale(m_view); scale)
            scale->setContentScaleFactor(float(GetDpiForWindow(m_window)) / 96.0f);
        m_view->setFrame(this);
        ViewRect size{};
        if (m_view->getSize(&size) == kResultOk)
            resizeWindow(size);
        if (m_view->attached(m_window, kPlatformTypeHWND) != kResultOk) {
            closeEditor();
            return false;
        }
        if (m_view->getSize(&size) == kResultOk)
            resizeWindow(size);
        ShowWindow(m_window, SW_SHOW);
        return true;
    }

    void closeEditor()
    {
        if (!m_window)
            return;
        if (m_view) {
            m_view->setFrame(nullptr);
            m_view->removed();
            m_view = nullptr;
        }
        DestroyWindow(std::exchange(m_window, nullptr));
        m_dirty = true; /* some keep settings their parameters do not show */
    }

    /* IComponentHandler */
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override
    {
        {
            std::lock_guard lock(m_editMutex);
            m_edits[id] = value;
        }
        m_dirty = true;
        return kResultOk;
    }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override
    {
        m_dirty = true;
        return kResultOk;
    }

    /* IPlugFrame */
    tresult PLUGIN_API resizeView(IPlugView *view, ViewRect *size) override
    {
        if (!size || !m_window)
            return kInvalidArgument;
        resizeWindow(*size);
        view->onSize(size);
        return kResultOk;
    }

    /* Owned by shared_ptr, not by the plugin's counting. */
    tresult PLUGIN_API queryInterface(const TUID iid, void **object) override
    {
        if (FUnknownPrivate::iidEqual(iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid))
            *object = static_cast<IComponentHandler *>(this);
        else if (FUnknownPrivate::iidEqual(iid, IPlugFrame::iid))
            *object = static_cast<IPlugFrame *>(this);
        else {
            *object = nullptr;
            return kNoInterface;
        }
        return kResultOk;
    }
    uint32 PLUGIN_API addRef() override { return 1000; }
    uint32 PLUGIN_API release() override { return 1000; }

    void restore(const std::string &text)
    {
        if (text.empty())
            return;
        const auto dot = text.find('.');
        std::string component = from_base64(text.substr(0, dot));
        if (!component.empty()) {
            MemoryStream stream(component.data(), TSize(component.size()));
            m_component->setState(&stream);
            if (m_controller) {
                stream.seek(0, IBStream::kIBSeekSet, nullptr);
                m_controller->setComponentState(&stream);
            }
        }
        std::string controller = dot == std::string::npos ? std::string() : from_base64(text.substr(dot + 1));
        if (m_controller && !controller.empty()) {
            MemoryStream stream(controller.data(), TSize(controller.size()));
            m_controller->setState(&stream);
        }
    }

private:
    struct Bus {
        std::vector<std::vector<float>> samples;
        std::vector<float *> pointers;
    };

    void resizeWindow(const ViewRect &size)
    {
        RECT rect{0, 0, size.right - size.left, size.bottom - size.top};
        AdjustWindowRectExForDpi(&rect, DWORD(GetWindowLongPtrW(m_window, GWL_STYLE)), FALSE, 0,
                                 GetDpiForWindow(m_window));
        m_sizing = true;
        SetWindowPos(m_window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        m_sizing = false;
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wide, LPARAM param)
    {
        if (message == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA,
                              LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(param)->lpCreateParams));
        auto *self = reinterpret_cast<Plugin *>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self && message == WM_CLOSE) {
            self->closeEditor();
            return 0;
        }
        if (self && message == WM_DESTROY && self->m_window == window) {
            /* Gone with the window it was over, not by closeEditor(). */
            self->m_window = nullptr;
            if (self->m_view) {
                self->m_view->setFrame(nullptr);
                self->m_view->removed();
                self->m_view = nullptr;
            }
            self->m_dirty = true;
        }
        if (self && message == WM_SIZE && !self->m_sizing && self->m_view && wide != SIZE_MINIMIZED) {
            ViewRect size(0, 0, LOWORD(param), HIWORD(param));
            self->m_view->onSize(&size);
        }
        return DefWindowProcW(window, message, wide, param);
    }

    VST3::Hosting::Module::Ptr m_module;
    std::unique_ptr<PlugProvider> m_provider;
    IPtr<IComponent> m_component;
    IPtr<IEditController> m_controller;
    IPtr<IAudioProcessor> m_processor;
    IPtr<IPlugView> m_view;
    HWND m_window = nullptr;
    bool m_sizing = false;
    bool m_active = false;
    bool m_sidechain = false;
    std::mutex m_processMutex;
    std::mutex m_editMutex;
    std::map<ParamID, ParamValue> m_edits;
    std::atomic<bool> m_dirty{false};
    std::vector<Bus> m_inputs, m_outputs;
    std::vector<AudioBusBuffers> m_inBuffers, m_outBuffers;
    ParameterChanges m_changes;
    TSamples m_position = 0;
    std::uint64_t m_lastBlock = 0;
    std::vector<float> m_last;
};

struct Held {
    std::shared_ptr<Plugin> plugin; /* null: it could not be loaded */
    std::string path, classId;
};
using Key = std::pair<std::string, std::uint64_t>;
std::map<Key, Held> g_plugins; /* the UI thread's */

} // namespace

bool vst3_available()
{
    return true;
}

std::vector<Vst3Class> vst3_probe(const std::string &path)
{
    std::vector<Vst3Class> found;
    if (const auto module = load_module(path))
        for (const auto &info : module->getFactory().classInfos())
            if (is_effect(info))
                found.push_back({info.ID().toString(), info.name(), info.vendor(), info.version()});
    return found;
}

std::shared_ptr<Vst3Plugin> vst3_acquire(const std::string &owner, std::uint64_t uid, const std::string &path,
                                         const std::string &classId, const std::string &state)
{
    if (safe_mode())
        return nullptr;
    Held &held = g_plugins[{owner, uid}];
    if (held.path != path || held.classId != classId) {
        held = {nullptr, path, classId};
        auto plugin = std::make_shared<Plugin>();
        if (plugin->load(path, classId, state))
            held.plugin = std::move(plugin);
        else
            std::fprintf(stderr, "[vst3] %s: the effect could not be started\n", path.c_str());
    }
    return held.plugin;
}

void vst3_next_block()
{
    ++g_block;
}

void vst3_collect()
{
    std::erase_if(g_plugins, [](const auto &entry) { return !entry.second.plugin || entry.second.plugin.use_count() == 1; });
}

bool vst3_open_editor(const std::string &owner, std::uint64_t uid, void *parent, const std::string &title)
{
    const auto found = g_plugins.find({owner, uid});
    return found != g_plugins.end() && found->second.plugin && found->second.plugin->openEditor(parent, title);
}

bool vst3_editor_open(const std::string &owner, std::uint64_t uid)
{
    const auto found = g_plugins.find({owner, uid});
    return found != g_plugins.end() && found->second.plugin && found->second.plugin->editorOpen();
}

std::string vst3_state(const std::string &owner, std::uint64_t uid)
{
    const auto found = g_plugins.find({owner, uid});
    return found != g_plugins.end() && found->second.plugin ? found->second.plugin->state() : std::string();
}

void vst3_set_state(const std::string &owner, std::uint64_t uid, const std::string &state)
{
    if (const auto found = g_plugins.find({owner, uid}); found != g_plugins.end() && found->second.plugin)
        found->second.plugin->restore(state);
}

std::vector<Vst3Change> vst3_take_changes()
{
    std::vector<Vst3Change> changes;
    for (const auto &[key, held] : g_plugins)
        if (held.plugin && held.plugin->takeDirty())
            changes.push_back({key.first, key.second, held.plugin->state()});
    return changes;
}

void vst3_share_state(const std::string &owner, std::uint64_t uid, const std::string &state)
{
    for (const auto &[key, held] : g_plugins)
        if (held.plugin && key.second == uid && key.first.rfind(owner + "/", 0) == 0)
            held.plugin->restore(state);
}

void vst3_shutdown()
{
    for (auto &[key, held] : g_plugins)
        if (held.plugin)
            held.plugin->closeEditor();
    g_plugins.clear();
}

} // namespace flux::broadcaster::media

#endif
