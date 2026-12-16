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
};

struct MotionCueStatus {
    bool active = false;
    bool ending = false;
    bool pending = false;
    double remaining = 0;
};

class MotionLink {
public:
    struct Attachment {
        std::uint32_t width = 0, height = 0;
        HANDLE textures[3] = {}; /* ours, duplicated from the server */
        HANDLE readyFence = nullptr;
    };
    struct Listener {
        std::function<void(const Attachment &)> attached; /* handles: the listener closes them */
        std::function<void(const std::string &)> failed;
        std::function<void(const MotionCueStatus &)> status;
        /* Serial of the first frame in a new cue state: 0 off, 1 on air,
         * 2 outro. */
        std::function<void(std::uint64_t, int)> cueFrame;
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
    void cue(const std::string &key, int row = -1);

    /* The engine's tick grid {origin in QPC nanoseconds, fps}: the server
     * ticks 0.5 ms after every engine tick, so a cue sent before a tick is
     * in that tick's frame. Sent to a running server too. */
    void setGrid(std::pair<std::int64_t, std::uint32_t> grid);
    void uncue(const std::string &key);

    /* Where the renderer is: FLUX_BROADCASTER_MOTION_RENDERER, else the
     * Flux Suite install. Empty when not found. */
    static std::wstring rendererPath();

private:
    bool ensureRunning(std::string *error);
    void send(const std::string &line);
    void readLoop();
    void handleLine(const std::string &line);
    void stopProcess();
    HANDLE duplicateFromServer(std::uint64_t value) const;

    LUID m_adapter;
    std::uint32_t m_fps;
    std::int64_t m_gridOrigin = 0;

    std::mutex m_startMutex;
    std::mutex m_mutex;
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

    std::map<std::string, Listener> m_listeners;
};

} // namespace flux::broadcaster::engine
