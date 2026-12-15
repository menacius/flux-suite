#pragma once

/* The audio mixer: sums the inputs into one 48 kHz stereo master, block by
 * block (kAudioBlock samples) on a fixed grid of the media clock, a little
 * behind real time so every input's samples have arrived. Listeners (the
 * AAC encoders) receive each master block with its media clock time. */

#include "audio-input.h"

#include <array>
#include <functional>
#include <map>

namespace flux::broadcaster::media {

struct AudioChannel {
    std::string id;
    std::shared_ptr<AudioInput> input;
    float gain = 1.0f; /* linear */
    bool muted = false;
};

struct AudioLevels {
    std::array<float, 2> peak{}; /* linear, after gain and mute, max since the last read */
};

class AudioMixer {
public:
    /* Interleaved stereo, kAudioBlock frames, media time of the first sample. */
    using BlockCallback = std::function<void(const float *samples, std::uint32_t frames, double time)>;

    /* How far behind real time blocks are mixed. */
    static constexpr double kLatencySeconds = 0.06;

    AudioMixer();
    ~AudioMixer();

    AudioMixer(const AudioMixer &) = delete;
    AudioMixer &operator=(const AudioMixer &) = delete;

    void setChannels(std::vector<AudioChannel> channels);
    void setGain(const std::string &id, float gain);
    void setMuted(const std::string &id, bool muted);

    int addListener(BlockCallback callback);
    void removeListener(int id);

    /* Peaks since the previous call, per channel id, and the master. */
    std::map<std::string, AudioLevels> takeLevels();
    AudioLevels takeMasterLevels();

private:
    void run();
    void mixBlock(double time);

    std::mutex m_mutex;
    std::vector<AudioChannel> m_channels;
    std::map<int, BlockCallback> m_listeners;
    int m_nextListener = 1;
    std::map<std::string, AudioLevels> m_levels;
    AudioLevels m_master;

    std::vector<float> m_mix;
    std::vector<float> m_scratch;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
};

} // namespace flux::broadcaster::media
