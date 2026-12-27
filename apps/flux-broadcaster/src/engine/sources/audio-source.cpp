#include "audio-source.h"

#include "../media/asio-input.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>

namespace flux::broadcaster::engine {

namespace {

std::string narrow(const wchar_t *text)
{
    if (!text || !*text)
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(std::max(size, 1) - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

/* The executable name of a process, "" when it cannot be read. */
std::string executable_of(DWORD process)
{
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle)
        return {};
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    std::string name;
    if (QueryFullProcessImageNameW(handle, 0, path, &size)) {
        const wchar_t *slash = wcsrchr(path, L'\\');
        name = narrow(slash ? slash + 1 : path);
    }
    CloseHandle(handle);
    return name;
}

/* A running process with this executable name, preferring one with a
 * visible window (the main process of a multi-process browser), 0 when
 * there is none. */
DWORD find_process(const std::string &executable)
{
    const std::string wanted = lower(executable);
    DWORD windowed = 0;
    std::pair<const std::string *, DWORD *> context{&wanted, &windowed};
    EnumWindows(
        [](HWND window, LPARAM param) -> BOOL {
            auto *context = reinterpret_cast<std::pair<const std::string *, DWORD *> *>(param);
            if (!IsWindowVisible(window) || GetWindowTextLengthW(window) == 0)
                return TRUE;
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process && lower(executable_of(process)) == *context->first) {
                *context->second = process;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));
    if (windowed)
        return windowed;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W entry{sizeof entry};
    DWORD found = 0;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !found; ok = Process32NextW(snapshot, &entry))
        if (lower(narrow(entry.szExeFile)) == wanted)
            found = entry.th32ProcessID;
    CloseHandle(snapshot);
    return found;
}

} // namespace

std::vector<AudioApplication> list_audio_applications()
{
    std::map<std::string, AudioApplication> byName;
    EnumWindows(
        [](HWND window, LPARAM param) -> BOOL {
            auto *apps = reinterpret_cast<std::map<std::string, AudioApplication> *>(param);
            if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) || GetWindowTextLengthW(window) == 0)
                return TRUE;
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process == GetCurrentProcessId())
                return TRUE;
            const std::string exe = executable_of(process);
            if (exe.empty() || apps->count(lower(exe)))
                return TRUE;
            wchar_t title[256];
            GetWindowTextW(window, title, 256);
            (*apps)[lower(exe)] = {exe, exe + " · " + narrow(title)};
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&byName));
    std::vector<AudioApplication> list;
    for (auto &[key, app] : byName)
        list.push_back(std::move(app));
    return list;
}

AudioSource::AudioSource(SourceKind kind, const std::string &device, const std::string &asioChannels) : m_kind(kind)
{
    if (kind == SourceKind::AudioApplication) {
        m_executable = device;
        m_application = std::make_shared<media::SwitchableInput>();
        m_input = m_application;
        m_thread = std::thread([this] { watch(); });
    } else if (device == "tone") {
        m_input = std::make_shared<media::ToneInput>();
    } else if (device.starts_with(media::kAsioPrefix)) {
        m_input = std::make_shared<media::AsioInput>(device, asioChannels);
    } else {
        m_input = std::make_shared<media::WasapiInput>(kind == SourceKind::AudioOutput
                                                           ? media::AudioInputKind::OutputCapture
                                                           : media::AudioInputKind::InputCapture,
                                                       device);
    }
}

AudioSource::~AudioSource()
{
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void AudioSource::watch()
{
    std::unique_lock lock(m_mutex);
    while (!m_stop) {
        lock.unlock();
        const DWORD current = m_process.load();
        bool alive = false;
        if (current) {
            if (HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, current)) {
                alive = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
                CloseHandle(handle);
            }
        }
        if (!alive) {
            const DWORD process = m_executable.empty() ? 0 : find_process(m_executable);
            m_process = process;
            m_application->set(process ? std::make_shared<media::ProcessLoopbackInput>(process) : nullptr);
        }
        lock.lock();
        m_wake.wait_for(lock, std::chrono::seconds(2), [this] { return m_stop; });
    }
}

std::string AudioSource::status() const
{
    if (m_kind == SourceKind::AudioApplication && m_process.load() == 0)
        return m_executable.empty() ? "No application chosen" : "Waiting for " + m_executable;
    return m_input->status();
}

} // namespace flux::broadcaster::engine
