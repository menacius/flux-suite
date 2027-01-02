#pragma once

/* Plays what it is given on a sound device, and says what is being heard: the
 * clock of playing. Without a device it runs on the computer's clock.
 *
 * The device is reached through one of three engines: Windows' mixer, the
 * device by itself (WASAPI exclusive), or an ASIO driver. When the last two
 * cannot be had, Windows' default device plays, and state() says why. */

#include <QCoreApplication>
#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace flux::vision {

class AudioOut {
    Q_DECLARE_TR_FUNCTIONS(AudioOut)
public:
    enum class Engine { Shared, Exclusive, Asio };
    struct Choice {
        Engine engine = Engine::Shared;
        QString id;      /* an endpoint's, or "asio:<class id>"; empty: Windows' default */
        int channel = 0; /* ASIO: the output the left goes to; the right to the next */
        bool operator==(const Choice &) const = default;
    };
    struct State {
        bool open = false;
        QString problem;     /* why it is not the engine that was chosen */
        int buffer = 0;      /* samples */
        double latency = 0;  /* seconds from here to the ear, as the device says */
        QStringList outputs; /* ASIO: the driver's */
    };
    /* Interleaved stereo at 48 kHz, asked for a little ahead of its time. */
    using Pull = std::function<void(float *out, int frames)>;

    AudioOut();
    ~AudioOut();

    void start(Pull pull);
    void stop();
    /* Seconds of what was pulled since start() that have been heard. */
    double played() const;
    void setDevice(const Choice &choice);
    State state() const;
    /* Another state (the sound's thread). Once, before anything else. */
    void setTold(std::function<void()> told);
    /* The ASIO driver's own window. */
    void openPanel();
    void setVolume(float gain) { m_gain = gain; }

private:
    void mixer();
    void device();
    enum class End { Asked, Lost, Refused };
    End playWindows(const Choice &choice, const QString &problem);
    End playAsio(const Choice &choice, QString &problem);
    void opened(State state);
    /* What is heard now is sample `heard` of the stream, at `at`; what goes
     * in next is `written`. Fills all of out (stereo). */
    void take(float *out, std::uint32_t room, double written, double heard, double at);
    bool asked() const;
    friend struct AsioOut;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    Pull m_pull;
    std::mutex m_pullMutex; /* held while pulling: stop() waits for it */
    std::deque<float> m_ready;
    std::uint64_t m_session = 0;
    bool m_active = false, m_quit = false, m_reopen = false, m_open = false;
    Choice m_choice;
    State m_state;
    std::function<void()> m_told;
    bool m_panel = false;
    std::atomic<float> m_gain{1.0f};
    /* Of the device's stream, in samples: where this session began, how much
     * was heard at `m_heardAt`, and how much of it was given. */
    double m_began = -1, m_heard = 0, m_heardAt = 0;
    double m_given = 0;
    double m_wall = 0; /* without a device: when it began */
    double m_base = 0; /* seconds heard before the device was opened */
    void *m_event = nullptr;
    std::thread m_mixer, m_device;
};

} // namespace flux::vision
