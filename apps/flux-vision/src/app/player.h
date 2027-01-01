#pragma once

/* What the monitors show and the speakers play. The interface tells it the
 * project and where it is; a thread of its own draws, another mixes. The
 * sound is the clock of playing: a picture that is late is left out.
 *
 * The pictures go into rings of textures on the interface's own device, which
 * samples them as they are. */

#include "audio-out.h"

#include "core/audio/audio-mix.h"
#include "core/render/renderer.h"

#include <QImage>
#include <QObject>

#include <array>
#include <deque>
#include <functional>

namespace flux::vision {

class Player : public QObject {
    Q_OBJECT
public:
    enum Monitor { Program, Source, Cameras, MonitorCount };
    static constexpr int kSlots = 4;

    Player(std::shared_ptr<broadcaster::engine::D3D12Context> context, std::shared_ptr<AudioCache> sounds,
           std::shared_ptr<TitlePictures> titles, AudioMix::TitleSound titleSound);
    ~Player() override;

    broadcaster::engine::D3D12Context &context() { return *m_context; }

    /* ---- the interface's thread ---- */

    void setProject(const Project &project);
    /* What the source monitor and the cameras' grid show; empty: nothing. */
    void setSource(const QString &media);
    void setCameras(const QString &media);
    /* The size of a monitor's pictures, in pixels. */
    void setSize(Monitor monitor, int width, int height);

    void seek(Monitor monitor, double seconds);
    /* The cameras' grid: which time of its media. */
    void seekCameras(double seconds);
    /* From where it is, up to `end` (then stops, or goes on from `begin`). */
    void play(Monitor monitor, double speed, double begin, double end, bool loop);
    void pause();
    bool playing() const { return m_playing; }
    Monitor playingMonitor() const { return m_playingMonitor; }
    double speed() const { return m_speed; }
    double position(Monitor monitor) const;
    int dropped() const { return m_dropped; }
    /* Milliseconds a picture takes while it plays, evened out; 0: nothing played. */
    double drawTime() const { return m_drawTime; }
    /* Pictures drawn since it started: still while nothing changes. */
    int drawn() const { return m_drawn; }
    /* What the cameras' grid follows while the program plays: seconds of its
     * media from seconds of the sequence. */
    void setCamerasClock(double offset, double rate);

    /* A bit of sound at a place, as the playhead is dragged. */
    void blip(Monitor monitor, double seconds);
    AudioOut &speakers() { return m_out; }
    /* The peaks being heard: each track's, and the whole's (0). */
    std::map<qint64, AudioMix::Peak> peaks();

    /* A picture drawn when there is time. done: on the drawing thread. */
    void still(Shot shot, std::function<void(QImage)> done, bool soon = false);
    void clearStills();
    /* While somebody looks (scopes): the program's pictures as they are shown,
     * small, a few times a second. look: on the drawing thread. */
    void setLook(std::function<void(QImage)> look);
    /* The small copies of files that have one, in the monitors. */
    void setProxies(bool on);
    QStringList problems() const;
    /* Whether it is drawing something it had to wait for. */
    bool busy() const { return m_busy; }
    /* Stills not drawn yet. */
    int waiting() const
    {
        std::lock_guard lock(m_mutex);
        return int(m_jobs.size());
    }
    /* Draws the monitors again (a graphic came, a file changed). */
    void refresh();

    /* ---- the interface's drawing thread ---- */

    struct Picture {
        ID3D12Resource *texture = nullptr;
        int slot = -1;
        std::uint64_t fence = 0;
        std::uint64_t generation = 0; /* of the ring */
        int width = 0, height = 0;
    };
    /* The newest one, held until endReads(). */
    Picture acquire(Monitor monitor);
    std::array<broadcaster::engine::ComPtr<ID3D12Resource>, kSlots> textures(Monitor monitor, std::uint64_t *generation);
    void endReads(Monitor monitor, ID3D12CommandQueue *queue);

signals:
    /* Playing came to its end by itself. */
    void ended();
    void shown(int monitor);

private:
    struct View {
        bool on = false, dirty = false;
        QString id;
        double seconds = 0;
        int width = 960, height = 540;
    };
    struct Ring {
        int width = 0, height = 0;
        std::array<broadcaster::engine::ComPtr<ID3D12Resource>, kSlots> textures;
        std::array<std::uint64_t, kSlots> read{};
        std::array<bool, kSlots> held{};
        std::uint64_t fence = 0, generation = 0;
        int latest = -1;
    };
    struct Job {
        Shot shot;
        std::function<void(QImage)> done;
    };
    void run();
    bool shotOf(Monitor monitor, double seconds, bool exact, Shot &shot);
    void drawTo(Monitor monitor, const Shot &shot);
    void pull(float *out, int frames);
    double positionLocked() const;

    std::shared_ptr<broadcaster::engine::D3D12Context> m_context;
    std::unique_ptr<Renderer> m_renderer;
    broadcaster::engine::ComPtr<ID3D12Fence> m_readFence;
    std::uint64_t m_readValue = 0;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    Project m_project;
    std::array<View, MonitorCount> m_views;
    std::array<Ring, MonitorCount> m_rings;
    std::deque<Job> m_jobs;
    QStringList m_problems;
    double m_lastSeek = 0, m_lastLook = 0;
    std::function<void(QImage)> m_look;
    bool m_proxies = false;
    bool m_quit = false;
    bool m_camerasFollow = false;
    double m_camerasOffset = 0, m_camerasRate = 1;

    /* Playing. */
    std::atomic<bool> m_playing{false}, m_busy{false};
    std::atomic<int> m_dropped{0}, m_drawn{0};
    std::atomic<double> m_drawTime{0};
    Monitor m_playingMonitor = Program;
    double m_speed = 1, m_from = 0, m_begin = 0, m_end = 0;
    bool m_loop = false;

    /* The mixer's thread. */
    AudioMix m_mix;
    std::mutex m_soundMutex;
    Project m_soundProject;
    double m_cursor = 0; /* samples */
    double m_pulled = 0; /* seconds, since playing began */
    std::vector<float> m_scratch;
    std::deque<std::pair<double, std::map<qint64, AudioMix::Peak>>> m_peaks;
    int m_blip = 0; /* samples left of it */

    AudioOut m_out;
    std::thread m_thread;
};

} // namespace flux::vision
