#pragma once

/* Link to the Flux Motion title server.
 *
 * Flux Motion titles render in a helper process: flux-motion-renderer with
 * --broadcaster-title-server, which runs the same title source and GPU
 * compositor as the OBS plugin on its own D3D11 device on our GPU. Frames
 * come back through textures and fences shared with our D3D12 device (see
 * Renderer/broadcaster-title-server.h in apps/flux-motion for the protocol).
 * A crash there costs the titles, never the program or the stream.
 *
 * The link starts the server on first use and restarts it when asked again
 * after it exited. Commands go out on its stdin, replies come back on its
 * stdout on a reader thread. */

#include "../d3d12/d3d12-context.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <condition_variable>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

struct MotionTitle {
    std::string id;
    std::string name;
    std::uint32_t width = 0, height = 0;
    double duration = 0;
    std::vector<std::string> rows; // cue rows, exposed values joined; empty for a single-cue title
    std::vector<std::string> columns;            // headers of the exposed values
    std::vector<std::vector<std::string>> cells; // each row's values, per column (raw text)
    std::string kinds;                           // per column: 't' text, 'i' image (a file), 's' one value for every row
    std::string thumbnail;                       // the stored screenshot: PNG in base64, may be empty
    std::string meta;                            // protocol 3: base64 JSON (data sources, mappings, playback)
};

struct MotionCueStatus {
    bool active = false;
    bool ending = false;
    bool pending = false;
    double remaining = 0;
    bool changes = false; /* the title changed after the row on air was cued */
};

class MotionLink {
public:
    struct Attachment {
        std::uint32_t width = 0, height = 0;
        HANDLE textures[3] = {}; /* ours, duplicated from the server */
        HANDLE readyFence = nullptr;
        HANDLE audio = nullptr; /* the title's sound (title-audio-ring.h); may be null */
    };
    struct Listener {
        std::function<void(const Attachment &)> attached; /* handles: the listener closes them */
        std::function<void(const std::string &)> failed;
        std::function<void(const MotionCueStatus &)> status;
        /* Serial of the first frame in a new cue state: 0 off, 1 on air,
         * 2 outro. */
        std::function<void(std::uint64_t, int)> cueFrame;
        /* The server dropped the title (its size changed in the editor):
         * attach it again. */
        std::function<void(const std::string &)> detached;
    };

    MotionLink(LUID adapter, std::uint32_t fps);
    ~MotionLink();

    /* Titles in the Flux Motion project store; starts the server and waits
     * for it (up to timeoutMs) the first time. Empty with error set when the
     * server is unavailable. */
    std::vector<MotionTitle> titles(int timeoutMs, std::string *error);

    /* Shows a title under key: the listener hears back on the reader thread.
     * releaseFence is our handle; the link duplicates it into the server. */
    bool attach(const std::string &key, const std::string &titleId, HANDLE releaseFence, Listener listener,
                std::string *error);
    void detach(const std::string &key);
    void cue(const std::string &key, int row = -1, bool reload = false);

    /* The engine's tick grid {origin in QPC nanoseconds, fps}: the server
     * ticks 0.5 ms after every engine tick, so a cue sent before a tick is
     * in that tick's frame. Sent to a running server too. */
    void setGrid(std::pair<std::int64_t, std::uint32_t> grid);
    void uncue(const std::string &key);
    /* The title source's settings for key (JSON with the OBS source's keys:
     * camera override, Scene Masks); protocol 4. */
    void options(const std::string &key, const std::string &json);

    /* A scene shared with the server for Scene Masks (protocol 4): three
     * textures and their ready fence. The link owns the handles; it sends
     * them again to a restarted server. */
    void setSceneFeed(const std::string &name, std::uint32_t width, std::uint32_t height,
                      const std::array<HANDLE, 4> &handles);
    void removeSceneFeed(const std::string &name);
    /* The running server's protocol; 0 before one is ready. */
    int protocol() const;

    /* An edit of the title store (protocol 2; see broadcaster-title-server.h):
     * fields after "req <n>". done runs on the reader thread with whether it
     * worked and its result (a title id, a row) or the error. Starts the
     * server if needed: call off the interface thread. */
    using Done = std::function<void(bool ok, const std::string &result)>;
    void request(const std::vector<std::string> &fields, Done done);

    /* Where the renderer is: FLUX_BROADCASTER_MOTION_RENDERER, else the
     * Flux Suite install. Empty when not found. */
    static std::wstring rendererPath();

    /* The Flux Motion project scope whose titles the server serves (the scene
     * collection's); before the server starts. */
    void setScope(const std::wstring &scope);
    /* Stops the server for good: this link serves an earlier scope. */
    void retire();

    /* Counts the editor's saves of the title store the server saw: when it
     * changes, list the titles again. */
    std::uint64_t storeChanges() const { return m_storeChanges.load(); }

private:
    bool ensureRunning(std::string *error);
    void send(const std::string &line);
    void readLoop();
    void handleLine(const std::string &line);
    void stopProcess();
    struct Feed {
        std::uint32_t width = 0, height = 0;
        std::array<HANDLE, 4> handles{};
    };
    void sendFeed(const std::string &name, const Feed &feed); /* with m_mutex held */
    HANDLE duplicateFromServer(std::uint64_t value) const;

    LUID m_adapter;
    std::uint32_t m_fps;
    std::int64_t m_gridOrigin = 0;

    std::mutex m_startMutex;
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    HANDLE m_process = nullptr;
    HANDLE m_job = nullptr;
    HANDLE m_stdinWrite = nullptr;
    HANDLE m_stdoutRead = nullptr;
    std::thread m_reader;
    bool m_ready = false;
    bool m_exited = false;
    std::uint64_t m_generation = 0;

    std::vector<MotionTitle> m_titles;
    std::vector<MotionTitle> m_incoming;
    std::uint64_t m_titlesSerial = 0;
    std::atomic<std::uint64_t> m_storeChanges{0};

    std::map<std::string, Feed> m_feeds;
    std::map<std::string, Listener> m_listeners;
    int m_protocol = 0;
    std::wstring m_scope; /* with m_mutex held */
    bool m_retired = false;
    std::uint64_t m_nextRequest = 1;
    std::map<std::uint64_t, Done> m_requests;
};

} // namespace flux::broadcaster::engine
