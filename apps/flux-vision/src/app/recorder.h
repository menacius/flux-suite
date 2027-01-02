#pragma once

/* A voice over: what a microphone hears, into a WAV file. */

#include <QString>

#include <atomic>
#include <thread>

namespace flux::vision {

class Recorder {
public:
    ~Recorder() { stop(); }
    /* device: an endpoint's id; empty: Windows' default microphone. */
    bool start(const QString &device, const QString &file);
    /* Seconds recorded; 0 when nothing was. */
    double stop();
    bool running() const { return m_thread.joinable(); }
    /* The level now, 0..1. */
    float level() const { return m_level.load(); }
    /* Seconds since start() until the first sample was heard. */
    double late() const { return m_late.load(); }
    bool failed() const { return m_failed.load(); }

private:
    void run(QString device, QString file);
    std::thread m_thread;
    std::atomic<bool> m_stop{false}, m_failed{false};
    std::atomic<float> m_level{0};
    std::atomic<double> m_late{0}, m_seconds{0};
};

} // namespace flux::vision
