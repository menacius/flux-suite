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
#include <deque>
#include <optional>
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
        /* What keeps its virtual set off the ray tracer: the reason (see
         * ray_tracing_problem; 0 nothing any more) and the layer. */
        std::function<void(int, const std::string &)> rayTracing;
    };

    MotionLink(LUID adapter, std::uint32_t fps);
    ~MotionLink();

    /* Titles in the Flux Motion project store; starts the server and waits
     * for it (up to timeoutMs) the first time. Empty with error set when the
     * server is unavailable. */
    std::vector<MotionTitle> titles(int timeoutMs, std::string *error);

    /* Shows a title under key: the listener hears back on the reader thread.
     * releaseFence is our handle; the link duplicates it into the server.
     * join: the key of another source of the title, which the new one joins
     * where it is in its cue (protocol 8). */
    bool attach(const std::string &key, const std::string &titleId, HANDLE releaseFence, const std::string &join, Listener listener,
                std::string *error, bool portrait = false);
    void detach(const std::string &key);
    void cue(const std::string &key, int row = -1, bool reload = false);

    /* The engine's tick grid {origin in QPC nanoseconds, fps}: the server
     * ticks 0.5 ms after every engine tick, so a cue sent before a tick is
     * in that tick's frame. Sent to a running server too. */
    /* Virtual sets of graphics are ray traced (the app's setting). */
    void setRayTracing(bool on);
    /* And with DLSS Ray Reconstruction where it runs. */
    void setRayReconstruction(bool on);
    /* And upscaled: 0 not, 1 DLSS, 2 FSR; quality 0 (full size) to 4. */
    void setUpscaling(int upscaler, int quality);
    /* Passes a frame of an unfinished ray traced set, 1 to 4. */
    void setRayPasses(int passes);
    void setGrid(std::pair<std::int64_t, std::uint32_t> grid);
    void uncue(const std::string &key);
    /* Whether the title under key is shown anywhere (protocol 5): the server
     * does not draw one that is not. Never blocks: any thread, the engine's
     * too. Dropped before the server is ready. */
    void use(const std::string &key, bool inUse);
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
    /* The server's GPU time per frame (protocol 9); 0 while none runs. */
    double gpuFrameMs() const { return m_gpuFrameMs.load(std::memory_order_relaxed); }
    /* The shaders it compiles for the first time (protocol 10): done, of how
     * many; of 0 when it compiles none. */
    std::pair<std::uint32_t, std::uint32_t> shaders() const
    {
        const std::uint64_t both = m_shaders.load(std::memory_order_relaxed);
        return {std::uint32_t(both >> 32), std::uint32_t(both)};
    }

    /* An edit of the title store (protocol 2; see broadcaster-title-server.h):
     * fields after "req <n>". done runs on the reader thread with whether it
     * worked and its result (a title id, a row) or the error. Starts the
     * server if needed: call off the interface thread. */
    using Done = std::function<void(bool ok, const std::string &result)>;
    void request(const std::vector<std::string> &fields, Done done);

    /* Where the renderer is: FLUX_BROADCASTER_MOTION_RENDERER, else the
     * Flux Suite install. Empty when not found. */
    static std::wstring rendererPath();
    /* A handle of the running server's process for the statistics (the
     * caller closes it); null while none runs. */
    HANDLE duplicateProcess() const;

    /* The Flux Motion project scope whose titles the server serves (the scene
     * collection's); before the server starts. */
    void setScope(const std::wstring &scope);
    /* Stops the server for good: this link serves an earlier scope. */
    void retire();

    /* Counts the editor's saves of the title store the server saw: when it
     * changes, list the titles again. */
    std::uint64_t storeChanges() const { return m_storeChanges.load(); }
    /* Titles whose rows changed on air since the last call (protocol 6):
     * id, columns, kinds, rows, cells and meta; the rest is left out. */
    std::vector<MotionTitle> takeRowUpdates();

private:
    bool ensureRunning(std::string *error);
    /* Queues a line for the writer thread: never blocks on the pipe. */
    void send(const std::string &line);
    /* With m_mutex held: the title the "columns", "kinds", "row" and "meta"
     * lines being read belong to (the list's last, or a "rows" block). */
    MotionTitle *listedLocked(const std::string &id);
    void enqueue(std::string data);
    void writeLoop(HANDLE output);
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
    bool m_rayTracing = true;
    bool m_rayReconstruction = false;
    std::pair<int, int> m_upscaling{0, 1};
    int m_rayPasses = 2;
    std::int64_t m_launchedOrigin = 0; /* the grid the running server was started with */
    std::uint32_t m_launchedFps = 0;

    std::mutex m_startMutex;
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    HANDLE m_process = nullptr;
    HANDLE m_job = nullptr;
    HANDLE m_stdinWrite = nullptr;
    HANDLE m_stdoutRead = nullptr;
    std::thread m_reader;
    /* Lines to the server, written by m_writer so that no caller waits on
     * the pipe (the engine thread sends too). Under m_outMutex, which is
     * taken after m_mutex, never before. */
    std::mutex m_outMutex;
    std::condition_variable m_outWake;
    std::deque<std::string> m_out;
    bool m_outOpen = false;
    bool m_outClosing = false;
    std::thread m_writer;
    /* The ready server's protocol, 0 while none is: read without m_mutex. */
    std::atomic<int> m_readyProtocol{0};
    std::atomic<double> m_gpuFrameMs{0.0};
    std::atomic<std::uint64_t> m_shaders{0}; /* done << 32 | total */
    bool m_ready = false;
    bool m_exited = false;
    std::uint64_t m_generation = 0;

    std::vector<MotionTitle> m_titles;
    std::vector<MotionTitle> m_incoming;
    /* A "rows" block being read, and those read since takeRowUpdates(). */
    std::optional<MotionTitle> m_rowsBlock;
    std::vector<MotionTitle> m_rowUpdates;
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
