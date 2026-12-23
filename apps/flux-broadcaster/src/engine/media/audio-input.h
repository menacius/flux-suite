#pragma once

/* Audio inputs and their timing.
 *
 * Every input delivers 48 kHz stereo float with the media clock time of its
 * first sample. The base class keeps the samples on that time line: the
 * mixer asks for "the samples from t to t + n", and gets silence where the
 * input had none. Device clocks drift from QPC; the buffer corrects slowly
 * by stretching or squeezing a packet by one sample (inaudible), and only
 * jumps when the error is large (a device stall or restart). */

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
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
    std::string id;         /* endpoint id; empty means the system default */
    std::string name;       /* the user's name for it (set_device_names), else deviceName */
    std::string deviceName; /* the system's */
};

/* The user's names for devices (cameras, audio endpoints, ASIO drivers), by
 * their id, so identical devices can be told apart; empty names are left
 * out. Any thread; the device lists use them. */
void set_device_names(std::map<std::string, std::string> names);
/* The user's name for the device with this id, or fallback. */
std::string device_name(const std::string &id, const std::string &fallback);
std::vector<AudioDevice> list_audio_devices(bool outputs);
/* The id of the system's default playback (outputs) or recording device. */
std::string default_audio_device(bool outputs);

class AudioInput {
public:
    virtual ~AudioInput() = default;

    /* Mixer thread: interleaved stereo samples for [start, start + frames /
     * kAudioRate), silence where there are none. */
    virtual void read(double start, std::uint32_t frames, float *out);

    /* "Capturing", "Waiting for device", an error... */
    virtual std::string status() const = 0;

    /* The sound itself has one channel (the same on both sides): one
     * microphone, one ASIO input, a mono file. For the meter. */
    virtual bool monoSound() const { return m_monoSound; }
    /* False while the source is known to make no sound (a file without it, a
     * stream none has come from yet): the mixer does not show it. */
    virtual bool hasSound() const { return m_hasSound; }
    void setHasSound(bool sound) { m_hasSound = sound; }
    void setMonoSound(bool mono) { m_monoSound = mono; }

    /* Wrappers (delayed, switchable) give their input's. */
    virtual AudioInputStats stats() const;
    /* Nothing is buffered. */
    bool empty() const;

protected:
    /* Capture thread: interleaved stereo, time of the first sample. */
    void push(const float *samples, std::uint32_t frames, double time);
    void pushSilence(std::uint32_t frames, double time);
    /* Drops everything buffered. Sound that was being heard does not stop on
     * a sample: its next moment fades out (a hard step is a thump). */
    void reset();
    /* Moves everything buffered by this many seconds (samples prepared ahead
     * for a start whose time was not known yet). */
    void shiftTime(double seconds);

private:
    void pushLocked(const float *samples, std::uint32_t frames, double time);
    void appendResized(const float *samples, std::uint32_t frames, std::uint32_t wanted);
    void readBuffered(double start, std::uint32_t frames, float *out); /* with m_mutex held */

    mutable std::mutex m_mutex;
    std::deque<float> m_buffer; /* interleaved */
    std::deque<float> m_tail;   /* fading out after reset(), mixed into the next reads */
    double m_readEnd = -1e300;  /* where the last read() ended */
    double m_frontTime = 0;     /* time of m_buffer.front() */
    bool m_haveTime = false;
    double m_error = 0;         /* smoothed: reported time - continuous time */
    AudioInputStats m_stats;
    std::atomic<bool> m_monoSound{false};
    std::atomic<bool> m_hasSound{true};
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
    bool m_stalled = false; /* capture thread: the last stream went quiet */
    void *m_stopEvent = nullptr;
    mutable std::mutex m_statusMutex;
    std::string m_status = "Starting";
};

/* What the application of a process plays (and its child processes), by
 * WASAPI process loopback (Windows 10 2004 and later). Reopened when the
 * process is gone and started again. */
class ProcessLoopbackInput final : public AudioInput {
public:
    explicit ProcessLoopbackInput(std::uint32_t processId);
    ~ProcessLoopbackInput() override;
    std::string status() const override;

private:
    void run();
    bool captureOnce();

    std::uint32_t m_processId;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
    void *m_stopEvent = nullptr;
    mutable std::mutex m_statusMutex;
    std::string m_status = "Starting";
};

/* Another input heard later by a delay that may change (a camera's own
 * audio, held back as long as its pictures).
 *
 * The delay asked for moves a little with every picture. Taken as it is, it
 * would skip or repeat a few samples many times a second, heard as a
 * hoarseness. So the sound holds its own delay while it is close enough
 * (kHold), and otherwise glides to the new one by playing a fraction of a
 * percent faster or slower. Only a large change (the camera has just opened,
 * the user moved the offset) jumps, with a short fade on both sides. */
class DelayedInput final : public AudioInput {
public:
    DelayedInput(std::shared_ptr<AudioInput> input, std::function<double()> delay)
        : m_input(std::move(input)), m_delay(std::move(delay))
    {
    }
    void read(double start, std::uint32_t frames, float *out) override;
    std::string status() const override { return m_input->status(); }
    bool monoSound() const override { return m_input->monoSound(); }
    bool hasSound() const override { return m_input->hasSound(); }
    AudioInputStats stats() const override { return m_input->stats(); }

private:
    static constexpr double kHold = 0.004;      /* seconds off that are left alone */
    static constexpr double kJump = 0.030;      /* beyond this it jumps */
    static constexpr double kFar = 0.010;       /* beyond this it glides faster */
    static constexpr double kGlide = 0.002;     /* speed change while gliding (3.5 cents) */
    static constexpr double kFastGlide = 0.005; /* and when far off */

    std::shared_ptr<AudioInput> m_input;
    std::function<double()> m_delay;
    /* Mixer thread only. Positions are in samples of the input's time. */
    double m_applied = 0;      /* the delay the sound has now, seconds */
    bool m_started = false;
    bool m_gliding = false;
    bool m_jumping = false;    /* the last block faded out: take the new delay */
    double m_next = 0;         /* where the next block goes on */
    double m_heldStart = 0;    /* position of m_held's first frame */
    std::vector<float> m_held; /* interleaved: read from the input, still needed */
};

/* An input that can be swapped for another while the mixer reads it (a
 * window's application, which may close and open again as another process). */
class SwitchableInput final : public AudioInput {
public:
    void set(std::shared_ptr<AudioInput> input)
    {
        std::lock_guard lock(m_inputMutex);
        m_input = std::move(input);
    }
    void read(double start, std::uint32_t frames, float *out) override
    {
        std::shared_ptr<AudioInput> input;
        {
            std::lock_guard lock(m_inputMutex);
            input = m_input;
        }
        if (input)
            input->read(start, frames, out);
        else
            std::fill(out, out + std::size_t(frames) * kAudioChannels, 0.0f);
    }
    std::string status() const override
    {
        std::lock_guard lock(m_inputMutex);
        return m_input ? m_input->status() : std::string("Waiting for the application");
    }
    bool monoSound() const override
    {
        std::lock_guard lock(m_inputMutex);
        return m_input && m_input->monoSound();
    }
    bool hasSound() const override
    {
        std::lock_guard lock(m_inputMutex);
        return !m_input || m_input->hasSound();
    }
    AudioInputStats stats() const override
    {
        std::lock_guard lock(m_inputMutex);
        return m_input ? m_input->stats() : AudioInputStats{};
    }

private:
    mutable std::mutex m_inputMutex;
    std::shared_ptr<AudioInput> m_input;
};

/* A level over time: the engine sets it at every frame, the mixer reads it
 * for the block it mixes, which is a little in the past. Between two frames
 * it moves in a straight line, so a cut takes one frame and never clicks. */
class LevelEnvelope {
public:
    /* Times go forwards; setting the same time again replaces the level. */
    void set(double time, float level);
    /* Before the first point: the first level; after the last: the last. */
    float at(double time) const;

private:
    struct Point {
        double time = 0;
        float level = 0;
    };
    mutable std::mutex m_mutex;
    std::array<Point, 128> m_points;
    std::size_t m_count = 0; /* points ever kept; the newest are at (m_count - 1) % size */
};

/* How much of a source is in the program (its sound goes to the outputs)
 * and in the preview (heard when monitoring the preview), 0 to 1: a
 * transition fades a source's sound along with its picture. */
struct AudioPresence {
    LevelEnvelope program;
    LevelEnvelope preview;
};

/* The recording endpoint in the same physical device as a camera, by the
 * device container id ("{...}"); "" when there is none. */
std::string audio_capture_for_container(const std::string &containerId);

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
