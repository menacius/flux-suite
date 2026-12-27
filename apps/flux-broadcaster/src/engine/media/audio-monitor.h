#pragma once

/* Audio monitoring: plays the mixer's monitor mix (the channels set to
 * "monitor only" or "monitor and output") on a playback device, the way
 * OBS monitors sources. WASAPI shared mode, 48 kHz stereo float converted
 * by Windows to the device format.
 *
 * The mixer hands over a block every 21 ms on the media clock; the device
 * plays on its own clock. A small buffer between them absorbs the jitter:
 * playback starts once it holds kStartSeconds, and when it grows past
 * kMaxSeconds (the device runs slower than the media clock) it drops back to
 * kStartSeconds. Underruns play silence. The device is reopened when it
 * disappears. */

#include "audio-input.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace flux::broadcaster::media {

class AudioMonitor {
public:
    static constexpr double kStartSeconds = 0.04;
    static constexpr double kMaxSeconds = 0.15;

    /* deviceId: a playback endpoint id; empty for the system default. */
    explicit AudioMonitor(std::string deviceId);
    ~AudioMonitor();

    AudioMonitor(const AudioMonitor &) = delete;
    AudioMonitor &operator=(const AudioMonitor &) = delete;

    const std::string &deviceId() const { return m_deviceId; }

    /* Mixer thread: interleaved stereo. */
    void push(const float *samples, std::uint32_t frames);

    /* "Monitoring", "Device not found"... */
    std::string status() const;

private:
    void run();
    bool playOnce();

    std::string m_deviceId;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
    void *m_stopEvent = nullptr;

    std::mutex m_mutex;
    std::deque<float> m_buffer; /* interleaved */
    bool m_started = false;     /* the buffer filled up to kStartSeconds */

    mutable std::mutex m_statusMutex;
    std::string m_status = "Starting";
};

} // namespace flux::broadcaster::media
