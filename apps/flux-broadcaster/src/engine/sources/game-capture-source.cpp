#include "game-capture-source.h"

#include "../media/audio-input.h"
#include "game-capture-protocol.h"
#include "graphics-capture-source.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <sstream>

namespace flux::broadcaster::engine {

namespace fs = std::filesystem;

namespace {

std::wstring widen(const std::string &text)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring result(std::size_t(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size);
    return result;
}

std::string narrow(const std::wstring &text)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(std::size_t(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

/* Without sending the window a message: the engine must not wait for it. */
std::wstring title_of(HWND window)
{
    wchar_t title[512] = {};
    InternalGetWindowText(window, title, 512);
    return title;
}

std::wstring program_of(DWORD process)
{
    std::wstring name;
    if (const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(handle, 0, path, &size))
            name = fs::path(path).filename().wstring();
        CloseHandle(handle);
    }
    return name;
}

/* Programs that are not games, as OBS leaves them alone; and ourselves. */
bool left_alone(const std::wstring &program)
{
    static const wchar_t *const names[] = {
        L"explorer", L"steam", L"battle.net", L"galaxyclient", L"skype", L"uplay", L"origin", L"devenv", L"taskmgr",
        L"chrome", L"msedge", L"discord", L"firefox", L"systemsettings", L"applicationframehost", L"cmd",
        L"shellexperiencehost", L"winstore.app", L"searchui", L"searchhost", L"lockapp", L"textinputhost", L"obs64",
        L"flux broadcaster"};
    for (const wchar_t *name : names)
        if (_wcsicmp(program.c_str(), (std::wstring(name) + L".exe").c_str()) == 0)
            return true;
    return false;
}

/* The window in front, when it covers its whole display. */
HWND fullscreen_window()
{
    const HWND window = GetForegroundWindow();
    if (!window || window == GetShellWindow() || window == GetDesktopWindow())
        return nullptr;
    MONITORINFO monitor{sizeof(monitor)};
    RECT rect{};
    if (!GetWindowRect(window, &rect) ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
        return nullptr;
    const RECT &all = monitor.rcMonitor;
    return rect.left <= all.left && rect.top <= all.top && rect.right >= all.right && rect.bottom >= all.bottom
               ? window
               : nullptr;
}

HWND window_titled(const std::wstring &title)
{
    struct Search {
        const std::wstring &title;
        HWND found = nullptr;
    } search{title};
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            auto *s = reinterpret_cast<Search *>(data);
            if (IsWindowVisible(window) && title_of(window) == s->title) {
                s->found = window;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

bool is_64bit(HANDLE process)
{
    BOOL wow = FALSE;
    IsWow64Process(process, &wow);
    return !wow;
}

/* Runs a program without a window; its exit code, and its output when asked. */
std::optional<DWORD> run_program(const fs::path &program, const std::wstring &arguments, std::string *output,
                                 DWORD timeout)
{
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (output) {
        if (!CreatePipe(&read, &write, &inherit, 65536))
            return std::nullopt;
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    }
    std::wstring command = L"\"" + program.wstring() + L"\"" + (arguments.empty() ? L"" : L" " + arguments);
    STARTUPINFOW startup{sizeof(startup)};
    if (output) {
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write;
    }
    PROCESS_INFORMATION started{};
    const BOOL ok = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, output ? TRUE : FALSE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &startup, &started);
    if (write)
        CloseHandle(write);
    if (!ok) {
        if (read)
            CloseHandle(read);
        return std::nullopt;
    }
    if (output) {
        char data[2048];
        DWORD got = 0;
        while (ReadFile(read, data, sizeof(data), &got, nullptr) && got)
            output->append(data, got);
        CloseHandle(read);
    }
    DWORD code = DWORD(-1);
    if (WaitForSingleObject(started.hProcess, timeout) == WAIT_OBJECT_0)
        GetExitCodeProcess(started.hProcess, &code);
    CloseHandle(started.hThread);
    CloseHandle(started.hProcess);
    return code;
}

/* What get-graphics-offsets prints: sections of name=number. */
bool parse_offsets(const std::string &text, hook::GraphicsOffsets &o)
{
    struct Field {
        const char *section, *name;
        std::uint32_t *value;
    } const fields[] = {
        {"d3d8", "present", &o.d3d8.present},
        {"d3d9", "present", &o.d3d9.present},
        {"d3d9", "present_ex", &o.d3d9.present_ex},
        {"d3d9", "present_swap", &o.d3d9.present_swap},
        {"d3d9", "d3d9_clsoff", &o.d3d9.d3d9_clsoff},
        {"d3d9", "is_d3d9ex_clsoff", &o.d3d9.is_d3d9ex_clsoff},
        {"dxgi", "present", &o.dxgi.present},
        {"dxgi", "present1", &o.dxgi.present1},
        {"dxgi", "resize", &o.dxgi.resize},
        {"dxgi", "release", &o.dxgi2.release},
    };
    std::istringstream lines(text);
    std::string line, section;
    while (std::getline(lines, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string name = line.substr(0, equals);
        for (const Field &field : fields)
            if (section == field.section && name == field.name)
                *field.value = std::uint32_t(std::strtoul(line.c_str() + equals + 1, nullptr, 0));
    }
    return o.dxgi.present != 0;
}

/* Asked of the programs once: they make a device of each kind to look. */
std::optional<hook::GraphicsOffsets> offsets(const std::wstring &files, bool wide)
{
    static std::mutex mutex;
    static std::optional<hook::GraphicsOffsets> known[2];
    std::lock_guard lock(mutex);
    auto &found = known[wide ? 1 : 0];
    if (!found) {
        std::string text;
        run_program(fs::path(files) / (wide ? L"get-graphics-offsets64.exe" : L"get-graphics-offsets32.exe"), {}, &text,
                    10000);
        hook::GraphicsOffsets read{};
        if (parse_offsets(text, read))
            found = read;
    }
    return found;
}

std::wstring named(const wchar_t *name, DWORD id)
{
    return name + std::to_wstring(id);
}

void close_handle(HANDLE &handle)
{
    if (handle)
        CloseHandle(handle);
    handle = nullptr;
}

/* The shared and the sRGB kinds of a format copy into its plain one. */
DXGI_FORMAT plain_format(DXGI_FORMAT format)
{
    switch (format) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

constexpr wchar_t kVulkanLayers[] = L"SOFTWARE\\Khronos\\Vulkan\\ImplicitLayers";

/* The values of a key of layers that are OBS's 64-bit hook layer. */
std::vector<std::wstring> vulkan_hook_layers(HKEY root)
{
    std::vector<std::wstring> found;
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, kVulkanLayers, 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return found;
    for (DWORD i = 0;; ++i) {
        wchar_t name[1024];
        DWORD size = 1024;
        if (RegEnumValueW(key, i, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        if (_wcsicmp(fs::path(name).filename().c_str(), L"obs-vulkan64.json") == 0)
            found.emplace_back(name);
    }
    RegCloseKey(key);
    return found;
}

/* A Vulkan game loads the hook as a layer, which has to be registered before
 * it starts. OBS Studio registers it for everyone; without OBS Studio it is
 * registered here, for this user, from the files beside the program. */
void register_vulkan_layer(const std::wstring &files)
{
    const std::wstring own = (fs::path(files) / L"obs-vulkan64.json").wstring();
    std::error_code code;
    if (!fs::exists(own, code))
        return;
    const bool installed = !vulkan_hook_layers(HKEY_LOCAL_MACHINE).empty();
    for (const std::wstring &layer : vulkan_hook_layers(HKEY_CURRENT_USER)) {
        /* Ours from another folder, or no longer needed. */
        if (fs::path(layer).parent_path().filename() == L"game-capture" && (installed || layer != own))
            RegDeleteKeyValueW(HKEY_CURRENT_USER, kVulkanLayers, layer.c_str());
    }
    if (installed || fs::path(files).filename() != L"game-capture")
        return;
    const DWORD enabled = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kVulkanLayers, own.c_str(), REG_DWORD, &enabled, sizeof(enabled));
}

} // namespace

std::wstring game_capture_files()
{
    std::vector<fs::path> folders;
    wchar_t value[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"FLUX_BROADCASTER_GAME_CAPTURE", value, MAX_PATH))
        folders.emplace_back(value);
    GetModuleFileNameW(nullptr, value, MAX_PATH);
    folders.push_back(fs::path(value).parent_path() / L"game-capture");

    std::vector<fs::path> obs;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio", nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY,
                     nullptr, value, &size) == ERROR_SUCCESS)
        obs.emplace_back(value);
    if (GetEnvironmentVariableW(L"ProgramFiles", value, MAX_PATH))
        obs.push_back(fs::path(value) / L"obs-studio");
    for (const fs::path &install : obs) {
        folders.push_back(install / L"core" / L"win-capture" / L"data");
        folders.push_back(install / L"data" / L"obs-plugins" / L"win-capture");
    }
    std::error_code code;
    for (const fs::path &folder : folders)
        if (fs::exists(folder / L"graphics-hook64.dll", code) && fs::exists(folder / L"inject-helper64.exe", code) &&
            fs::exists(folder / L"get-graphics-offsets64.exe", code))
            return folder.wstring();
    return {};
}

struct GameCaptureSource::Hooked {
    HWND window = nullptr;
    DWORD process = 0, thread = 0;
    std::wstring program;
    HANDLE handle = nullptr, keepAlive = nullptr, injector = nullptr;
    HANDLE restart = nullptr, stop = nullptr, ready = nullptr, init = nullptr;
    HANDLE mutexes[2] = {};
    HANDLE infoMap = nullptr, dataMap = nullptr;
    hook::HookInfo *info = nullptr;
    std::uint8_t *data = nullptr;
    ComPtr<ID3D11Texture2D> texture; /* the game's shared one */
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    std::uint32_t width = 0, height = 0, pitch = 0;
    bool shared = false, flipped = false;
    ULONGLONG started = 0;
    bool connected = false; /* events and memory are open */
    float white = 80.0f;    /* HDR: the desktop's SDR white, nits */

    void dropData()
    {
        texture.Reset();
        if (data)
            UnmapViewOfFile(data);
        data = nullptr;
        close_handle(dataMap);
        format = DXGI_FORMAT_UNKNOWN;
    }

    ~Hooked()
    {
        if (stop)
            SetEvent(stop);
        dropData();
        if (info)
            UnmapViewOfFile(info);
        for (HANDLE *h : {&handle, &keepAlive, &injector, &restart, &stop, &ready, &init, &mutexes[0], &mutexes[1],
                          &infoMap})
            close_handle(*h);
    }
};

GameCaptureSource::GameCaptureSource(D3D11Bridge &bridge, const std::string &target, bool compatible, bool audio,
                                     double fps)
    : m_bridge(bridge), m_target(widen(target)), m_compatible(compatible),
      /* Twice the canvas's rate: a frame is there for each of ours. */
      m_interval(std::uint64_t(1e9 / std::max(1.0, fps) / 2.0)), m_files(game_capture_files())
{
    if (audio)
        m_audio = std::make_shared<media::SwitchableInput>();
    m_fence = m_bridge.createSharedFence();
    if (m_files.empty()) {
        m_status = "The game capture files are missing from the program's folder";
        return;
    }
    register_vulkan_layer(m_files);
    m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread([this] { run(); });
}

GameCaptureSource::~GameCaptureSource()
{
    if (m_stop)
        SetEvent(m_stop);
    if (m_thread.joinable())
        m_thread.join();
    std::lock_guard lock(m_mutex);
    end();
    close_handle(m_stop);
}

void GameCaptureSource::say(const std::string &status)
{
    if (status != m_status)
        std::fprintf(stderr, "[game-capture] %s\n", status.c_str());
    m_status = status;
}

void GameCaptureSource::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster game capture");
    ULONGLONG next = 0;
    while (WaitForSingleObject(m_stop, 50) == WAIT_TIMEOUT) {
        {
            std::lock_guard lock(m_mutex);
            if (m_game) {
                if (!tend()) {
                    end();
                    next = GetTickCount64() + 3000;
                }
                continue;
            }
        }
        if (GetTickCount64() < next)
            continue;
        next = GetTickCount64() + 1000;
        const HWND window = m_target.empty() ? fullscreen_window() : window_titled(m_target);
        if (window && !begin(window))
            next = GetTickCount64() + 10000;
    }
}

/* Finds out about the game and injects the hook, outside the lock: the
 * offset programs take a moment. */
bool GameCaptureSource::begin(HWND window)
{
    auto game = std::make_unique<Hooked>();
    game->window = window;
    game->thread = GetWindowThreadProcessId(window, &game->process);
    game->program = program_of(game->process);
    if (game->process == GetCurrentProcessId() || left_alone(game->program))
        return true; /* not a game: look again soon */
    game->handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, game->process);
    const std::string program = narrow(game->program);
    if (!game->handle) {
        std::lock_guard lock(m_mutex);
        say("Cannot open " + program + ": if it runs as administrator, start the Broadcaster as administrator too");
        return false;
    }
    const bool wide = is_64bit(game->handle);
    const auto found = offsets(m_files, wide);
    if (!found) {
        std::lock_guard lock(m_mutex);
        say("The graphics offsets could not be read");
        return false;
    }
    /* Held while the hook should stay. */
    game->keepAlive = CreateMutexW(nullptr, FALSE, named(hook::kKeepAlive, game->process).c_str());
    game->restart = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, named(hook::kEventRestart, game->process).c_str());
    if (game->restart) {
        SetEvent(game->restart); /* hooked before: start again */
    } else {
        const fs::path files(m_files);
        const fs::path helper = files / (wide ? L"inject-helper64.exe" : L"inject-helper32.exe");
        const fs::path dll = files / (wide ? L"graphics-hook64.dll" : L"graphics-hook32.dll");
        const std::wstring arguments = L"\"" + dll.wstring() + L"\" " + (m_compatible ? L"1 " : L"0 ") +
                                       std::to_wstring(m_compatible ? game->thread : game->process);
        const auto code = run_program(helper, arguments, nullptr, 8000);
        if (!code || *code != 0) {
            std::lock_guard lock(m_mutex);
            say("Could not hook " + program +
                ": if it runs as administrator, start the Broadcaster as administrator too");
            return false;
        }
    }
    game->started = GetTickCount64();
    game->white = std::max(1.0f, display_color(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST)).sdrWhiteNits);
    std::lock_guard lock(m_mutex);
    m_game = std::move(game);
    say("Hooking " + program);
    /* The offsets go in once the hook's memory is there. */
    return true;
}

bool GameCaptureSource::tend()
{
    Hooked &game = *m_game;
    if (WaitForSingleObject(game.handle, 0) == WAIT_OBJECT_0 || !IsWindow(game.window)) {
        say("Waiting for a game");
        return false;
    }
    const std::string program = narrow(game.program);

    if (!game.connected) {
        /* The hook loads when the game next handles a message. */
        if (GetTickCount64() - game.started > 15000) {
            say(program + " did not take the hook (it may not draw with Direct3D, OpenGL or Vulkan)");
            return false;
        }
        const DWORD id = game.process;
        const DWORD rights = EVENT_MODIFY_STATE | SYNCHRONIZE;
        const auto event = [&](HANDLE &h, const wchar_t *name) {
            if (!h)
                h = OpenEventW(rights, FALSE, named(name, id).c_str());
            return h != nullptr;
        };
        const auto mutex = [&](HANDLE &h, const wchar_t *name) {
            if (!h)
                h = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, named(name, id).c_str());
            return h != nullptr;
        };
        if (!mutex(game.mutexes[0], hook::kTextureMutex1) || !mutex(game.mutexes[1], hook::kTextureMutex2) ||
            !event(game.restart, hook::kEventRestart) || !event(game.stop, hook::kEventStop) ||
            !event(game.ready, hook::kEventReady) || !event(game.init, hook::kEventInit))
            return true;
        if (!game.infoMap)
            game.infoMap = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, named(hook::kHookInfo, id).c_str());
        if (!game.infoMap)
            return true;
        game.info = static_cast<hook::HookInfo *>(
            MapViewOfFile(game.infoMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(hook::HookInfo)));
        if (!game.info)
            return false;
        const auto found = offsets(m_files, is_64bit(game.handle));
        game.info->offsets = *found;
        game.info->capture_overlay = false;
        game.info->force_shmem = false;
        game.info->unused_use_scale = false;
        game.info->allow_srgb_alias = true;
        game.info->frame_interval = m_interval;
        SetEvent(game.init);
        game.connected = true;
        return true;
    }

    if (WaitForSingleObject(game.stop, 0) == WAIT_OBJECT_0) {
        say("Waiting for a game");
        return false;
    }
    /* Set when the hook starts, and again after the game changes its size. */
    if (WaitForSingleObject(game.ready, 0) == WAIT_OBJECT_0 && !openData()) {
        say("The picture of " + program + " could not be opened");
        return false;
    }
    return true;
}

bool GameCaptureSource::openData()
{
    Hooked &game = *m_game;
    game.dropData();
    const hook::HookInfo &info = *game.info;
    if (info.hook_ver_major > hook::kHookMajor) {
        std::fprintf(stderr, "[game-capture] the hook is version %u.%u, newer than this program knows\n",
                     info.hook_ver_major, info.hook_ver_minor);
        return false;
    }
    for (const HWND window : {game.window, reinterpret_cast<HWND>(std::uintptr_t(info.window))}) {
        const std::wstring name = std::wstring(hook::kTexture) + L"_" +
                                  std::to_wstring(std::uint64_t(reinterpret_cast<std::uintptr_t>(window))) + L"_" +
                                  std::to_wstring(info.map_id);
        game.dataMap = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
        if (game.dataMap)
            break;
    }
    if (!game.dataMap)
        return false;
    game.data = static_cast<std::uint8_t *>(MapViewOfFile(game.dataMap, FILE_MAP_ALL_ACCESS, 0, 0, info.map_size));
    if (!game.data)
        return false;
    game.shared = info.type == hook::kTexture_;
    game.flipped = info.flip;
    game.pitch = info.pitch;
    game.width = info.cx;
    game.height = info.cy;
    if (game.shared) {
        const auto handle = reinterpret_cast<HANDLE>(
            std::uintptr_t(reinterpret_cast<const hook::ShtexData *>(game.data)->tex_handle));
        if (FAILED(m_bridge.device()->OpenSharedResource(handle, IID_PPV_ARGS(&game.texture))))
            return false; /* the game draws on another graphics card */
        D3D11_TEXTURE2D_DESC desc{};
        game.texture->GetDesc(&desc);
        game.format = plain_format(desc.Format);
        game.width = desc.Width;
        game.height = desc.Height;
    } else {
        game.format = plain_format(DXGI_FORMAT(info.format));
    }
    if (game.format == DXGI_FORMAT_UNKNOWN || !game.width || !game.height) {
        std::fprintf(stderr, "[game-capture] a picture format the program does not read: %u\n", info.format);
        return false;
    }
    setSize(game.width, game.height);
    if (m_audio)
        m_audio->set(std::make_shared<media::ProcessLoopbackInput>(game.process));
    say(narrow(game.program) + " · " + std::to_string(game.width) + "×" + std::to_string(game.height) +
        (game.shared ? "" : " · through memory"));
    return true;
}

void GameCaptureSource::end()
{
    m_game.reset();
    m_latest = -1;
    setSize(0, 0);
    if (m_audio)
        m_audio->set(nullptr);
}

bool GameCaptureSource::ensureSlot(Slot &slot, std::uint32_t width, std::uint32_t height, DXGI_FORMAT format)
{
    if (slot.texture.d3d12 && slot.width == width && slot.height == height && slot.format == format)
        return true;
    if (slot.texture.d3d12)
        m_retired.emplace_back(slot.texture, slot.readUntil);
    slot = {};
    try {
        slot.texture = m_bridge.createSharedTexture(width, height, format, L"Flux Broadcaster game capture slot");
    } catch (const std::exception &e) {
        std::fprintf(stderr, "[game-capture] %s\n", e.what());
        return false;
    }
    slot.width = width;
    slot.height = height;
    slot.format = format;
    return true;
}

/* The game's newest frame into the next slot. m_mutex held, engine thread. */
void GameCaptureSource::copyFrame()
{
    Hooked &game = *m_game;
    if (game.format == DXGI_FORMAT_UNKNOWN)
        return;
    const int target = (m_latest + 1) % kSlots;
    Slot &slot = m_slots[std::size_t(target)];
    if (!ensureSlot(slot, game.width, game.height, game.format))
        return;
    ID3D11DeviceContext4 *context = m_bridge.context();
    if (slot.readUntil)
        context->Wait(m_bridge.engineFrameFence(), slot.readUntil);
    if (game.shared) {
        context->CopyResource(slot.texture.d3d11.Get(), game.texture.Get());
    } else {
        const auto *shmem = reinterpret_cast<const hook::ShmemData *>(game.data);
        int current = shmem->last_tex;
        if (current < 0 || current > 1)
            return;
        const auto taken = [](HANDLE mutex) {
            const DWORD result = WaitForSingleObject(mutex, 0);
            return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
        };
        if (!taken(game.mutexes[current])) {
            current ^= 1;
            if (!taken(game.mutexes[current]))
                return;
        }
        const std::uint8_t *pixels = game.data + (current ? shmem->tex2_offset : shmem->tex1_offset);
        context->UpdateSubresource(slot.texture.d3d11.Get(), 0, nullptr, pixels, game.pitch, 0);
        ReleaseMutex(game.mutexes[current]);
    }
    slot.writtenValue = ++m_fenceValue;
    context->Signal(m_fence.d3d11.Get(), slot.writtenValue);
    context->Flush();
    m_latest = target;
}

bool GameCaptureSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::lock_guard lock(m_mutex);
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });
    if (!m_game)
        return false;
    copyFrame();
    if (m_latest < 0)
        return false;

    Slot &slot = m_slots[std::size_t(m_latest)];
    frame.context.waitOnQueue(m_fence.d3d12.Get(), slot.writtenValue, "the copy of a game capture");
    slot.readUntil = frame.frameFenceValue;
    picture.texture = frame.graph.importTexture(slot.texture.d3d12.Get(), {slot.width, slot.height, slot.format},
                                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                "Game capture");
    const bool hdr = slot.format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    picture.layout = hdr ? PixelLayout::ScRgb : PixelLayout::Rgbx;
    picture.format = slot.format;
    picture.scale = hdr ? 80.0f / m_game->white : 1.0f;
    picture.peak = hdr ? std::max(1.0f, 1000.0f / m_game->white) : 1.0f;
    picture.width = slot.width;
    picture.height = slot.height;
    picture.flipped = m_game->flipped;
    return true;
}

std::string GameCaptureSource::status() const
{
    std::lock_guard lock(m_mutex);
    return m_status;
}

} // namespace flux::broadcaster::engine
