#pragma once

/* Audio filters of a mixer channel or of the master, applied in order before the fader (as
 * OBS does): gain, polarity, noise gate, compressor, limiter, expander, a
 * three-band equaliser and noise suppression. All work on 48 kHz interleaved stereo blocks and
 * keep their state between blocks. */

#include "audio-input.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace flux::broadcaster::media {

/* A filter as saved: kind ("gain", "invert", "noise_gate", "compressor",
 * "limiter", "expander", "eq3", "noise_suppress" (RNNoise),
 * "noise_suppress_speex", "noise_suppress_nvidia"), whether it is on, and its values by key
 * (dB, ms, ratio; missing keys take the defaults). */
struct AudioFilterSpec {
    std::string kind;
    std::string name;
    bool enabled = true;
    std::map<std::string, double> values;
    /* VST3 ("vst3:<class>"): "path", and "state" as the plugin gave it. */
    std::map<std::string, std::string> text;
};

class AudioFilter {
public:
    virtual ~AudioFilter() = default;
    virtual void process(float *samples, std::uint32_t frames) = 0;
    /* Whether update() takes new values in place. */
    virtual bool updatable() const { return false; }
    /* Whether these values are for this very filter. */
    virtual bool accepts(const AudioFilterSpec &) const { return true; }
    /* New values of the same kind: the filter keeps its state and moves to
     * them smoothly (a changed setting must not click). Called on the audio
     * thread, between two process() calls. */
    virtual void update(const AudioFilterSpec &) {}
    /* The source whose sound drives this filter instead of its own input
     * (0: its own), and that sound for the next process() call. */
    virtual std::uint64_t sidechain() const { return 0; }
    virtual void setKey(const float *) {}
};

/* The same filters with the same values, on or off alike; names and the state
 * VST3 plugins keep themselves do not count. */
bool same_audio_filters(const std::vector<AudioFilterSpec> &a, const std::vector<AudioFilterSpec> &b);

/* The sound of a source by its number, the block being mixed; silence when
 * there is none. */
using AudioKeys = std::function<const float *(std::uint64_t source)>;

class AudioFilterChain {
public:
    /* owner: the channel's id (VST3 instances are a channel's own). */
    explicit AudioFilterChain(const std::vector<AudioFilterSpec> &specs, const std::string &owner = {});
    void process(float *samples, std::uint32_t frames, const AudioKeys &keys = {});
    /* The sources the filters listen to (the audio thread's). */
    void sidechains(std::vector<std::uint64_t> &out) const;
    bool empty() const { return m_filters.empty(); }

    /* Whether update() can take these specs: the same filters on, in the
     * same order, each one updatable. */
    bool canUpdate(const std::vector<AudioFilterSpec> &specs) const;
    /* New values for the same filters, from any thread; the audio thread
     * applies them at its next block. */
    void update(const std::vector<AudioFilterSpec> &specs);

private:
    struct Slot {
        std::string kind;
        AudioFilter *filter = nullptr; /* null: a kind nobody makes */
    };
    std::vector<std::unique_ptr<AudioFilter>> m_filters;
    std::vector<Slot> m_slots; /* one per enabled spec, in order */
    std::mutex m_pendingMutex;
    std::optional<std::vector<AudioFilterSpec>> m_pending;
    std::atomic<bool> m_hasPending{false};
};

/* Kinds that exist, for checking saved files (plugins' included). */
bool audio_filter_kind_known(const std::string &kind);
bool audio_filter_kind_known_builtin(const std::string &kind);

/* Filters from elsewhere (plugins): make returns null for kinds it does
 * not know; known says whether it knows one. */
void set_extra_audio_filters(std::function<std::unique_ptr<AudioFilter>(const AudioFilterSpec &)> make,
                             std::function<bool(const std::string &)> known);

} // namespace flux::broadcaster::media
