#include "motion-link.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace flux::broadcaster::engine {

namespace {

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

/* Cue cells (protocol 2) keep tabs, line breaks and backslashes escaped. */
std::string escape(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c;
        }
    }
    return out;
}

std::string unescape(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 == text.size()) {
            out += text[i];
            continue;
        }
        const char next = text[++i];
        out += next == 't' ? '\t' : next == 'n' ? '\n' : next == 'r' ? '\r' : next;
    }
    return out;
}

std::wstring environment(const wchar_t *name)
{
    wchar_t *value = nullptr;
    std::size_t length = 0;
    std::wstring result;
    if (_wdupenv_s(&value, &length, name) == 0 && value)
        result = value;
    std::free(value);
    return result;
}

bool file_exists(const std::wstring &path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::string base64(const std::string &data)
{
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        std::uint32_t bits = std::uint32_t(std::uint8_t(data[i])) << 16;
        if (i + 1 < data.size())
            bits |= std::uint32_t(std::uint8_t(data[i + 1])) << 8;
        if (i + 2 < data.size())
            bits |= std::uint8_t(data[i + 2]);
        out += table[bits >> 18];
        out += table[(bits >> 12) & 63];
        out += i + 1 < data.size() ? table[(bits >> 6) & 63] : '=';
        out += i + 2 < data.size() ? table[bits & 63] : '=';
    }
    return out;
}

} // namespace

MotionLink::MotionLink(LUID adapter, std::uint32_t fps) : m_adapter(adapter), m_fps(fps) {}

MotionLink::~MotionLink()
{
    stopProcess();
}

void MotionLink::setScope(const std::wstring &scope)
{
    std::lock_guard lock(m_mutex);
    m_scope = scope;
}

void MotionLink::retire()
{
    /* Not while another caller is starting it. */
    std::lock_guard start(m_startMutex);
    {
        std::lock_guard lock(m_mutex);
        m_retired = true;
    }
    stopProcess();
}

std::wstring MotionLink::rendererPath()
{
    std::wstring path = environment(L"FLUX_BROADCASTER_MOTION_RENDERER");
    if (!path.empty())
        return file_exists(path) ? path : std::wstring();
    const std::wstring programFiles = environment(L"ProgramFiles");
    path = programFiles + L"\\Flux Suite\\Flux Motion\\flux-motion-renderer.exe";
    return file_exists(path) ? path : std::wstring();
}

bool MotionLink::ensureRunning(std::string *error)
{
    /* One caller starts the server at a time; the others then find it. */
    std::lock_guard start(m_startMutex);
    std::unique_lock lock(m_mutex);
    if (m_retired) {
        if (error)
            *error = "The scene collection changed";
        return false;
    }
    if (m_process && !m_exited) {
        /* Started by another caller: wait for its ready line. */
        m_changed.wait_for(lock, std::chrono::seconds(30), [&] { return m_ready || m_exited; });
        if (m_ready)
            return true;
        if (error)
            *error = "The Graphics server did not start";
        return false;
    }
    lock.unlock();
    stopProcess();
    lock.lock();

    const std::wstring renderer = rendererPath();
    if (renderer.empty()) {
        if (error)
            *error = "Graphics is not installed (flux-motion-renderer.exe not found)";
        return false;
    }

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE stdinRead = nullptr, stdinWrite = nullptr, stdoutRead = nullptr, stdoutWrite = nullptr;
    if (!CreatePipe(&stdinRead, &stdinWrite, &inherit, 0) || !CreatePipe(&stdoutRead, &stdoutWrite, &inherit, 0)) {
        if (error)
            *error = "Could not create pipes for Graphics";
        return false;
    }
    SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0);

    /* The server's own log: stderr to a file in the temp folder. */
    std::wstring logPath = environment(L"TEMP") + L"\\flux-broadcaster-motion.log";
    HANDLE log = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    /* Only these three handles are inherited. */
    HANDLE inherited[3] = {stdinRead, stdoutWrite, log != INVALID_HANDLE_VALUE ? log : stdoutWrite};
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<std::uint8_t> attributeBuffer(attributeSize);
    auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                              log != INVALID_HANDLE_VALUE ? sizeof(inherited) : 2 * sizeof(HANDLE), nullptr,
                              nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = stdinRead;
    startup.StartupInfo.hStdOutput = stdoutWrite;
    startup.StartupInfo.hStdError = log != INVALID_HANDLE_VALUE ? log : stdoutWrite;
    startup.lpAttributeList = attributes;

    wchar_t luid[64];
    swprintf_s(luid, L"%lx:%lx", static_cast<unsigned long>(m_adapter.HighPart), m_adapter.LowPart);
    std::wstring command = L"\"" + renderer + L"\" --broadcaster-title-server --adapter-luid " + luid +
                           L" --render-frame-rate " + std::to_wstring(m_fps) + L" --tick-origin-ns " +
                           std::to_wstring(m_gridOrigin);
    /* FLUX_BROADCASTER_MOTION_CONFIG: a title store of its own (tests). */
    const std::wstring config = environment(L"FLUX_BROADCASTER_MOTION_CONFIG");
    if (!config.empty())
        command += L" --config-root \"" + config + L"\"";
    const std::wstring scope = !m_scope.empty() ? m_scope
                               : !config.empty() ? std::wstring(L"Flux Broadcaster") : std::wstring();
    if (!scope.empty())
        command += L" --project-scope \"" + scope + L"\"";
    const std::wstring folder = renderer.substr(0, renderer.find_last_of(L"\\/"));

    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(renderer.c_str(), command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                                        nullptr, folder.c_str(), &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    CloseHandle(stdinRead);
    CloseHandle(stdoutWrite);
    if (log != INVALID_HANDLE_VALUE)
        CloseHandle(log);
    if (!created) {
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        if (error)
            *error = "Could not start the Graphics server";
        return false;
    }

    /* The server dies with us, even if we crash. */
    m_job = CreateJobObjectW(nullptr, nullptr);
    if (m_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(m_job, process.hProcess);
    }
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);

    m_process = process.hProcess;
    m_stdinWrite = stdinWrite;
    m_stdoutRead = stdoutRead;
    m_ready = false;
    m_exited = false;
    ++m_generation;
    m_reader = std::thread([this] { readLoop(); });

    /* libobs, fonts and the effect catalog take a few seconds to load. */
    m_changed.wait_for(lock, std::chrono::seconds(30), [&] { return m_ready || m_exited; });
    if (m_ready) {
        for (const auto &[name, feed] : m_feeds)
            sendFeed(name, feed);
        return true;
    }
    if (error)
        *error = m_exited ? "The Graphics server stopped while starting (see %TEMP%\\flux-broadcaster-motion.log)"
                          : "The Graphics server did not start in time";
    return false;
}

void MotionLink::stopProcess()
{
    HANDLE process = nullptr, job = nullptr, input = nullptr, output = nullptr;
    std::thread reader;
    {
        std::lock_guard lock(m_mutex);
        process = std::exchange(m_process, nullptr);
        job = std::exchange(m_job, nullptr);
        input = std::exchange(m_stdinWrite, nullptr);
        output = std::exchange(m_stdoutRead, nullptr);
        reader = std::move(m_reader);
        m_ready = false;
    }
    if (input) {
        const char quit[] = "quit\n";
        DWORD written = 0;
        WriteFile(input, quit, DWORD(sizeof(quit) - 1), &written, nullptr);
        CloseHandle(input);
    }
    if (process) {
        if (WaitForSingleObject(process, 3000) != WAIT_OBJECT_0)
            TerminateProcess(process, 1);
        CloseHandle(process);
    }
    if (reader.joinable())
        reader.join();
    if (output)
        CloseHandle(output);
    if (job)
        CloseHandle(job);
}

void MotionLink::send(const std::string &line)
{
    std::lock_guard lock(m_mutex);
    if (!m_stdinWrite)
        return;
    const std::string data = line + "\n";
    DWORD written = 0;
    WriteFile(m_stdinWrite, data.data(), DWORD(data.size()), &written, nullptr);
}

void MotionLink::options(const std::string &key, const std::string &json)
{
    send("options\t" + key + "\t" + base64(json));
}

void MotionLink::sendFeed(const std::string &name, const Feed &feed)
{
    if (!m_process || !m_stdinWrite || m_protocol < 4)
        return;
    std::string line = "scene\t" + name + "\t" + std::to_string(feed.width) + "\t" + std::to_string(feed.height);
    for (const HANDLE handle : feed.handles) {
        HANDLE theirs = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), handle, m_process, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS))
            return;
        line += "\t" + std::to_string(reinterpret_cast<std::uintptr_t>(theirs));
    }
    line += "\n";
    DWORD written = 0;
    WriteFile(m_stdinWrite, line.data(), DWORD(line.size()), &written, nullptr);
}

void MotionLink::setSceneFeed(const std::string &name, std::uint32_t width, std::uint32_t height,
                              const std::array<HANDLE, 4> &handles)
{
    std::lock_guard lock(m_mutex);
    Feed &feed = m_feeds[name];
    for (const HANDLE handle : feed.handles)
        if (handle)
            CloseHandle(handle);
    feed = {width, height, handles};
    if (m_ready)
        sendFeed(name, feed);
}

void MotionLink::removeSceneFeed(const std::string &name)
{
    {
        std::lock_guard lock(m_mutex);
        const auto found = m_feeds.find(name);
        if (found == m_feeds.end())
            return;
        for (const HANDLE handle : found->second.handles)
            if (handle)
                CloseHandle(handle);
        m_feeds.erase(found);
    }
    send("scene-gone\t" + name);
}

int MotionLink::protocol() const
{
    std::lock_guard lock(m_mutex);
    return m_ready ? m_protocol : 0;
}

void MotionLink::readLoop()
{
    HANDLE input = nullptr;
    {
        std::lock_guard lock(m_mutex);
        input = m_stdoutRead;
    }
    std::string pending;
    char buffer[4096];
    DWORD read = 0;
    while (ReadFile(input, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
        pending.append(buffer, read);
        std::size_t end;
        while ((end = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, end);
            pending.erase(0, end + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            handleLine(line);
        }
    }

    /* The server is gone: every title shown through it stops. */
    std::map<std::string, Listener> listeners;
    std::map<std::uint64_t, Done> requests;
    {
        std::lock_guard lock(m_mutex);
        m_exited = true;
        m_ready = false;
        listeners.swap(m_listeners);
        requests.swap(m_requests);
    }
    m_changed.notify_all();
    for (auto &[serial, done] : requests)
        if (done)
            done(false, "Graphics server stopped");
    for (auto &[key, listener] : listeners)
        if (listener.failed)
            listener.failed("Graphics server stopped");
}

HANDLE MotionLink::duplicateFromServer(std::uint64_t value) const
{
    HANDLE result = nullptr;
    if (!m_process || !value ||
        !DuplicateHandle(m_process, HANDLE(value), GetCurrentProcess(), &result, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return nullptr;
    return result;
}

void MotionLink::handleLine(const std::string &line)
{
    const auto fields = split_tabs(line);
    if (fields.empty())
        return;
    const std::string &type = fields[0];
    if (type == "ready") {
        {
            std::lock_guard lock(m_mutex);
            m_ready = true;
            m_protocol = fields.size() >= 2 ? std::atoi(fields[1].c_str()) : 1;
        }
        m_changed.notify_all();
    } else if (type == "title" && fields.size() >= 6) {
        std::lock_guard lock(m_mutex);
        m_incoming.push_back({fields[1], fields[2], std::uint32_t(std::strtoul(fields[3].c_str(), nullptr, 10)),
                              std::uint32_t(std::strtoul(fields[4].c_str(), nullptr, 10)),
                              std::atof(fields[5].c_str())});
    } else if (type == "row" && fields.size() >= 4) {
        std::lock_guard lock(m_mutex);
        if (!m_incoming.empty() && m_incoming.back().id == fields[1]) {
            m_incoming.back().rows.push_back(fields[3]);
            std::vector<std::string> cells(fields.begin() + 4, fields.end());
            if (m_protocol >= 2)
                for (std::string &cell : cells)
                    cell = unescape(cell);
            m_incoming.back().cells.push_back(std::move(cells));
        }
    } else if (type == "kinds" && fields.size() >= 2) {
        std::lock_guard lock(m_mutex);
        if (!m_incoming.empty() && m_incoming.back().id == fields[1]) {
            std::string kinds;
            for (std::size_t i = 2; i < fields.size(); ++i)
                kinds += fields[i].empty() ? 't' : fields[i][0];
            m_incoming.back().kinds = kinds;
        }
    } else if (type == "done" && fields.size() >= 3) {
        Done done;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_requests.find(std::strtoull(fields[1].c_str(), nullptr, 10));
            if (found == m_requests.end())
                return;
            done = std::move(found->second);
            m_requests.erase(found);
        }
        if (done)
            done(fields[2] == "1", fields.size() >= 4 ? fields[3] : std::string());
    } else if (type == "columns" && fields.size() >= 2) {
        std::lock_guard lock(m_mutex);
        if (!m_incoming.empty() && m_incoming.back().id == fields[1])
            m_incoming.back().columns.assign(fields.begin() + 2, fields.end());
    } else if (type == "thumb" && fields.size() >= 3) {
        std::lock_guard lock(m_mutex);
        if (!m_incoming.empty() && m_incoming.back().id == fields[1])
            m_incoming.back().thumbnail = fields[2];
    } else if (type == "meta" && fields.size() >= 3) {
        std::lock_guard lock(m_mutex);
        if (!m_incoming.empty() && m_incoming.back().id == fields[1])
            m_incoming.back().meta = fields[2];
    } else if (type == "titles-end") {
        {
            std::lock_guard lock(m_mutex);
            m_titles = std::move(m_incoming);
            m_incoming.clear();
            ++m_titlesSerial;
        }
        m_changed.notify_all();
    } else if (type == "attached" && fields.size() >= 8) {
        Listener listener;
        Attachment attachment;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_listeners.find(fields[1]);
            if (found == m_listeners.end())
                return;
            listener = found->second;
            attachment.width = std::uint32_t(std::strtoul(fields[2].c_str(), nullptr, 10));
            attachment.height = std::uint32_t(std::strtoul(fields[3].c_str(), nullptr, 10));
            for (int slot = 0; slot < 3; ++slot)
                attachment.textures[slot] = duplicateFromServer(std::strtoull(fields[4 + slot].c_str(), nullptr, 10));
            attachment.readyFence = duplicateFromServer(std::strtoull(fields[7].c_str(), nullptr, 10));
            if (fields.size() >= 9 && fields[8] != "0")
                attachment.audio = duplicateFromServer(std::strtoull(fields[8].c_str(), nullptr, 10));
        }
        if (listener.attached)
            listener.attached(attachment);
    } else if (type == "titles-changed") {
        ++m_storeChanges;
    } else if (type == "detached" && fields.size() >= 2) {
        Listener listener;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_listeners.find(fields[1]);
            if (found == m_listeners.end())
                return;
            listener = found->second;
            m_listeners.erase(found);
        }
        const std::string message = fields.size() >= 3 ? fields[2] : std::string("Title detached");
        if (listener.detached)
            listener.detached(message);
        else if (listener.failed)
            listener.failed(message);
    } else if (type == "failed" && fields.size() >= 2) {
        Listener listener;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_listeners.find(fields[1]);
            if (found == m_listeners.end())
                return;
            listener = found->second;
            m_listeners.erase(found);
        }
        if (listener.failed)
            listener.failed(fields.size() >= 3 ? fields[2] : std::string("Title failed"));
    } else if (type == "cue-frame" && fields.size() >= 4) {
        Listener listener;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_listeners.find(fields[1]);
            if (found == m_listeners.end())
                return;
            listener = found->second;
        }
        if (listener.cueFrame)
            listener.cueFrame(std::strtoull(fields[2].c_str(), nullptr, 10), std::atoi(fields[3].c_str()));
    } else if (type == "status" && fields.size() >= 6) {
        Listener listener;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_listeners.find(fields[1]);
            if (found == m_listeners.end())
                return;
            listener = found->second;
        }
        if (listener.status)
            listener.status({fields[2] == "1", fields[3] == "1", fields[4] == "1", std::atof(fields[5].c_str()),
                             fields.size() >= 7 && fields[6] == "1"});
    }
}

std::vector<MotionTitle> MotionLink::titles(int timeoutMs, std::string *error)
{
    if (!ensureRunning(error))
        return {};
    std::uint64_t serial = 0;
    {
        std::lock_guard lock(m_mutex);
        serial = m_titlesSerial;
    }
    send("list");
    std::unique_lock lock(m_mutex);
    if (!m_changed.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                            [&] { return m_titlesSerial != serial || m_exited; }) ||
        m_titlesSerial == serial) {
        if (error)
            *error = "Graphics did not answer";
        return {};
    }
    return m_titles;
}

bool MotionLink::attach(const std::string &key, const std::string &titleId, HANDLE releaseFence, Listener listener,
                        std::string *error)
{
    if (!ensureRunning(error))
        return false;
    HANDLE serverHandle = nullptr;
    {
        std::lock_guard lock(m_mutex);
        if (!m_process || !DuplicateHandle(GetCurrentProcess(), releaseFence, m_process, &serverHandle, 0, FALSE,
                                           DUPLICATE_SAME_ACCESS)) {
            if (error)
                *error = "Could not share the fence with Graphics";
            return false;
        }
        m_listeners[key] = std::move(listener);
    }
    send("attach\t" + clean(key) + "\t" + clean(titleId) + "\t" +
         std::to_string(reinterpret_cast<std::uintptr_t>(serverHandle)));
    return true;
}

void MotionLink::detach(const std::string &key)
{
    {
        std::lock_guard lock(m_mutex);
        if (!m_listeners.erase(key))
            return;
    }
    send("detach\t" + clean(key));
}

void MotionLink::setGrid(std::pair<std::int64_t, std::uint32_t> grid)
{
    if (grid.second == 0)
        return;
    bool running = false;
    {
        std::lock_guard lock(m_mutex);
        running = m_ready && (grid.first != m_gridOrigin || grid.second != m_fps);
        m_gridOrigin = grid.first;
        m_fps = grid.second;
    }
    if (running)
        send("grid\t" + std::to_string(grid.first) + "\t" + std::to_string(grid.second));
}

void MotionLink::cue(const std::string &key, int row, bool reload)
{
    send("cue\t" + clean(key) + "\t" + std::to_string(row) + (reload ? "\treload" : ""));
}

void MotionLink::uncue(const std::string &key)
{
    send("uncue\t" + clean(key));
}

void MotionLink::request(const std::vector<std::string> &fields, Done done)
{
    std::string error;
    if (!ensureRunning(&error)) {
        if (done)
            done(false, error);
        return;
    }
    std::string line;
    {
        std::lock_guard lock(m_mutex);
        if (m_protocol < 2) {
            if (done)
                done(false, "This Graphics version is too old to edit graphics from Flux Broadcaster: update Graphics");
            return;
        }
        const std::uint64_t serial = m_nextRequest++;
        m_requests[serial] = std::move(done);
        line = "req\t" + std::to_string(serial);
    }
    /* A cell's value (the last field of "cell") is escaped; the rest are
     * names, ids and numbers. */
    for (std::size_t i = 0; i < fields.size(); ++i)
        line += "\t" + (fields[0] == "cell" && i == 4 ? escape(fields[i]) : clean(fields[i]));
    send(line);
}

} // namespace flux::broadcaster::engine
