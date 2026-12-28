#pragma once

/* One line per lost frame in %TEMP%\flux-broadcaster-late-frames.log. The
 * render thread only queues the text; a thread of its own writes it, so a slow
 * disk never costs another frame. */

#include <windows.h>

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

/* Appends lines to a file on a thread of its own: add() only queues, so it is
 * safe on the render thread. At 5 MB the file starts over; the one before is
 * kept as ".old". The destructor writes what is queued. */
class BackgroundLog {
public:
    explicit BackgroundLog(std::string file) : m_file(std::move(file)), m_writer([this] { write(); }) {}

    ~BackgroundLog()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        m_writer.join();
    }

    BackgroundLog(const BackgroundLog &) = delete;
    BackgroundLog &operator=(const BackgroundLog &) = delete;

    /* text as it goes into the file, with its line end. */
    void add(std::string text)
    {
        {
            std::lock_guard lock(m_mutex);
            if (m_lines.size() >= 1000)
                return; /* the disk does not keep up */
            m_lines.push_back(std::move(text));
        }
        m_wake.notify_one();
    }

    /* name in %TEMP%; empty (nothing is written) when there is none. */
    static std::string inTemp(const char *name)
    {
        char buffer[MAX_PATH];
        const DWORD length = GetTempPathA(MAX_PATH, buffer);
        if (!length || length >= MAX_PATH)
            return {};
        return std::string(buffer) + name;
    }

private:
    void write()
    {
        for (;;) {
            std::vector<std::string> lines;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stop || !m_lines.empty(); });
                if (m_lines.empty())
                    return;
                lines.swap(m_lines);
            }
            if (m_file.empty())
                continue;
            WIN32_FILE_ATTRIBUTE_DATA data{};
            if (GetFileAttributesExA(m_file.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeLow > (5u << 20))
                MoveFileExA(m_file.c_str(), (m_file + ".old").c_str(), MOVEFILE_REPLACE_EXISTING);
            if (FILE *out = _fsopen(m_file.c_str(), "a", _SH_DENYNO)) {
                for (const std::string &line : lines)
                    std::fputs(line.c_str(), out);
                std::fclose(out);
            }
        }
    }

    const std::string m_file;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::vector<std::string> m_lines;
    bool m_stop = false;
    std::thread m_writer; /* last: it uses the members above */
};

class LateFrameLog {
public:
    /* The local date and time go in front. */
    void add(const char *line)
    {
        SYSTEMTIME now;
        GetLocalTime(&now);
        char stamp[32];
        std::snprintf(stamp, sizeof stamp, "%04u-%02u-%02u %02u:%02u:%02u.%03u\t", now.wYear, now.wMonth, now.wDay,
                      now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
        m_log.add(std::string(stamp) + line + '\n');
    }

private:
    static std::string path()
    {
        char buffer[MAX_PATH];
        /* Tests keep theirs apart. */
        if (const DWORD n = GetEnvironmentVariableA("FLUX_BROADCASTER_LATE_LOG", buffer, MAX_PATH); n && n < MAX_PATH)
            return buffer;
        return BackgroundLog::inTemp("flux-broadcaster-late-frames.log");
    }

    BackgroundLog m_log{path()};
};

} // namespace flux::broadcaster::engine
