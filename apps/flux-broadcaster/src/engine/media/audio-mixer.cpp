#include "audio-mixer.h"

#include <cstdio>

#include "media-clock.h"
#include "vst3-host.h"

#include <windows.h>

#include <avrt.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace flux::broadcaster::media {

AudioMixer::AudioMixer()
{
    m_mix.resize(std::size_t(kAudioBlock) * kAudioChannels);
    m_scratch.resize(m_mix.size());
    m_fadeScratch.resize(m_mix.size());
    m_silence.resize(m_mix.size());
    for (auto &mix : m_monitorMix)
        mix.resize(m_mix.size());
    for (auto &track : m_trackMix)
        track.resize(m_mix.size());
    m_thread = std::thread([this] { run(); });
}

AudioMixer::~AudioMixer()
{
    m_stopping = true;
    if (m_thread.joinable())
        m_thread.join();
}

namespace {

/* Replaced filters fade out over this many samples (20 ms). */
constexpr std::uint32_t kFilterFade = kAudioRate / 50;

/* Starts the fade from the filters a channel had to the ones it gets. */
void change_filters(AudioChannel &channel, std::shared_ptr<AudioFilterChain> filters)
{
    if (channel.filters == filters)
        return;
    channel.fadeFrom = std::move(channel.filters);
    channel.fadeLeft = kFilterFade;
    channel.filters = std::move(filters);
}

/* A block is mixed in steps of this many samples: within one, the level a
 * source has in the program and preview moves in a straight line. */
constexpr std::uint32_t kLevelStep = 64;
constexpr std::uint32_t kLevelSteps = kAudioBlock / kLevelStep;
static_assert(kLevelSteps * kLevelStep == kAudioBlock);

} // namespace

std::array<float, kAudioChannels> pan_gains(float pan)
{
    constexpr float kHalfPi = 1.57079633f;
    const auto side = [](float away) { return away >= 1.0f ? 0.0f : away <= 0.0f ? 1.0f : std::cos(away * kHalfPi); };
    return {side(pan), side(-pan)};
}

void AudioMixer::setChannels(std::vector<AudioChannel> channels)
{
    /* The channels replaced are let go after the lock: the last hold on an
     * input stops its capture thread, which must not keep the mixer waiting. */
    std::vector<AudioChannel> replaced;
    std::lock_guard lock(m_mutex);
    /* A channel that stays keeps its fade and gain; new filters fade in. */
    for (AudioChannel &channel : channels) {
        const auto old = std::find_if(m_channels.begin(), m_channels.end(), [&](const AudioChannel &c) {
            return c.id == channel.id && c.input == channel.input;
        });
        if (old == m_channels.end())
            continue;
        channel.appliedGain = old->appliedGain;
        channel.appliedMono = old->appliedMono;
        std::shared_ptr<AudioFilterChain> filters = std::move(channel.filters);
        channel.filters = old->filters;
        channel.fadeFrom = old->fadeFrom;
        channel.fadeLeft = old->fadeLeft;
        change_filters(channel, std::move(filters));
    }
    replaced.swap(m_channels);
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

void AudioMixer::setMono(const std::string &id, bool mono)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.mono = mono;
}

void AudioMixer::setPan(const std::string &id, float pan)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.pan = std::clamp(pan, -1.0f, 1.0f);
}

void AudioMixer::setMonitorMode(const std::string &id, MonitorMode mode)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.monitor = mode;
}

void AudioMixer::setMonitors(std::array<std::shared_ptr<AudioMonitor>, kMonitorBuses> monitors)
{
    /* An old monitor may close its device here: not under the mutex. */
    {
        std::lock_guard lock(m_mutex);
        m_monitors.swap(monitors);
    }
}

void AudioMixer::setMasterGain(float gain)
{
    std::lock_guard lock(m_mutex);
    m_masterGain = std::max(0.0f, gain);
}

void AudioMixer::setMonitorMaster(bool on)
{
    std::lock_guard lock(m_mutex);
    m_monitorMaster = on;
}

void AudioMixer::setMonitorPreview(bool on)
{
    std::lock_guard lock(m_mutex);
    m_monitorPreview = on;
}

void AudioMixer::setFilters(const std::string &id, std::shared_ptr<AudioFilterChain> filters)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            change_filters(channel, filters);
}

void AudioMixer::setOffset(const std::string &id, double seconds)
{
    std::lock_guard lock(m_mutex);
    for (AudioChannel &channel : m_channels)
        if (channel.id == id)
            channel.offset = seconds;
}

Loudness AudioMixer::loudness(int track)
{
    std::lock_guard lock(m_mutex);
    return track >= 0 && track < kAudioTracks ? m_trackLoudness[std::size_t(track)].value() : m_loudness.value();
}

void AudioMixer::resetLoudness(int track)
{
    std::lock_guard lock(m_mutex);
    if (track >= 0 && track < kAudioTracks) {
        m_trackLoudness[std::size_t(track)].resetIntegrated();
        return;
    }
    m_loudness.resetIntegrated();
    for (LoudnessMeter &meter : m_trackLoudness)
        meter.resetIntegrated();
}

int AudioMixer::addListener(BlockCallback callback, int track)
{
    std::lock_guard lock(m_mutex);
    const int id = m_nextListener++;
    m_listeners[id] = Listener{std::clamp(track, 0, kAudioTracks - 1), std::move(callback)};
    return id;
}

void AudioMixer::removeListener(int id)
{
    /* Under the mutex: once this returns, the callback is not running and
     * will not run again. */
    std::lock_guard lock(m_mutex);
    m_listeners.erase(id);
}

int AudioMixer::addTap(AudioTapSpec spec, BlockCallback callback)
{
    std::lock_guard lock(m_mutex);
    const int id = m_nextListener++;
    m_taps[id] = Tap{std::move(spec), std::move(callback), std::vector<float>(std::size_t(kAudioBlock) * kAudioChannels)};
    return id;
}

void AudioMixer::setTap(int id, AudioTapSpec spec)
{
    std::lock_guard lock(m_mutex);
    if (const auto found = m_taps.find(id); found != m_taps.end())
        found->second.spec = std::move(spec);
}

void AudioMixer::removeTap(int id)
{
    std::lock_guard lock(m_mutex);
    m_taps.erase(id);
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

/* Channels that are listened to go before those that listen. In a circle
 * (two listening to each other) one hears the other a block late. */
void AudioMixer::orderChannels()
{
    const std::size_t count = m_channels.size();
    m_listensTo.resize(count);
    std::set<std::string> wanted;
    for (std::size_t i = 0; i < count; ++i) {
        m_listensTo[i].clear();
        if (m_channels[i].filters)
            m_channels[i].filters->sidechains(m_listensTo[i]);
        for (const std::uint64_t source : m_listensTo[i])
            wanted.insert(std::to_string(source));
    }
    std::erase_if(m_keys, [&](const auto &key) { return !wanted.count(key.first); });
    for (const AudioChannel &channel : m_channels)
        if (wanted.count(channel.id) && !m_keys.count(channel.id))
            m_keys[channel.id].assign(m_mix.size(), 0.0f);
    m_order.clear();
    if (wanted.empty()) {
        for (std::size_t i = 0; i < count; ++i)
            m_order.push_back(i);
        return;
    }
    std::vector<bool> placed(count, false);
    std::set<std::string> done;
    const auto place = [&](std::size_t i) {
        placed[i] = true;
        done.insert(m_channels[i].id);
        m_order.push_back(i);
    };
    for (bool moved = true; moved;) {
        moved = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (placed[i])
                continue;
            const bool ready = std::all_of(m_listensTo[i].begin(), m_listensTo[i].end(), [&](std::uint64_t source) {
                const std::string id = std::to_string(source);
                return done.count(id) || !m_keys.count(id) || id == m_channels[i].id;
            });
            if (ready) {
                place(i);
                moved = true;
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i)
        if (!placed[i])
            place(i);
}

void AudioMixer::mixBlock(double time)
{
    std::fill(m_mix.begin(), m_mix.end(), 0.0f);
    for (auto &mix : m_monitorMix)
        std::fill(mix.begin(), mix.end(), 0.0f);
    for (auto &track : m_trackMix)
        std::fill(track.begin(), track.end(), 0.0f);
    std::lock_guard lock(m_mutex);
    std::array<bool, kMonitorBuses> monitored{};
    for (auto &[id, tap] : m_taps)
        std::fill(tap.mix.begin(), tap.mix.end(), 0.0f);
    vst3_next_block();
    orderChannels();
    const AudioKeys keys = [this](std::uint64_t source) -> const float * {
        const auto found = m_keys.find(std::to_string(source));
        return found == m_keys.end() ? m_silence.data() : found->second.data();
    };
    for (const std::size_t next : m_order) {
        AudioChannel &channel = m_channels[next];
        /* Muted and inactive inputs are still read, so their buffers stay
         * current; the filters run too, so they never start from stale state. */
        channel.input->read(time - channel.offset, kAudioBlock, m_scratch.data());
        const float mono = channel.mono ? 1.0f : 0.0f;
        const float monoFrom = channel.appliedMono < 0.0f ? mono : channel.appliedMono;
        channel.appliedMono = mono;
        if (channel.fadeLeft > 0) {
            /* Filters replaced (one added, removed, turned off or moved):
             * the old chain's sound fades into the new one's. */
            std::copy(m_scratch.begin(), m_scratch.end(), m_fadeScratch.begin());
            if (channel.fadeFrom)
                channel.fadeFrom->process(m_fadeScratch.data(), kAudioBlock, keys);
        }
        if (channel.filters)
            channel.filters->process(m_scratch.data(), kAudioBlock, keys);
        if (channel.fadeLeft > 0) {
            for (std::uint32_t f = 0; f < kAudioBlock; ++f) {
                const std::uint32_t left = channel.fadeLeft > f ? channel.fadeLeft - f : 0;
                const float old = float(left) / float(kFilterFade);
                for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
                    const std::size_t i = std::size_t(f) * kAudioChannels + c;
                    m_scratch[i] += (m_fadeScratch[i] - m_scratch[i]) * old;
                }
            }
            channel.fadeLeft = channel.fadeLeft > kAudioBlock ? channel.fadeLeft - kAudioBlock : 0;
            if (channel.fadeLeft == 0)
                channel.fadeFrom.reset();
        }
        /* What a sidechain hears of it: after its filters, before the fader;
         * nothing while it is muted or off the program. */
        if (const auto key = m_keys.find(channel.id); key != m_keys.end()) {
            const float heard = channel.muted ? 0.0f : channel.presence ? channel.presence->program.at(time) : 1.0f;
            for (std::size_t i = 0; i < m_scratch.size(); ++i)
                key->second[i] = m_scratch[i] * heard;
        }
        /* The fader, pan and mute move across the block, not in one step.
         * A mono channel is mixed down after all of it: the sides never
         * differ, and pan weighs how much each side of the input counts. */
        std::array<float, kAudioChannels> target = pan_gains(channel.pan);
        for (float &side : target)
            side *= channel.muted ? 0.0f : channel.gain;
        const std::array<float, kAudioChannels> from = channel.appliedGain[0] < 0.0f ? target : channel.appliedGain;
        channel.appliedGain = target;
        AudioLevels &levels = m_levels[channel.id];
        for (std::uint32_t f = 0; f < kAudioBlock; ++f) {
            const float along = float(f + 1) / float(kAudioBlock);
            float *frame = m_scratch.data() + std::size_t(f) * kAudioChannels;
            for (std::uint32_t c = 0; c < kAudioChannels; ++c)
                frame[c] *= from[c] + (target[c] - from[c]) * along;
            const float share = monoFrom + (mono - monoFrom) * along;
            if (share > 0.0f) {
                const float mean = (frame[0] + frame[1]) * 0.5f;
                frame[0] += (mean - frame[0]) * share;
                frame[1] += (mean - frame[1]) * share;
            }
            for (std::uint32_t c = 0; c < kAudioChannels; ++c)
                levels.peak[c] = std::max(levels.peak[c], std::abs(frame[c]));
        }

        /* After the fader and mute, as OBS monitors. With the master
         * monitored every channel of the program is heard (those of the
         * outputs and the "monitor only" ones); monitoring the preview adds
         * the preview scene's. Never one that would feed the monitoring
         * device back into itself. */
        const bool outputs = channel.monitor != MonitorMode::MonitorOnly;

        /* How much of it is in the program and preview, at the block's own
         * time: a transition's fade is in step with its picture. */
        std::array<float, kLevelSteps + 1> toOutput, program, preview;
        float anyOutput = 0.0f;
        for (std::uint32_t s = 0; s <= kLevelSteps; ++s) {
            const double at = time + double(s * kLevelStep) / kAudioRate;
            program[s] = channel.presence ? channel.presence->program.at(at) : 1.0f;
            preview[s] = m_monitorPreview && channel.presence ? channel.presence->preview.at(at) : 0.0f;
            toOutput[s] = outputs ? program[s] : 0.0f;
            anyOutput = std::max(anyOutput, toOutput[s]);
        }
        const auto addTo = [&](std::vector<float> &mix, const std::array<float, kLevelSteps + 1> &level) {
            for (std::uint32_t s = 0; s < kLevelSteps; ++s) {
                const float step = (level[s + 1] - level[s]) / float(kLevelStep);
                for (std::uint32_t f = 0; f < kLevelStep; ++f) {
                    const std::size_t i = (std::size_t(s) * kLevelStep + f) * kAudioChannels;
                    const float gain = level[s] + step * float(f);
                    mix[i] += m_scratch[i] * gain;
                    mix[i + 1] += m_scratch[i + 1] * gain;
                }
            }
        };
        if (anyOutput > 0.0f) {
            addTo(m_mix, toOutput);
            for (int t = 0; t < kAudioTracks; ++t)
                if (channel.tracks & (1u << t))
                    addTo(m_trackMix[std::size_t(t)], toOutput);
        }
        for (auto &[id, tap] : m_taps) {
            if (tap.spec.exclude.count(channel.id))
                continue;
            if (!tap.spec.listedOnly) {
                if (anyOutput > 0.0f)
                    addTo(tap.mix, toOutput);
            } else if (outputs && tap.spec.only.count(channel.id)) {
                std::array<float, kLevelSteps + 1> full;
                full.fill(1.0f);
                addTo(tap.mix, full);
            }
        }
        for (int bus = 0; bus < kMonitorBuses; ++bus) {
            const std::uint32_t bit = 1u << bus;
            if (!m_monitors[std::size_t(bus)] || !(channel.monitorAllowed & bit))
                continue;
            const bool own = channel.monitor != MonitorMode::Off && (channel.monitorOn & bit);
            const bool wantsProgram = own || (bus == 0 && m_monitorMaster);
            const bool wantsPreview = bus == 0 && m_monitorPreview && channel.presence;
            if (!wantsProgram && !wantsPreview)
                continue;
            monitored[std::size_t(bus)] = true;
            std::array<float, kLevelSteps + 1> toMonitor;
            float any = 0.0f;
            for (std::uint32_t s = 0; s <= kLevelSteps; ++s) {
                toMonitor[s] = std::max(wantsProgram ? program[s] : 0.0f, wantsPreview ? preview[s] : 0.0f);
                any = std::max(any, toMonitor[s]);
            }
            if (any > 0.0f)
                addTo(m_monitorMix[std::size_t(bus)], toMonitor);
        }
    }
    /* A device with nothing to play is left to run out; the main one plays
     * silence while the master or preview is monitored. */
    for (int bus = 0; bus < kMonitorBuses; ++bus) {
        const std::size_t i = std::size_t(bus);
        const bool whole = bus == 0 && (m_monitorMaster || m_monitorPreview);
        if (m_monitors[i] && (monitored[i] || whole))
            m_monitors[i]->push(m_monitorMix[i].data(), kAudioBlock);
    }
    /* The master volume, on what the outputs hear: from the last block's
     * gain to the new one across this block, so a move never clicks. */
    const float from = m_masterApplied < 0.0f ? m_masterGain : m_masterApplied;
    const float to = m_masterGain;
    if (from != 1.0f || to != 1.0f) {
        const auto scale = [&](std::vector<float> &mix) {
            for (std::uint32_t f = 0; f < kAudioBlock; ++f) {
                const float gain = from + (to - from) * float(f + 1) / float(kAudioBlock);
                mix[std::size_t(f) * kAudioChannels] *= gain;
                mix[std::size_t(f) * kAudioChannels + 1] *= gain;
            }
        };
        scale(m_mix);
        for (auto &track : m_trackMix)
            scale(track);
        for (auto &[id, tap] : m_taps)
            scale(tap.mix);
    }
    m_masterApplied = to;
    for (std::size_t i = 0; i < m_mix.size(); ++i) {
        float &peak = m_master.peak[i & 1];
        peak = std::max(peak, std::abs(m_mix[i]));
    }
    m_loudness.add(m_mix.data(), kAudioBlock);
    for (int t = 0; t < kAudioTracks; ++t)
        m_trackLoudness[std::size_t(t)].add(m_trackMix[std::size_t(t)].data(), kAudioBlock);
    for (auto &[id, listener] : m_listeners)
        listener.callback(m_trackMix[std::size_t(listener.track)].data(), kAudioBlock, time);
    for (auto &[id, tap] : m_taps)
        tap.callback(tap.mix.data(), kAudioBlock, time);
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
    double lastLateLog = 0;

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
            std::fprintf(stderr, "[audio] %.3f s: the mixer was %.0f ms late, skipped ahead\n", now, (now - due) * 1000.0);
            block = std::int64_t((now - kLatencySeconds - origin) / kBlockSeconds) - 1;
            continue;
        }
        /* Later than its own latency: the sound reaching outputs may break up. */
        if (now - due > kLatencySeconds && now - lastLateLog > 5.0) {
            lastLateLog = now;
            std::fprintf(stderr, "[audio] %.3f s: the mixer is %.0f ms late\n", now, (now - due) * 1000.0);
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
