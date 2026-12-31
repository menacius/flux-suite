#pragma once

/* Plays what it is given on a sound device, and says what is being heard: the
 * clock of playing. Without a device it runs on the computer's clock. */

#include <QString>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace flux::vision {

class AudioOut {
public:
    /* Interleaved stereo at 48 kHz, asked for a little ahead of its time. */
    using Pull = std::function<void(float *out, int frames)>;

    AudioOut();
    ~AudioOut();

    void start(Pull pull);
    void stop();
    /* Seconds of what was pulled since start() that have been heard. */
    double played() const;
    /* An endpoint's id; empty: Windows' default. */
    void setDevice(const QString &id);
    void setVolume(float gain) { m_gain = gain; }

private:
    void mixer();
    void device();
    bool playOnce();

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    Pull m_pull;
    std::mutex m_pullMutex; /* held while pulling: stop() waits for it */
    std::deque<float> m_ready;
    std::uint64_t m_session = 0;
    bool m_active = false, m_quit = false, m_reopen = false, m_open = false;
    QString m_id;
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
