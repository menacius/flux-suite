#pragma once

/* The audio mixer: sums the inputs into one 48 kHz stereo master, block by
 * block (kAudioBlock samples) on a fixed grid of the media clock, a little
 * behind real time so every input's samples have arrived. As in OBS there
 * are six tracks: each channel goes to the tracks it is routed to, and each
 * output's encoder listens to one track, with its own loudness meter.
 * Listeners (the AAC encoders) receive each block of their track with its
 * media clock time. */

#include "audio-filters.h"
#include "audio-input.h"
#include "audio-monitor.h"
#include "loudness-meter.h"

#include <array>
#include <functional>
#include <map>
#include <set>

namespace flux::broadcaster::media {

/* As in OBS: not monitored; heard on the monitoring device only (not in
 * the outputs); or heard there and in the outputs. */
enum class MonitorMode { Off, MonitorOnly, MonitorAndOutput };

inline constexpr int kAudioTracks = 6;
inline constexpr std::uint32_t kAllAudioTracks = (1u << kAudioTracks) - 1;

/* Monitoring devices: up to this many, each with its own mix. The first is
 * the main one (the master and preview monitoring play there). */
inline constexpr int kMonitorBuses = 4;

/* Where a channel may be heard, bit n for device n. `ids` and `devices` are
 * the monitoring devices (endpoint ids, resolved); `selected` the ids the
 * source asks for, "mon1,mon3" (empty: the first); `captured` the device a
 * desktop audio channel records (empty: not one), which it never plays on.
 * Two entries for one device count as the first, so nothing is doubled. */
struct MonitorRoute {
    std::uint32_t selected = 0; /* where its own monitoring plays */
    std::uint32_t allowed = 0;  /* where anything of it may play */
};
inline MonitorRoute monitor_route(const std::vector<std::string> &ids, const std::vector<std::string> &devices,
                                  const std::string &selected, const std::string &captured)
{
    MonitorRoute route;
    const std::string list = "," + selected + ",";
    for (std::size_t i = 0; i < ids.size() && i < std::size_t(kMonitorBuses); ++i) {
        std::size_t first = 0;
        while (devices[first] != devices[i])
            ++first;
        if (!captured.empty() && devices[i] == captured)
            continue;
        route.allowed |= 1u << first;
        if (selected.empty() ? i == 0 : list.find("," + ids[i] + ",") != std::string::npos)
            route.selected |= 1u << first;
    }
    return route;
}

struct AudioChannel {
    std::string id;
    std::shared_ptr<AudioInput> input;
    float gain = 1.0f; /* linear */
    bool muted = false;
    MonitorMode monitor = MonitorMode::Off;
    /* The monitoring devices it plays on when monitored, and those it may
     * play on at all (never the one desktop audio is captured from, which
     * would feed it back into itself). Bit n: device n. */
    std::uint32_t monitorOn = 1;
    std::uint32_t monitorAllowed = (1u << kMonitorBuses) - 1;
    /* In the program / preview; null: always in the program (a global
     * device, as OBS's desktop audio and mic/aux). Only channels in the
     * program reach the outputs, at the level a transition gives them. */
    std::shared_ptr<AudioPresence> presence;
    /* Filters before the fader; null: none. */
    std::shared_ptr<AudioFilterChain> filters;
    /* Sync offset: heard this much later (seconds, may be negative). */
    double offset = 0.0;
    /* The tracks it goes to: bit n is track n + 1. */
    std::uint32_t tracks = kAllAudioTracks;
    /* Both sides carry the mean of the two (a microphone on one side of a
     * stereo input), whatever the filters and pan do. */
    bool mono = false;
    /* -1 (left) to 1 (right): turns the other side down, so the centre is
     * unchanged and nothing gets louder. On a mono channel it weighs how
     * much each side of the input counts. */
    float pan = 0.0f;

    /* The mixer's own, kept while the channel stays (same id and input):
     * the filters being replaced, faded out over fadeLeft samples (null: the
     * dry sound), and the left and right gain and the share of mono the last
     * block ended on (-1: none yet). */
    std::shared_ptr<AudioFilterChain> fadeFrom;
    std::uint32_t fadeLeft = 0;
    std::array<float, kAudioChannels> appliedGain{-1.0f, -1.0f};
    float appliedMono = -1.0f;
};

/* The left and right gain of a pan position. */
std::array<float, kAudioChannels> pan_gains(float pan);

struct AudioLevels {
    std::array<float, 2> peak{}; /* linear, after gain and mute, max since the last read */
};

/* A mix of chosen channels, for plugin captures. */
struct AudioTapSpec {
    /* False: the program as the outputs hear it. True: the channels of
     * `only`, at full level whether or not they are on air. */
    bool listedOnly = false;
    std::set<std::string> only;
    std::set<std::string> exclude;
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
    void setMono(const std::string &id, bool mono);
    void setPan(const std::string &id, float pan);
    void setMonitorMode(const std::string &id, MonitorMode mode);
    /* The monitoring devices, by their number (null: none open there). */
    void setMonitors(std::array<std::shared_ptr<AudioMonitor>, kMonitorBuses> monitors);
    /* Monitoring the master: every channel is heard on the monitoring
     * device (the outputs' mix and the "monitor only" ones), except one
     * captured from that device. */
    void setMonitorMaster(bool on);
    /* The master volume (linear): every track the outputs hear, and their
     * meters; changes ramp over a block. Monitoring is not affected. */
    void setMasterGain(float gain);
    /* The master's filters, before its volume: on every track, the program
     * taps, the meters and the monitored master. UI thread, as the calls
     * that change what a mix is made of (setChannels, setMonitorMaster,
     * addTap, setTap): a mix unlike the master's needs filters of its own. */
    void setMasterFilters(std::vector<AudioFilterSpec> specs);
    /* Monitoring the preview: the channels in the preview scene are heard on
     * the monitoring device (not in the outputs). */
    void setMonitorPreview(bool on);
    void setFilters(const std::string &id, std::shared_ptr<AudioFilterChain> filters);
    void setOffset(const std::string &id, double seconds);
    /* Loudness of a track (0..5), or of the master (-1: every channel the
     * outputs hear); reset -1 resets all. */
    Loudness loudness(int track = -1);
    void resetLoudness(int track = -1);

    /* Receives every block of a track (0..5). */
    int addListener(BlockCallback callback, int track = 0);
    void removeListener(int id);

    /* As a listener (the callback must not block), with the master volume. */
    int addTap(AudioTapSpec spec, BlockCallback callback);
    void setTap(int id, AudioTapSpec spec);
    void removeTap(int id);

    /* Peaks since the previous call, per channel id, and the master. */
    std::map<std::string, AudioLevels> takeLevels();
    AudioLevels takeMasterLevels();

private:
    void run();
    void mixBlock(double time);
    void orderChannels();

    /* The master's filters on one of the mixes. The filters keep state, so
     * each mix has its own, except one made of the same channels as another
     * (usually all of them): it takes the other's result. */
    static constexpr int kMasterMix = kAudioTracks; /* the whole mix; below it, a track */
    static constexpr int kNoMix = -1;
    struct MasterBus {
        std::shared_ptr<AudioFilterChain> filters; /* null: none */
        int follows = kNoMix;                      /* the mix whose result it takes */
        /* What is being replaced, faded out over fadeLeft samples. */
        std::shared_ptr<AudioFilterChain> fadeFrom;
        int fadeFollows = kNoMix;
        std::uint32_t fadeLeft = 0;
    };
    /* What a mix is to have: made outside the lock, then put in place. */
    struct BusPlan {
        int follows = kNoMix;
        bool own = false;
        std::shared_ptr<AudioFilterChain> filters;
    };
    struct MasterPlan {
        std::map<int, BusPlan> mixes; /* the tracks and kMasterMix */
        BusPlan monitor;
        std::map<int, BusPlan> taps;
    };
    /* channels: those about to be set; null: the ones there are. */
    MasterPlan planMaster(const std::vector<AudioChannel> *channels, bool rebuild);
    void applyMaster(const MasterPlan &plan); /* m_mutex held */
    void updateMaster(bool rebuild = false);
    static void changeBus(MasterBus &bus, std::shared_ptr<AudioFilterChain> filters, int follows);
    void filterBus(MasterBus &bus, std::vector<float> &mix, bool same, const AudioKeys &keys);

    std::mutex m_mutex;
    std::vector<AudioChannel> m_channels;
    struct Listener {
        int track = 0;
        BlockCallback callback;
    };
    std::map<int, Listener> m_listeners;
    struct Tap {
        AudioTapSpec spec;
        BlockCallback callback;
        std::vector<float> mix;
        MasterBus bus;
    };
    std::map<int, Tap> m_taps;
    int m_nextListener = 1;
    std::map<std::string, AudioLevels> m_levels;
    AudioLevels m_master;

    std::array<std::shared_ptr<AudioMonitor>, kMonitorBuses> m_monitors;
    bool m_monitorMaster = false;
    float m_masterGain = 1.0f;
    float m_masterApplied = -1.0f; /* the gain the last block ended on; -1: none yet */
    std::vector<AudioFilterSpec> m_masterSpecs; /* the UI thread's */
    std::array<MasterBus, kAudioTracks + 1> m_masterBuses; /* the tracks and kMasterMix */
    MasterBus m_monitorBus;
    std::vector<float> m_monitorProgram; /* the outputs' part of the monitored master */
    bool m_monitorPreview = false;
    LoudnessMeter m_loudness;
    std::array<LoudnessMeter, kAudioTracks> m_trackLoudness;
    std::array<std::vector<float>, kAudioTracks> m_trackMix;
    std::vector<float> m_mix;
    std::array<std::vector<float>, kMonitorBuses> m_monitorMix;
    std::vector<float> m_scratch;
    std::vector<float> m_fadeScratch;
    /* The sound after filters of the channels others listen to (sidechain),
     * by id; the order that mixes them first; silence for one that is not there. */
    std::map<std::string, std::vector<float>> m_keys;
    std::vector<std::size_t> m_order;
    std::vector<std::vector<std::uint64_t>> m_listensTo;
    std::vector<float> m_silence;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
};

} // namespace flux::broadcaster::media
