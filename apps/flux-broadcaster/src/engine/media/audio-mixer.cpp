#include "audio-mixer.h"

#include "media-clock.h"

#include <windows.h>

#include <avrt.h>

#include <algorithm>
#include <cmath>

namespace flux::broadcaster::media {

AudioMixer::AudioMixer()
{
    m_mix.resize(std::size_t(kAudioBlock) * kAudioChannels);
    m_scratch.resize(m_mix.size());
    m_thread = std::thread([this] { run(); });
}

AudioMixer::~AudioMixer()
{
    m_stopping = true;
    if (m_thread.joinable())
        m_thread.join();
}

void AudioMixer::setChannels(std::vector<AudioChannel> channels)
{
    std::lock_guard lock(m_mutex);
    m_channels = std::move(channels);
    std::map<std::string, AudioLevels> levels;
    for (const AudioChannel &channel : m_channels)
        levels[channel.id] = {};
    m_levels = std::move(levels);
}

void AudioMixer::setGain(const std::string &id, float gain)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.gain = gain;
}

void AudioMixer::setMuted(const std::string &id, bool muted)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.muted = muted;
}

int AudioMixer::addListener(BlockCallback callback)
{
    std::lock_guard lock(m_mutex);
    const int id = m_nextListener++;
    m_listeners[id] = std::move(callback);
    return id;
}

void AudioMixer::removeListener(int id)
{
    /* Under the mutex: once this returns, the callback is not running and
     * will not run again. */
    std::lock_guard lock(m_mutex);
    m_listeners.erase(id);
}

std::map<std::string, AudioLevels> AudioMixer::takeLevels()
{
    std::lock_guard lock(m_mutex);
    std::map<std::string, AudioLevels> levels = m_levels;
    for (auto &[id, level] : m_levels)
        level = {};
    return levels;
}

AudioLevels AudioMixer::takeMasterLevels()
{
    std::lock_guard lock(m_mutex);
    const AudioLevels levels = m_master;
    m_master = {};
    return levels;
}

void AudioMixer::mixBlock(double time)
{
    std::fill(m_mix.begin(), m_mix.end(), 0.0f);
    std::lock_guard lock(m_mutex);
    for (const AudioChannel &channel : m_channels) {
        /* Muted inputs are still read, so their buffers stay current. */
        channel.input->read(time, kAudioBlock, m_scratch.data());
        const float gain = channel.muted ? 0.0f : channel.gain;
        AudioLevels &levels = m_levels[channel.id];
        for (std::size_t i = 0; i < m_mix.size(); ++i) {
            const float value = m_scratch[i] * gain;
            m_mix[i] += value;
            float &peak = levels.peak[i & 1];
            peak = std::max(peak, std::abs(value));
        }
    }
    for (std::size_t i = 0; i < m_mix.size(); ++i) {
        float &peak = m_master.peak[i & 1];
        peak = std::max(peak, std::abs(m_mix[i]));
    }
    for (auto &[id, listener] : m_listeners)
        listener(m_mix.data(), kAudioBlock, time);
}

void AudioMixer::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster audio mixer");
    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

    constexpr double kBlockSeconds = double(kAudioBlock) / kAudioRate;
    /* The grid: block n starts at origin + n blocks. Integer block counts
     * keep timestamps exact over hours. */
    const double origin = std::floor(now_seconds());
    std::int64_t block = std::int64_t((now_seconds() - kLatencySeconds - origin) / kBlockSeconds);

    while (!m_stopping) {
        const double start = origin + double(block) * kBlockSeconds;
        const double due = start + kBlockSeconds + kLatencySeconds;
        const double now = now_seconds();
        if (now < due) {
            if (timer) {
                LARGE_INTEGER wait;
                wait.QuadPart = -std::max<LONGLONG>(1, LONGLONG((due - now) * 1e7));
                SetWaitableTimerEx(timer, &wait, 0, nullptr, nullptr, nullptr, 0);
                WaitForSingleObject(timer, 100);
            } else {
                Sleep(1);
            }
            continue;
        }
        if (now - due > 1.0) {
            /* The thread was starved for over a second: skip ahead. */
            block = std::int64_t((now - kLatencySeconds - origin) / kBlockSeconds) - 1;
            continue;
        }
        mixBlock(start);
        ++block;
    }

    if (timer)
        CloseHandle(timer);
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
}

} // namespace flux::broadcaster::media
