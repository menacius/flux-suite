#include "audio-mix.h"

#include "../media/probe.h"
#include "../model/multicam.h"
#include "vst-rack.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <utility>

namespace flux::vision {

using broadcaster::media::AudioFilterChain;
using broadcaster::media::AudioFilterSpec;

namespace {

constexpr int kGainStep = 64; /* samples between two looks at a keyframe */
constexpr double kHalfPi = 1.57079632679489662;

float gain_of(double db) { return db <= -60.0 ? 0.0f : float(std::pow(10.0, std::min(db, 24.0) / 20.0)); }

/* A balance: the side it is turned from gets quieter. */
void pan_gains(double pan, float &left, float &right)
{
    pan = std::clamp(pan / 100.0, -1.0, 1.0);
    left = pan > 0 ? float(std::cos(pan * kHalfPi)) : 1.0f;
    right = pan < 0 ? float(std::cos(-pan * kHalfPi)) : 1.0f;
}

} // namespace

AudioMix::AudioMix(std::shared_ptr<AudioCache> cache, bool guest)
    : m_name([guest] {
          static std::atomic<int> count{0};
          return guest ? "#" + std::to_string(++count) + " " : std::string();
      }()),
      m_cache(std::move(cache))
{
}

AudioMix::~AudioMix()
{
    m_chains.clear();
    if (!m_name.empty())
        VstRack::instance().release(m_name);
}

float AudioMix::fade(const QString &kind, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    if (kind == QLatin1String("constant_gain"))
        return float(t);
    if (kind == QLatin1String("exponential"))
        return float(t * t);
    return float(std::sin(t * kHalfPi)); /* constant power */
}

void AudioMix::reset()
{
    m_chains.clear();
    m_stretches.clear();
}

void AudioMix::filter(const Run &run, const QString &key, const QList<Effect> &effects, double time, std::int64_t from,
                      int frames, float *samples)
{
    std::vector<AudioFilterSpec> specs;
    for (const Effect &effect : effects) {
        AudioFilterSpec spec;
        spec.kind = effect.kind.toStdString();
        spec.name = spec.kind;
        spec.enabled = effect.enabled;
        for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
            spec.values[it.key().toStdString()] = it->at(time);
        for (auto it = effect.text.begin(); it != effect.text.end(); ++it)
            spec.text[it.key().toStdString()] = it.value().toStdString();
        spec.values["_uid"] = double(effect.id);
        specs.push_back(std::move(spec));
    }
    if (std::none_of(specs.begin(), specs.end(), [](const AudioFilterSpec &s) { return s.enabled; })) {
        m_chains.erase(key);
        return;
    }
    Chain &chain = m_chains[key];
    const std::string owner = m_name + key.toStdString();
    VstRack &rack = VstRack::instance();
    const auto make = [&] {
        chain.arrivals = rack.arrivals();
        chain.chain = std::make_unique<AudioFilterChain>(specs, owner);
        chain.waiting = false;
        for (const AudioFilterSpec &spec : specs)
            chain.waiting |= spec.enabled && spec.kind.starts_with("vst3:") &&
                             rack.coming(owner, std::uint64_t(spec.values.at("_uid")));
    };
    /* A plugin it goes without is there now. */
    if (chain.chain && chain.waiting && chain.arrivals != rack.arrivals())
        make();
    if (!chain.chain || chain.next != from || !chain.chain->canUpdate(specs)) {
        if (!chain.chain || chain.next != from || !broadcaster::media::same_audio_filters(chain.specs, specs))
            make();
        /* Measured, it must be as it is heard; not for ever, as the one who
         * makes it may be waiting for this. */
        for (int i = 0; run.exact && chain.waiting && rack.opened() && i < 2000; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (chain.arrivals != rack.arrivals())
                make();
        }
    } else if (!broadcaster::media::same_audio_filters(chain.specs, specs)) {
        chain.chain->update(specs);
    }
    chain.specs = std::move(specs);
    chain.next = from + frames;
    chain.used = m_block;
    /* No filter is given more than a mixer's block, and a plugin has to know
     * that each is another one. */
    for (int done = 0; done < frames;) {
        const int count = std::min(frames - done, int(broadcaster::media::kAudioBlock));
        broadcaster::media::vst3_next_block();
        chain.chain->process(samples + std::size_t(done) * 2, std::uint32_t(count));
        done += count;
    }
}

void AudioMix::media(const Run &run, const MediaItem &item, const Clip &clip, double from, double step, int frames,
                     float *out)
{
    std::memset(out, 0, std::size_t(frames) * 2 * sizeof(float));
    QString path;
    const Sequence *nested = nullptr;
    qint64 only = 0;
    /* A file's own choice, or the clip's in its place; of a graphic, what is
     * done with its left and right. */
    const QString named = QStringLiteral("channels");
    ChannelMap map = channel_map(clip.settings.value(named)), after;
    /* Pasted from a multicam clip: its cameras are not here. */
    if (!map.set || (item.kind == MediaKind::File && names_cameras(map)))
        map = channel_map(item.settings.value(named));
    if (item.kind == MediaKind::Title)
        after = std::exchange(map, {});
    /* Of several cameras: each by itself, added up. */
    if (item.kind == MediaKind::Multicam && names_cameras(map)) {
        std::vector<float> one(std::size_t(frames) * 2);
        const QMap<int, ChannelMap> by = channels_by_camera(map, angle_of(clip, false));
        for (auto it = by.begin(); it != by.end(); ++it) {
            if (!angle_has(run.project, item, it.key(), false))
                continue;
            Clip camera = clip;
            camera.settings[QStringLiteral("audio_angle")] = QString::number(it.key());
            camera.settings[named] = channel_text(*it);
            Run own = run;
            own.prefix += QStringLiteral("camera %1/").arg(it.key());
            media(own, item, camera, from, step, frames, one.data());
            for (std::size_t i = 0; i < one.size(); ++i)
                out[i] += one[i];
        }
        return;
    }
    /* In a camera's track, what is not a file: its left and right. */
    if (run.files && item.kind != MediaKind::File && !clip.settings.contains(named))
        after = *run.files;
    switch (item.kind) {
    case MediaKind::File:
        if (item.audio)
            path = item.path;
        /* Chosen for the multicam clip this is a camera's sound in. */
        if (run.files)
            if (const ChannelMap fit = fitting_channels(*run.files, path); fit.set)
                map = fit;
        break;
    case MediaKind::Multicam: {
        /* The sound of one chosen angle all along, or of the one shown. */
        const int angle = angle_of(clip, false);
        if (!angle_has(run.project, item, angle, false))
            return;
        if (!item.sequence.isEmpty()) {
            nested = run.project.sequence(item.sequence);
            only = item.angles[angle].audio;
            break;
        }
        const MediaItem *file = run.project.item(item.angles[angle].media);
        if (file && file->audio) {
            path = file->path;
            map = fitting_channels(map, path);
            if (!map.set)
                map = channel_map(file->settings.value(named));
        }
        from -= item.angles[angle].offset * kSampleRate;
        break;
    }
    case MediaKind::Title:
        if (m_titleSound)
            path = m_titleSound(item, run.until, run.exact);
        break;
    case MediaKind::Sequence: nested = run.project.sequence(item.sequence); break;
    default: return;
    }
    if (path.isEmpty() && !nested)
        return;
    SoundPtr sound;
    /* Chosen channels: where each is, and how much of it goes to which side. */
    struct Piece {
        SoundPtr sound;
        int channel = 0, side = 0;
        float part = 1;
    };
    std::vector<Piece> pieces;
    const bool chosen = !nested && map.set;
    if (chosen) {
        for (int side = 0; side < 2; ++side)
            for (const ChannelRef &ref : std::as_const(map.sides[side])) {
                const QString pair = AudioCache::pairOf(path, ref.stream, ref.channel);
                if (SoundPtr of = run.exact ? m_cache->wait(pair, nullptr, m_waiting) : m_cache->get(pair, true))
                    pieces.push_back({std::move(of), ref.channel % 2, side, 1.0f / float(map.sides[side].size())});
            }
        if (pieces.empty())
            return;
    } else if (!nested) {
        sound = run.exact ? m_cache->wait(path, nullptr, m_waiting) : m_cache->get(path, true);
        if (!sound)
            return;
    }
    if (nested && run.depth >= 8)
        return;
    const auto raw = [&](std::int64_t start, std::int64_t count, float *to) {
        if (chosen) {
            std::memset(to, 0, std::size_t(count) * 8);
            std::vector<float> two(std::size_t(count) * 2);
            const Sound *last = nullptr;
            for (const Piece &piece : pieces) {
                if (piece.sound.get() != last)
                    piece.sound->read(start, count, two.data());
                last = piece.sound.get();
                for (std::int64_t i = 0; i < count; ++i)
                    to[i * 2 + piece.side] += two[std::size_t(i * 2 + piece.channel)] * piece.part;
            }
            return;
        }
        if (sound) {
            sound->read(start, count, to);
            return;
        }
        const std::int64_t before = std::clamp<std::int64_t>(-start, 0, count);
        std::memset(to, 0, std::size_t(before) * 8);
        if (count > before)
            sequence({run.project, run.exact, run.depth + 1, run.prefix + QString::number(clip.id) + QLatin1Char('/'), 0,
                      only && map.set ? &map : nullptr},
                     *nested, start + before, int(count - before), to + before * 2, only, !only && map.set ? &map : nullptr);
    };
    const auto fetch = [&](std::int64_t start, std::int64_t count, float *to) {
        raw(start, count, to);
        if (!after.set)
            return;
        for (std::int64_t i = 0; i < count; ++i) {
            const float was[2] = {to[i * 2], to[i * 2 + 1]};
            for (int side = 0; side < 2; ++side) {
                float sum = 0;
                for (const ChannelRef &ref : std::as_const(after.sides[side]))
                    sum += ref.channel < 2 ? was[ref.channel] : 0;
                to[i * 2 + side] = after.sides[side].isEmpty() ? 0 : sum / float(after.sides[side].size());
            }
        }
    };
    if (std::abs(step - 1.0) < 1e-9) {
        fetch(std::llround(from), frames, out);
        return;
    }
    /* Between samples: a cubic through the four around. Faster than it was
     * recorded, a mean first, against aliasing. */
    const double last = from + step * (frames - 1);
    const std::int64_t begin = std::int64_t(std::floor(std::min(from, last))) - 2 - std::int64_t(std::abs(step));
    const std::int64_t end = std::int64_t(std::ceil(std::max(from, last))) + 4 + std::int64_t(std::abs(step));
    std::vector<float> in(std::size_t(end - begin) * 2);
    fetch(begin, end - begin, in.data());
    const int width = std::abs(step) > 1.5 ? int(std::lround(std::abs(step))) : 1;
    for (int i = 0; i < frames; ++i) {
        const double at = from + step * i - double(begin);
        const std::int64_t n = std::int64_t(std::floor(at));
        const float t = float(at - double(n));
        for (int c = 0; c < 2; ++c) {
            const auto s = [&](std::int64_t k) { return in[std::size_t(k * 2 + c)]; };
            if (width > 1) {
                float sum = 0;
                for (int k = 0; k < width; ++k)
                    sum += s(n - width / 2 + k);
                out[i * 2 + c] = sum / float(width);
                continue;
            }
            const float a = s(n - 1), b = s(n), d = s(n + 1), e = s(n + 2);
            out[i * 2 + c] = b + 0.5f * t * (d - a + t * (2 * a - 5 * b + 4 * d - e + t * (3 * (b - d) + e - a)));
        }
    }
}

void AudioMix::clip(const Run &outer, const Sequence &q, const Clip &c, std::int64_t from, int frames, float *out)
{
    Run run = outer;
    run.until = title_until(c, q.rate);
    const MediaItem *item = run.project.item(c.media);
    if (!item || !c.enabled) {
        std::memset(out, 0, std::size_t(frames) * 8);
        return;
    }
    /* Samples of the media at the sequence's sample `from`. */
    const double startSample = q.rate.seconds(c.start) * kSampleRate;
    const double direction = (c.reverse ? -1.0 : 1.0) * c.speed;
    const double at = c.in * kSampleRate + (double(from) - startSample) * direction;
    const QString key = run.prefix + QString::number(c.id);
    if (c.speed != 1 && !c.reverse && c.settings.value(QStringLiteral("keep_pitch"), QStringLiteral("1")) == QLatin1String("1") &&
        c.speed >= 0.25 && c.speed <= 4) {
        Stretch &s = m_stretches[key];
        if (s.next != from || s.speed != c.speed) {
            s.stretch.reset();
            s.ready.clear();
            s.source = at;
            s.speed = c.speed;
        }
        std::vector<float> in(2048);
        for (int guard = 0; s.ready.size() < std::size_t(frames) * 2 && guard < 4096; ++guard) {
            media(run, *item, c, s.source, 1.0, 1024, in.data());
            s.source += 1024;
            s.stretch.process(in.data(), 1024, c.speed, s.ready);
        }
        s.ready.resize(std::max(s.ready.size(), std::size_t(frames) * 2), 0.0f);
        std::copy_n(s.ready.begin(), std::size_t(frames) * 2, out);
        s.ready.erase(s.ready.begin(), s.ready.begin() + std::ptrdiff_t(frames) * 2);
        s.next = from + frames;
        s.used = m_block;
    } else {
        media(run, *item, c, at, direction, frames, out);
    }
    filter(run, QStringLiteral("clip ") + key, c.effects, at / kSampleRate, from, frames, out);

    const Param volume = c.paramOf(QStringLiteral("volume")), pan = c.paramOf(QStringLiteral("pan"));
    const auto gains = [&](int i, float &l, float &r) {
        const double time = (at + direction * i) / kSampleRate;
        const float g = gain_of(volume.at(time));
        pan_gains(pan.at(time), l, r);
        l *= g;
        r *= g;
    };
    float l0, r0;
    gains(0, l0, r0);
    for (int i = 0; i < frames; i += kGainStep) {
        const int n = std::min(kGainStep, frames - i);
        float l1 = l0, r1 = r0;
        if (volume.animated() || pan.animated())
            gains(i + n, l1, r1);
        for (int k = 0; k < n; ++k) {
            const float t = float(k) / float(n);
            out[(i + k) * 2] *= l0 + (l1 - l0) * t;
            out[(i + k) * 2 + 1] *= r0 + (r1 - r0) * t;
        }
        l0 = l1;
        r0 = r1;
    }
}

void AudioMix::sequence(const Run &run, const Sequence &q, std::int64_t from, int frames, float *out, qint64 only,
                        const ChannelMap *ways)
{
    std::memset(out, 0, std::size_t(frames) * 8);
    /* All the tracks it names are gone: as if nothing had been chosen. */
    if (ways && std::none_of(std::begin(ways->sides), std::end(ways->sides), [&](const QList<ChannelRef> &side) {
            return std::any_of(side.begin(), side.end(), [&](const ChannelRef &ref) { return !ref.stream || q.track(ref.stream); });
        }))
        ways = nullptr;
    const bool solo = std::any_of(q.tracks.cbegin(), q.tracks.cend(), [](const Track &t) { return !t.video && t.solo; });
    const std::int64_t end = from + frames;
    const auto sample = [&](qint64 frame) { return std::int64_t(std::llround(q.rate.seconds(frame) * kSampleRate)); };
    std::vector<float> row, one(std::size_t(frames) * 2);
    for (const Track &track : q.tracks) {
        if (track.video || (only && track.id != only))
            continue;
        const bool heard = only || (!track.mute && (!solo || track.solo));
        row.assign(std::size_t(frames) * 2, 0.0f);
        bool any = false;
        for (const Clip &c : track.clips) {
            if (!heard)
                break;
            const Transition *in = nullptr, *tail = nullptr;
            for (const Transition &x : track.transitions) {
                if (x.right == c.id)
                    in = &x;
                if (x.left == c.id)
                    tail = &x;
            }
            const std::int64_t start = sample(in ? in->start() : c.start), stop = sample(tail ? tail->end() : c.end());
            const std::int64_t a = std::max(from, start), b = std::min(end, stop);
            if (a >= b)
                continue;
            any = true;
            const int count = int(b - a);
            float *to = one.data();
            clip(run, q, c, a, count, to);
            const auto shape = [&](const Transition &x, bool rising) {
                const std::int64_t s0 = sample(x.start()), s1 = sample(x.end());
                for (std::int64_t i = std::max(a, s0); i < std::min(b, s1); ++i) {
                    const double t = x.through((double(i - s0) + 0.5) / double(s1 - s0));
                    const float g = fade(x.kind, rising ? t : 1.0 - t);
                    to[(i - a) * 2] *= g;
                    to[(i - a) * 2 + 1] *= g;
                }
            };
            if (in)
                shape(*in, true);
            if (tail)
                shape(*tail, false);
            for (int i = 0; i < count * 2; ++i)
                row[std::size_t(a - from) * 2 + std::size_t(i)] += to[i];
        }
        /* A track without sound still has the tail of its effects. */
        if (!track.effects.isEmpty() && heard) {
            filter(run, QStringLiteral("track ") + run.prefix + QString::number(track.id), track.effects,
                   double(from) / kSampleRate, from, frames, row.data());
            any = true;
        }
        float l, r;
        pan_gains(track.pan, l, r);
        const float g = gain_of(track.volume);
        /* How much of its left and right goes to each side. */
        float part[2][2] = {{1, 0}, {0, 1}};
        for (int side = 0; ways && side < 2; ++side) {
            bool side_of[2] = {};
            for (const ChannelRef &ref : ways->sides[side])
                if ((!ref.stream || ref.stream == track.id) && ref.channel < 2)
                    side_of[ref.channel] = true;
            const float each = side_of[0] && side_of[1] ? 0.5f : 1.0f;
            part[side][0] = side_of[0] ? each : 0;
            part[side][1] = side_of[1] ? each : 0;
        }
        Peak peak;
        if (any)
            for (int i = 0; i < frames; ++i) {
                const float x = row[std::size_t(i) * 2] * l * g, y = row[std::size_t(i) * 2 + 1] * r * g;
                peak.left = std::max(peak.left, std::abs(x));
                peak.right = std::max(peak.right, std::abs(y));
                out[i * 2] += x * part[0][0] + y * part[0][1];
                out[i * 2 + 1] += x * part[1][0] + y * part[1][1];
            }
        if (!run.depth)
            m_peaks[track.id] = peak;
    }
    if (only)
        return;
    if (!q.effects.isEmpty())
        filter(run, QStringLiteral("master ") + run.prefix + q.id, q.effects, double(from) / kSampleRate, from, frames, out);
    const float g = gain_of(q.volume);
    Peak peak;
    for (int i = 0; i < frames; ++i) {
        out[i * 2] *= g;
        out[i * 2 + 1] *= g;
        peak.left = std::max(peak.left, std::abs(out[i * 2]));
        peak.right = std::max(peak.right, std::abs(out[i * 2 + 1]));
    }
    if (!run.depth)
        m_peaks[0] = peak;
}

void AudioMix::mix(const Project &project, const QString &id, std::int64_t from, int frames, float *out, bool exact)
{
    ++m_block;
    if (const Sequence *q = project.sequence(id))
        sequence({project, exact, 0, {}}, *q, from, frames, out);
    else
        std::memset(out, 0, std::size_t(frames) * 8);
    std::erase_if(m_chains, [&](const auto &c) { return c.second.used + 500 < m_block; });
    std::erase_if(m_stretches, [&](const auto &s) { return s.second.used + 500 < m_block; });
}

void AudioMix::mixMedia(const Project &project, const QString &id, double from, int frames, float *out, bool exact)
{
    ++m_block;
    m_peaks.clear();
    Clip clip;
    if (const MediaItem *item = project.item(id))
        media({project, exact, 0, QStringLiteral("source ")}, *item, clip, from * kSampleRate, 1.0, frames, out);
    else
        std::memset(out, 0, std::size_t(frames) * 8);
    Peak peak;
    for (int i = 0; i < frames; ++i) {
        peak.left = std::max(peak.left, std::abs(out[i * 2]));
        peak.right = std::max(peak.right, std::abs(out[i * 2 + 1]));
    }
    m_peaks[0] = peak;
}

} // namespace flux::vision
