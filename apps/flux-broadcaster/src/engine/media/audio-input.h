#pragma once

/* Audio inputs and their timing.
 *
 * Every input delivers 48 kHz stereo float with the media clock time of its
 * first sample. The base class keeps the samples on that time line: the
 * mixer asks for "the samples from t to t + n", and gets silence where the
 * input had none. Device clocks drift from QPC; the buffer corrects slowly
 * by adding or dropping a single sample at a time (inaudible), and only
 * jumps when the error is large (a device stall or restart). */

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::media {

inline constexpr std::uint32_t kAudioRate = 48000;
inline constexpr std::uint32_t kAudioChannels = 2;
inline constexpr std::uint32_t kAudioBlock = 1024; /* samples per mixer block = one AAC frame */

enum class AudioInputKind { OutputCapture, InputCapture, Tone };

/* How the input's timing behaved: drift corrections and jumps. */
struct AudioInputStats {
    std::uint64_t frames = 0;       /* samples received (per channel) */
    std::uint64_t inserted = 0;     /* samples added for drift */
    std::uint64_t removed = 0;      /* samples dropped for drift */
    std::uint64_t resyncs = 0;      /* jumps after a large error */
    double maxError = 0;            /* largest |error| seen, seconds */
    double firstTime = 0, lastTime = 0;
};

const char *audio_input_kind_id(AudioInputKind kind);
bool audio_input_kind_from_id(const std::string &id, AudioInputKind &kind);

struct AudioDevice {
    std::string id; /* endpoint id; empty means the system default */
    std::string name;
};
std::vector<AudioDevice> list_audio_devices(bool outputs);

class AudioInput {
public:
    virtual ~AudioInput() = default;

    /* Mixer thread: interleaved stereo samples for [start, start + frames /
     * kAudioRate), silence where there are none. */
    virtual void read(double start, std::uint32_t frames, float *out);

    /* "Capturing", "Waiting for device", an error... */
    virtual std::string status() const = 0;

    AudioInputStats stats() const;

protected:
    /* Capture thread: interleaved stereo, time of the first sample. */
    void push(const float *samples, std::uint32_t frames, double time);
    void pushSilence(std::uint32_t frames, double time);
    void reset();

private:
    void pushLocked(const float *samples, std::uint32_t frames, double time);

    mutable std::mutex m_mutex;
    std::deque<float> m_buffer; /* interleaved */
    double m_frontTime = 0;     /* time of m_buffer.front() */
    bool m_haveTime = false;
    double m_error = 0;         /* smoothed: reported time - continuous time */
    AudioInputStats m_stats;
};

/* WASAPI shared mode: a capture endpoint, or a render endpoint in loopback
 * (what the computer plays). The device is reopened when it disappears. */
class WasapiInput final : public AudioInput {
public:
    WasapiInput(AudioInputKind kind, std::string deviceId);
    ~WasapiInput() override;
    std::string status() const override;

private:
    void run();
    bool captureOnce();

    AudioInputKind m_kind;
    std::string m_deviceId;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
    void *m_stopEvent = nullptr;
    mutable std::mutex m_statusMutex;
    std::string m_status = "Starting";
};

/* Test tone: a 1 kHz beep for the first 100 ms of every second of the
 * media clock, in step with the test pattern's sync flash. */
class ToneInput final : public AudioInput {
public:
    ToneInput();
    ~ToneInput() override;
    std::string status() const override { return "Test tone"; }

private:
    void run();
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
};

} // namespace flux::broadcaster::media
