#pragma once

/* Flux Motion's graphics, drawn by its renderer in a process of its own
 * (apps/flux-motion/Renderer/vision-frame-server.h). Started when it is first
 * needed; started again when it stops. Any thread. */

#include "../render/renderer.h"

#include <QJsonObject>

#include <condition_variable>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace flux::vision {

class MotionServer final : public TitlePictures {
public:
    /* store: the one with the Flux Motion editor's titles and templates;
     * otherwise the one that draws. adapter: the GPU ("high:low" in hex). */
    explicit MotionServer(bool store = false, QString adapter = {});
    ~MotionServer() override;

    /* The renderer: FLUX_VISION_MOTION_RENDERER, else the installed one. */
    static QString rendererPath();

    FramePtr picture(const TitleRequest &request) override;
    /* A picture asked for without waiting is there (another thread). */
    void setArrived(std::function<void()> arrived);

    /* Flux Motion's renderer was started and has not answered yet. */
    bool starting()
    {
        std::lock_guard lock(m_mutex);
        return m_running && !m_ready;
    }

    /* Waits for the answer: {"ok":false,"error":...} when there is none. */
    QJsonObject ask(QJsonObject request);
    /* Fills in a Title item from its file. */
    bool describe(MediaItem &item, QString *error = nullptr);
    /* The sound of a graphic that is there for `until` seconds, as a WAV file
     * at `out`; false when it has none. */
    bool sound(const QString &path, double until, const QString &out);

private:
    struct Memory;
    struct Slot {
        QJsonObject asked;        /* what the last picture shows */
        QString stamp;
        FramePtr latest;
        std::shared_ptr<std::promise<void>> busy;
        std::shared_ptr<Memory> memory;
        std::map<QString, std::pair<std::uint64_t, std::shared_ptr<Memory>>> inputs;
        std::uint64_t used = 0;
        bool failed = false;
    };
    using Done = std::function<void(const QJsonObject &)>;
    bool start();
    void stop();
    void read(void *pipe);
    void post(QJsonObject request, Done done);
    void submit(const std::shared_ptr<Slot> &slot, QJsonObject request, bool tell = true);

    const bool m_store;
    const QString m_adapter;
    std::mutex m_startMutex; /* one starts it; the process and pipes */
    std::mutex m_mutex;      /* what follows */
    std::condition_variable m_changed;
    std::map<qint64, Done> m_waiting;
    std::map<QString, std::shared_ptr<Slot>> m_slots;
    std::function<void()> m_arrived;
    std::mutex m_writeMutex;
    std::thread m_reader;
    void *m_process = nullptr, *m_job = nullptr, *m_stdin = nullptr;
    bool m_running = false, m_ready = false;
    int m_failures = 0;
    qint64 m_next = 0;
    std::uint64_t m_clock = 0;
};

/* The sounds of the graphics of a project, as files made when first asked for. */
class TitleSounds {
public:
    TitleSounds(std::shared_ptr<MotionServer> server, QString folder);
    ~TitleSounds();
    /* Empty when it has none, or (not exact) is not made yet. */
    QString path(const MediaItem &item, double until, bool exact);

private:
    struct State;
    std::shared_ptr<State> m_state;
};

} // namespace flux::vision
