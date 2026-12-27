#pragma once

/* Audio filters of a mixer channel, applied in order before the fader (as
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
 * "noise_suppress_speex"), whether it is on, and its values by key
 * (dB, ms, ratio; missing keys take the defaults). */
struct AudioFilterSpec {
    std::string kind;
    std::string name;
    bool enabled = true;
    std::map<std::string, double> values;
};

class AudioFilter {
public:
    virtual ~AudioFilter() = default;
    virtual void process(float *samples, std::uint32_t frames) = 0;
    /* Whether update() takes new values in place. */
    virtual bool updatable() const { return false; }
    /* New values of the same kind: the filter keeps its state and moves to
     * them smoothly (a changed setting must not click). Called on the audio
     * thread, between two process() calls. */
    virtual void update(const AudioFilterSpec &) {}
};

class AudioFilterChain {
public:
    explicit AudioFilterChain(const std::vector<AudioFilterSpec> &specs);
    void process(float *samples, std::uint32_t frames);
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
