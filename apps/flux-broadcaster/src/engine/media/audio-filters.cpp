#include "audio-filters.h"

#include "vst3-host.h"

#include <rnnoise.h>
#include <thread>
#include "nvidia-afx.h"
#include <speex/speex_preprocess.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace flux::broadcaster::media {

namespace {

constexpr double kPi = 3.14159265358979323846;

double value(const AudioFilterSpec &spec, const char *key, double fallback)
{
    const auto found = spec.values.find(key);
    return found == spec.values.end() ? fallback : found->second;
}

float db_to_gain(double db)
{
    return float(std::pow(10.0, db / 20.0));
}

double gain_to_db(double gain)
{
    return gain > 1e-9 ? 20.0 * std::log10(gain) : -180.0;
}

/* Smoothing coefficient for a time constant in milliseconds, per sample. */
float coefficient(double ms)
{
    return ms <= 0.0 ? 0.0f : float(std::exp(-1000.0 / (ms * kAudioRate)));
}

/* Samples over which a changed setting takes effect (10 ms). */
constexpr std::uint32_t kChangeFrames = kAudioRate / 100;

class Gain final : public AudioFilter {
public:
    explicit Gain(const AudioFilterSpec &spec) : m_target(db_to_gain(value(spec, "db", 0.0))), m_gain(m_target) {}
    bool updatable() const override { return true; }
    void update(const AudioFilterSpec &spec) override { m_target = db_to_gain(value(spec, "db", 0.0)); }
    void process(float *samples, std::uint32_t frames) override
    {
        if (m_gain == m_target) {
            for (std::size_t i = 0; i < std::size_t(frames) * kAudioChannels; ++i)
                samples[i] *= m_gain;
            return;
        }
        /* A new gain: an exponential glide (5 ms), then exact. */
        for (std::uint32_t i = 0; i < frames; ++i) {
            m_gain = m_target + m_glide * (m_gain - m_target);
            if (std::abs(m_gain - m_target) < 1e-6f * std::max(1.0f, m_target))
                m_gain = m_target;
            samples[std::size_t(i) * kAudioChannels] *= m_gain;
            samples[std::size_t(i) * kAudioChannels + 1] *= m_gain;
        }
    }

private:
    float m_target, m_gain;
    const float m_glide = coefficient(5.0);
};

class Invert final : public AudioFilter {
public:
    bool updatable() const override { return true; }
    void process(float *samples, std::uint32_t frames) override
    {
        for (std::size_t i = 0; i < std::size_t(frames) * kAudioChannels; ++i)
            samples[i] = -samples[i];
    }
};

/* As OBS's noise gate: opens above the open threshold, closes after the
 * hold time once the level falls below the close threshold, with attack
 * and release ramps. */
class NoiseGate final : public AudioFilter {
public:
    explicit NoiseGate(const AudioFilterSpec &spec) : m_decay(coefficient(10.0)) { update(spec); }
    bool updatable() const override { return true; }
    std::uint64_t sidechain() const override { return m_source; }
    void setKey(const float *key) override { m_key = key; }
    /* The gate already ramps its attenuation, so new values apply at once. */
    void update(const AudioFilterSpec &spec) override
    {
        m_source = std::uint64_t(value(spec, "sidechain", 0.0));
        m_open = db_to_gain(value(spec, "open_db", -26.0));
        m_close = db_to_gain(value(spec, "close_db", -32.0));
        m_attack = 1.0f / std::max(1.0f, float(value(spec, "attack_ms", 25.0) * kAudioRate / 1000.0));
        m_release = 1.0f / std::max(1.0f, float(value(spec, "release_ms", 150.0) * kAudioRate / 1000.0));
        m_hold = float(value(spec, "hold_ms", 200.0) * kAudioRate / 1000.0);
    }
    void process(float *samples, std::uint32_t frames) override
    {
        for (std::uint32_t i = 0; i < frames; ++i) {
            float *frame = samples + std::size_t(i) * kAudioChannels;
            const float *heard = m_key ? m_key + std::size_t(i) * kAudioChannels : frame;
            const float level = std::max(std::abs(heard[0]), std::abs(heard[1]));
            m_envelope = std::max(level, m_envelope * m_decay);
            if (!m_isOpen && m_envelope >= m_open) {
                m_isOpen = true;
            } else if (m_isOpen && m_envelope < m_close) {
                m_heldFor = 0.0f;
                m_isOpen = false;
            }
            if (m_isOpen) {
                m_heldFor = 0.0f;
                m_attenuation = std::min(1.0f, m_attenuation + m_attack);
            } else if (m_heldFor < m_hold) {
                m_heldFor += 1.0f;
            } else {
                m_attenuation = std::max(0.0f, m_attenuation - m_release);
            }
            frame[0] *= m_attenuation;
            frame[1] *= m_attenuation;
        }
    }

private:
    float m_open = 1.0f, m_close = 1.0f, m_attack = 1.0f, m_release = 1.0f, m_hold = 0.0f;
    const float m_decay;
    float m_envelope = 0.0f, m_attenuation = 0.0f, m_heldFor = 0.0f;
    bool m_isOpen = false;
    std::uint64_t m_source = 0;
    const float *m_key = nullptr;
};

/* Feed-forward compressor on the louder channel (linked stereo). ratio 0
 * means a limiter (infinite ratio). Below the threshold an expander instead
 * lowers the signal by the ratio (downward expansion). New values keep the
 * envelope; the gain moves from the old values' to the new ones' over 10 ms. */
class Dynamics final : public AudioFilter {
public:
    explicit Dynamics(const AudioFilterSpec &spec)
        : m_expander(spec.kind == "expander"), m_source(std::uint64_t(value(spec, "sidechain", 0.0)))
    {
        m_params = params(spec);
    }
    bool updatable() const override { return true; }
    std::uint64_t sidechain() const override { return m_source; }
    void setKey(const float *key) override { m_key = key; }
    void update(const AudioFilterSpec &spec) override
    {
        m_source = std::uint64_t(value(spec, "sidechain", 0.0));
        m_from = m_params;
        m_params = params(spec);
        m_change = kChangeFrames;
    }
    void process(float *samples, std::uint32_t frames) override
    {
        for (std::uint32_t i = 0; i < frames; ++i) {
            float *frame = samples + std::size_t(i) * kAudioChannels;
            const float *heard = m_key ? m_key + std::size_t(i) * kAudioChannels : frame;
            const float level = std::max(std::abs(heard[0]), std::abs(heard[1]));
            const float k = level > m_envelope ? m_params.attack : m_params.release;
            m_envelope = level + k * (m_envelope - level);
            const double db = gain_to_db(m_envelope);
            float gain = gainFor(m_params, db);
            if (m_change > 0) {
                const float t = float(m_change) / float(kChangeFrames);
                gain += (gainFor(m_from, db) - gain) * t;
                --m_change;
            }
            frame[0] *= gain;
            frame[1] *= gain;
        }
    }

private:
    struct Params {
        double threshold = 0.0, ratio = 1.0;
        float attack = 0.0f, release = 0.0f, output = 1.0f;
    };
    static Params params(const AudioFilterSpec &spec)
    {
        Params p;
        if (spec.kind == "limiter") {
            p.threshold = value(spec, "threshold_db", -6.0);
            p.ratio = 0.0;
            p.attack = coefficient(0.1);
            p.release = coefficient(value(spec, "release_ms", 60.0));
        } else if (spec.kind == "expander") {
            p.threshold = value(spec, "threshold_db", -40.0);
            p.ratio = value(spec, "ratio", 2.0);
            p.attack = coefficient(value(spec, "attack_ms", 10.0));
            p.release = coefficient(value(spec, "release_ms", 50.0));
            p.output = db_to_gain(value(spec, "output_db", 0.0));
        } else {
            p.threshold = value(spec, "threshold_db", -18.0);
            p.ratio = value(spec, "ratio", 10.0);
            p.attack = coefficient(value(spec, "attack_ms", 6.0));
            p.release = coefficient(value(spec, "release_ms", 60.0));
            p.output = db_to_gain(value(spec, "output_db", 0.0));
        }
        return p;
    }
    float gainFor(const Params &p, double db) const
    {
        double reduction = 0.0;
        if (m_expander) {
            if (db < p.threshold)
                reduction = std::min(60.0, (p.threshold - db) * (p.ratio - 1.0));
        } else if (db > p.threshold) {
            const double slope = p.ratio <= 0.0 ? 1.0 : 1.0 - 1.0 / p.ratio;
            reduction = (db - p.threshold) * slope;
        }
        return db_to_gain(-reduction) * p.output;
    }

    const bool m_expander;
    Params m_params, m_from;
    std::uint32_t m_change = 0;
    float m_envelope = 0.0f;
    std::uint64_t m_source = 0;
    const float *m_key = nullptr;
};

/* RBJ biquad, one per channel. */
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<double, 2> z1{}, z2{};

    static Biquad shelf(bool low, double frequency, double gainDb)
    {
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w = 2.0 * kPi * frequency / kAudioRate;
        const double c = std::cos(w), s = std::sin(w);
        const double alpha = s / 2.0 * std::sqrt(2.0); /* slope 1 */
        const double sq = 2.0 * std::sqrt(A) * alpha;
        Biquad q;
        double a0;
        if (low) {
            q.b0 = A * ((A + 1) - (A - 1) * c + sq);
            q.b1 = 2 * A * ((A - 1) - (A + 1) * c);
            q.b2 = A * ((A + 1) - (A - 1) * c - sq);
            a0 = (A + 1) + (A - 1) * c + sq;
            q.a1 = -2 * ((A - 1) + (A + 1) * c);
            q.a2 = (A + 1) + (A - 1) * c - sq;
        } else {
            q.b0 = A * ((A + 1) + (A - 1) * c + sq);
            q.b1 = -2 * A * ((A - 1) + (A + 1) * c);
            q.b2 = A * ((A + 1) + (A - 1) * c - sq);
            a0 = (A + 1) - (A - 1) * c + sq;
            q.a1 = 2 * ((A - 1) - (A + 1) * c);
            q.a2 = (A + 1) - (A - 1) * c - sq;
        }
        q.normalize(a0);
        return q;
    }

    static Biquad peak(double frequency, double q, double gainDb)
    {
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w = 2.0 * kPi * frequency / kAudioRate;
        const double alpha = std::sin(w) / (2.0 * q);
        const double c = std::cos(w);
        Biquad f;
        f.b0 = 1 + alpha * A;
        f.b1 = -2 * c;
        f.b2 = 1 - alpha * A;
        f.a1 = -2 * c;
        f.a2 = 1 - alpha / A;
        f.normalize(1 + alpha / A);
        return f;
    }

    void normalize(double a0)
    {
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }

    float run(int channel, float x)
    {
        /* Transposed direct form II. */
        const double y = b0 * x + z1[channel];
        z1[channel] = b1 * x - a1 * y + z2[channel];
        z2[channel] = b2 * x - a2 * y;
        return float(y);
    }
};

/* Low (shelf at 800 Hz), mid (peak at 2 kHz) and high (shelf at 5 kHz)
 * gains, the bands of OBS's three-band equaliser. New gains: the new filters
 * start from the old ones' state and the two outputs cross-fade over 10 ms. */
class Equalizer final : public AudioFilter {
public:
    explicit Equalizer(const AudioFilterSpec &spec) : m_bands(bands(spec)) {}
    bool updatable() const override { return true; }
    void update(const AudioFilterSpec &spec) override
    {
        m_from = m_bands;
        m_bands = bands(spec);
        for (std::size_t b = 0; b < m_bands.size(); ++b) {
            m_bands[b].z1 = m_from[b].z1;
            m_bands[b].z2 = m_from[b].z2;
        }
        m_change = kChangeFrames;
    }
    void process(float *samples, std::uint32_t frames) override
    {
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float t = m_change > 0 ? float(m_change) / float(kChangeFrames) : 0.0f;
            for (int c = 0; c < int(kAudioChannels); ++c) {
                float &x = samples[std::size_t(i) * kAudioChannels + std::size_t(c)];
                const float in = x;
                x = run(m_bands, c, in);
                if (m_change > 0)
                    x += (run(m_from, c, in) - x) * t;
            }
            if (m_change > 0)
                --m_change;
        }
    }

private:
    using Bands = std::array<Biquad, 3>;
    static Bands bands(const AudioFilterSpec &spec)
    {
        return {Biquad::shelf(true, 800.0, value(spec, "low_db", 0.0)),
                Biquad::peak(2000.0, 0.7, value(spec, "mid_db", 0.0)),
                Biquad::shelf(false, 5000.0, value(spec, "high_db", 0.0))};
    }
    static float run(Bands &b, int c, float x) { return b[2].run(c, b[1].run(c, b[0].run(c, x))); }

    Bands m_bands, m_from;
    std::uint32_t m_change = 0;
};

/* Noise suppression on 10 ms frames (480 samples), one state per channel,
 * as OBS's: RNNoise (a small neural network; `mix` blends the dry sound
 * back in) or Speex (spectral subtraction down to `suppress_db`). Frames
 * are gathered in a FIFO, so the sound is 10 ms later. */
class NoiseSuppression final : public AudioFilter {
public:
    static constexpr std::uint32_t kFrame = 480;

    NoiseSuppression(const AudioFilterSpec &spec) : m_speex(spec.kind == "noise_suppress_speex")
    {
        m_mix = m_mixTarget = float(std::clamp(value(spec, "mix", 1.0), 0.0, 1.0));
        m_mixNow.fill(m_mix);
        const int suppress = int(std::lround(std::clamp(value(spec, "suppress_db", -30.0), -60.0, 0.0)));
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            if (m_speex) {
                SpeexPreprocessState *state = speex_preprocess_state_init(int(kFrame), int(kAudioRate));
                int on = 1;
                int level = suppress;
                speex_preprocess_ctl(state, SPEEX_PREPROCESS_SET_DENOISE, &on);
                speex_preprocess_ctl(state, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &level);
                m_speexStates[c] = state;
            } else {
                m_rnnStates[c] = rnnoise_create(nullptr);
            }
            /* The first 10 ms out are silence: the FIFO's delay. */
            m_out[c].assign(kFrame, 0.0f);
        }
    }
    bool updatable() const override { return true; }
    /* The model's state and the FIFOs stay; the mix glides there. */
    void update(const AudioFilterSpec &spec) override
    {
        m_mixTarget = float(std::clamp(value(spec, "mix", 1.0), 0.0, 1.0));
        int level = int(std::lround(std::clamp(value(spec, "suppress_db", -30.0), -60.0, 0.0)));
        for (SpeexPreprocessState *state : m_speexStates)
            if (state)
                speex_preprocess_ctl(state, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &level);
    }
    ~NoiseSuppression() override
    {
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            if (m_rnnStates[c])
                rnnoise_destroy(m_rnnStates[c]);
            if (m_speexStates[c])
                speex_preprocess_state_destroy(m_speexStates[c]);
        }
    }

    void process(float *samples, std::uint32_t frames) override
    {
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            for (std::uint32_t i = 0; i < frames; ++i)
                m_in[c].push_back(samples[std::size_t(i) * kAudioChannels + c]);
            while (m_in[c].size() >= kFrame) {
                std::array<float, kFrame> dry, wet;
                std::copy_n(m_in[c].begin(), kFrame, dry.begin());
                m_in[c].erase(m_in[c].begin(), m_in[c].begin() + kFrame);
                runFrame(c, dry.data(), wet.data());
                m_out[c].insert(m_out[c].end(), wet.begin(), wet.end());
            }
            for (std::uint32_t i = 0; i < frames; ++i) {
                samples[std::size_t(i) * kAudioChannels + c] = m_out[c].front();
                m_out[c].pop_front();
            }
        }
    }

private:
    void runFrame(std::uint32_t channel, const float *dry, float *wet)
    {
        if (m_speex) {
            std::array<spx_int16_t, kFrame> pcm;
            for (std::uint32_t i = 0; i < kFrame; ++i)
                pcm[i] = spx_int16_t(std::clamp(dry[i] * 32767.0f, -32768.0f, 32767.0f));
            speex_preprocess_run(m_speexStates[channel], pcm.data());
            for (std::uint32_t i = 0; i < kFrame; ++i)
                wet[i] = float(pcm[i]) / 32768.0f;
            return;
        }
        /* RNNoise works on 16-bit-scaled floats. */
        std::array<float, kFrame> scaled;
        for (std::uint32_t i = 0; i < kFrame; ++i)
            scaled[i] = dry[i] * 32768.0f;
        rnnoise_process_frame(m_rnnStates[channel], scaled.data(), scaled.data());
        /* Both channels glide the same way: each steps its own copy. */
        float mix = m_mixNow[channel];
        for (std::uint32_t i = 0; i < kFrame; ++i) {
            if (mix != m_mixTarget)
                mix = mix < m_mixTarget ? std::min(m_mixTarget, mix + kMixStep) : std::max(m_mixTarget, mix - kMixStep);
            wet[i] = scaled[i] / 32768.0f * mix + dry[i] * (1.0f - mix);
        }
        m_mixNow[channel] = mix;
    }

    static constexpr float kMixStep = 1.0f / float(kChangeFrames);
    bool m_speex;
    float m_mix = 1.0f, m_mixTarget = 1.0f;
    std::array<float, kAudioChannels> m_mixNow{};
    std::array<DenoiseState *, kAudioChannels> m_rnnStates{};
    std::array<SpeexPreprocessState *, kAudioChannels> m_speexStates{};
    std::array<std::deque<float>, kAudioChannels> m_in, m_out;
};

/* NVIDIA's noise and room echo removal, each channel through its own stream,
 * framed in a FIFO like the above. The models load beside the sound (the very
 * first time the GPU builds them for half a minute); until then, and without
 * the runtime or a GPU for it, the sound passes as it is. */
class NvidiaNoiseRemoval final : public AudioFilter {
public:
    explicit NvidiaNoiseRemoval(const AudioFilterSpec &spec) : m_mode(mode(spec)), m_shared(std::make_shared<Shared>())
    {
        m_shared->intensity = intensity(spec);
        if (!nvidia_audio_effects_available())
            return;
        /* Detached: a filter taken out meanwhile does not wait for it. */
        nvidia_audio_loading(1);
        std::thread([shared = m_shared, effect = NvidiaAudioEffect(m_mode)] {
            static std::mutex one; /* one model at a time */
            std::lock_guard lock(one);
            for (auto &stream : shared->streams)
                if (shared.use_count() > 1)
                    stream = NvidiaAudioStream::create(effect, shared->intensity);
            shared->ready = true;
            nvidia_audio_loading(-1);
        }).detach();
    }
    bool updatable() const override { return true; }
    /* Another effect is another model: a new filter. */
    bool accepts(const AudioFilterSpec &spec) const override { return mode(spec) == m_mode; }
    void update(const AudioFilterSpec &spec) override
    {
        m_shared->intensity = intensity(spec);
        m_changed = true;
    }
    void process(float *samples, std::uint32_t frames) override
    {
        if (!m_shared->ready)
            return;
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            NvidiaAudioStream *stream = m_shared->streams[c].get();
            if (!stream)
                continue;
            const std::uint32_t size = stream->frameSize();
            if (m_changed || !m_started)
                stream->setIntensity(m_shared->intensity);
            if (!m_started)
                m_out[c].assign(size, 0.0f); /* the FIFO's delay */
            for (std::uint32_t i = 0; i < frames; ++i)
                m_in[c].push_back(samples[std::size_t(i) * kAudioChannels + c]);
            while (m_in[c].size() >= size) {
                m_dry.assign(m_in[c].begin(), m_in[c].begin() + size);
                m_in[c].erase(m_in[c].begin(), m_in[c].begin() + size);
                m_wet.resize(size);
                if (!stream->run(m_dry.data(), m_wet.data()))
                    m_wet = m_dry;
                m_out[c].insert(m_out[c].end(), m_wet.begin(), m_wet.end());
            }
            for (std::uint32_t i = 0; i < frames; ++i) {
                samples[std::size_t(i) * kAudioChannels + c] = m_out[c].front();
                m_out[c].pop_front();
            }
        }
        m_started = true;
        m_changed = false;
    }

private:
    /* What the loading thread shares with the filter. */
    struct Shared {
        std::array<std::unique_ptr<NvidiaAudioStream>, kAudioChannels> streams;
        std::atomic<float> intensity{1.0f};
        std::atomic<bool> ready{false};
    };
    static int mode(const AudioFilterSpec &spec) { return std::clamp(int(value(spec, "mode", 0.0)), 0, 2); }
    static float intensity(const AudioFilterSpec &spec)
    {
        return float(std::clamp(value(spec, "intensity", 1.0), 0.0, 1.0));
    }
    const int m_mode;
    std::shared_ptr<Shared> m_shared;
    bool m_started = false, m_changed = false;
    std::array<std::deque<float>, kAudioChannels> m_in, m_out;
    std::vector<float> m_dry, m_wet;
};

bool is_vst3(const std::string &kind)
{
    return kind.rfind("vst3:", 0) == 0;
}

class Vst3Filter final : public AudioFilter {
public:
    Vst3Filter(const AudioFilterSpec &spec, const std::string &owner)
        : m_uid(std::uint64_t(value(spec, "_uid", 0.0)))
    {
        const auto path = spec.text.find("path"), state = spec.text.find("state");
        if (path != spec.text.end())
            m_plugin = vst3_acquire(owner, m_uid, path->second, spec.kind.substr(5),
                                    state == spec.text.end() ? std::string() : state->second);
        update(spec);
        /* Here, on the UI thread: the plugin starts again for it. */
        if (m_plugin)
            m_plugin->useSidechain(m_source != 0);
    }
    bool updatable() const override { return true; }
    /* Its input switched on or off makes a new chain (see above). */
    bool accepts(const AudioFilterSpec &spec) const override
    {
        return std::uint64_t(value(spec, "_uid", 0.0)) == m_uid &&
               (value(spec, "sidechain", 0.0) != 0.0) == (m_source != 0);
    }
    std::uint64_t sidechain() const override { return m_source; }
    void setKey(const float *key) override { m_key = key; }
    /* The plugin's settings are its own; only what it listens to is ours.
     */
    void update(const AudioFilterSpec &spec) override
    {
        m_source = std::uint64_t(value(spec, "sidechain", 0.0));
    }
    void process(float *samples, std::uint32_t frames) override
    {
        if (!m_plugin)
            return;
        m_plugin->process(samples, frames, m_key);
    }

private:
    const std::uint64_t m_uid;
    std::shared_ptr<Vst3Plugin> m_plugin;
    std::uint64_t m_source = 0;
    const float *m_key = nullptr;
};

std::function<std::unique_ptr<AudioFilter>(const AudioFilterSpec &)> g_extraMake;
std::function<bool(const std::string &)> g_extraKnown;

std::unique_ptr<AudioFilter> make_filter(const AudioFilterSpec &spec, const std::string &owner)
{
    if (is_vst3(spec.kind))
        return std::make_unique<Vst3Filter>(spec, owner);
    if (spec.kind == "gain")
        return std::make_unique<Gain>(spec);
    if (spec.kind == "invert")
        return std::make_unique<Invert>();
    if (spec.kind == "noise_gate")
        return std::make_unique<NoiseGate>(spec);
    if (spec.kind == "compressor" || spec.kind == "limiter" || spec.kind == "expander")
        return std::make_unique<Dynamics>(spec);
    if (spec.kind == "eq3")
        return std::make_unique<Equalizer>(spec);
    if (spec.kind == "noise_suppress" || spec.kind == "noise_suppress_speex")
        return std::make_unique<NoiseSuppression>(spec);
    if (spec.kind == "noise_suppress_nvidia")
        return std::make_unique<NvidiaNoiseRemoval>(spec);
    if (g_extraMake)
        return g_extraMake(spec);
    return nullptr;
}

} // namespace

void set_extra_audio_filters(std::function<std::unique_ptr<AudioFilter>(const AudioFilterSpec &)> make,
                             std::function<bool(const std::string &)> known)
{
    g_extraMake = std::move(make);
    g_extraKnown = std::move(known);
}

bool audio_filter_kind_known(const std::string &kind)
{
    return audio_filter_kind_known_builtin(kind) || (g_extraKnown && g_extraKnown(kind));
}

bool audio_filter_kind_known_builtin(const std::string &kind)
{
    /* Kept also when the plugin is not installed here. */
    if (is_vst3(kind))
        return true;
    for (const char *known : {"gain", "invert", "noise_gate", "compressor", "limiter", "expander", "eq3",
                              "noise_suppress", "noise_suppress_speex", "noise_suppress_nvidia"})
        if (kind == known)
            return true;
    return false;
}

bool same_audio_filters(const std::vector<AudioFilterSpec> &a, const std::vector<AudioFilterSpec> &b)
{
    const auto path = [](const AudioFilterSpec &spec) {
        const auto found = spec.text.find("path");
        return found == spec.text.end() ? std::string() : found->second;
    };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const AudioFilterSpec &x, const AudioFilterSpec &y) {
        return x.kind == y.kind && x.enabled == y.enabled && x.values == y.values && path(x) == path(y);
    });
}

AudioFilterChain::AudioFilterChain(const std::vector<AudioFilterSpec> &specs, const std::string &owner)
{
    for (const AudioFilterSpec &spec : specs) {
        if (!spec.enabled)
            continue;
        Slot slot{spec.kind, nullptr};
        if (auto filter = make_filter(spec, owner)) {
            slot.filter = filter.get();
            m_filters.push_back(std::move(filter));
        }
        m_slots.push_back(std::move(slot));
    }
}

bool AudioFilterChain::canUpdate(const std::vector<AudioFilterSpec> &specs) const
{
    std::size_t at = 0;
    for (const AudioFilterSpec &spec : specs) {
        if (!spec.enabled)
            continue;
        if (at >= m_slots.size() || m_slots[at].kind != spec.kind)
            return false;
        if (m_slots[at].filter && (!m_slots[at].filter->updatable() || !m_slots[at].filter->accepts(spec)))
            return false;
        ++at;
    }
    return at == m_slots.size();
}

void AudioFilterChain::update(const std::vector<AudioFilterSpec> &specs)
{
    std::lock_guard lock(m_pendingMutex);
    m_pending = specs;
    m_hasPending.store(true, std::memory_order_release);
}

void AudioFilterChain::sidechains(std::vector<std::uint64_t> &out) const
{
    for (const auto &filter : m_filters)
        if (const std::uint64_t source = filter->sidechain())
            out.push_back(source);
}

void AudioFilterChain::process(float *samples, std::uint32_t frames, const AudioKeys &keys)
{
    if (m_hasPending.load(std::memory_order_acquire)) {
        std::optional<std::vector<AudioFilterSpec>> pending;
        {
            std::lock_guard lock(m_pendingMutex);
            pending.swap(m_pending);
            m_hasPending.store(false, std::memory_order_relaxed);
        }
        if (pending) {
            std::size_t at = 0;
            for (const AudioFilterSpec &spec : *pending) {
                if (!spec.enabled)
                    continue;
                if (at < m_slots.size() && m_slots[at].filter)
                    m_slots[at].filter->update(spec);
                ++at;
            }
        }
    }
    for (const auto &filter : m_filters) {
        const std::uint64_t source = filter->sidechain();
        filter->setKey(source && keys ? keys(source) : nullptr);
        filter->process(samples, frames);
    }
}

} // namespace flux::broadcaster::media
