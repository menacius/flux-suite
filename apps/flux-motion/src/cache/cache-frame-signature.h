/* Per-frame cache identity.
 *
 * A cached frame is addressed by what can influence its pixels, not by the
 * revision of the whole title: the title-wide settings, the layers that take
 * part at that time and, for animated properties, only the keyframes around that
 * time. An edit therefore changes the keys of the frames it can actually reach
 * and every other frame stays cached.
 *
 * Anything uncertain must be treated as relevant: a needless re-render is cheap,
 * a stale frame is not. */
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QHash>

#include <algorithm>
#include <memory>
#include <vector>

namespace fxm::cache_signature {

constexpr double kTimeEpsilon = 1e-6;

/* One keyframed property. */
struct Track {
    std::vector<double> times;
    std::vector<QByteArray> keys;   // everything stored on each keyframe
    std::vector<QByteArray> values; // the value of each keyframe alone
    std::vector<int> reach;         // extra neighbours an automatic key reads
    QByteArray fallback;            // discrete: value before the first key
    bool discrete = false;
    bool whole = false;             // roving keys or an independent clock
    bool title_clock = false;       // lights and cameras
};

/* Serialized bytes of one layer (or of the title-wide settings). Each track
 * state is inserted at its recorded offset, so a property that merely holds a
 * value hashes exactly like a property that was never animated. */
struct Chunk {
    QByteArray bytes;
    std::vector<std::pair<qsizetype, Track>> tracks;
    mutable QHash<QByteArray, QByteArray> digests;
};

struct LayerChunk {
    Chunk chunk;
    double in_time = 0.0;
    double out_time = 0.0;
    double hold_time = -1.0; // cue persistence samples one fixed time
    bool visible = true;
    bool always = false;     // lights and asset playback
    std::vector<int> references;
};

struct Source {
    Chunk global;
    std::vector<LayerChunk> layers;
    double margin = 0.0; // motion blur also reads neighbouring times
};

/* `origin` is the layer start that keyframe times count from. It is part of the
 * state only while the value really depends on the time ('S', 'D', 'R'), so a
 * held value survives moving the layer. */
inline void append_state(QByteArray &out, const Track &track,
                         double from, double to, double origin = 0.0)
{
    const size_t count = track.times.size();
    auto field = [&](char tag, const QByteArray &data) {
        const quint32 size = static_cast<quint32>(data.size());
        const double start = track.title_clock ? 0.0 : origin;
        out.append(tag);
        out.append(reinterpret_cast<const char *>(&start), sizeof(start));
        out.append(reinterpret_cast<const char *>(&size), sizeof(size));
        out.append(data);
    };
    if (!count) {
        out.append('H').append(track.fallback);
        return;
    }
    if (track.whole) {
        for (const QByteArray &key : track.keys)
            field('R', key);
        return;
    }
    if (track.discrete) {
        QByteArray value = track.fallback;
        size_t i = 0;
        for (; i < count && track.times[i] <= from + kTimeEpsilon; ++i)
            value = track.values[i];
        out.append('H').append(value);
        for (; i < count && track.times[i] <= to + kTimeEpsilon; ++i)
            field('D', track.keys[i]);
        return;
    }
    if (count == 1 || to <= track.times.front()) {
        out.append('H').append(track.values.front());
        return;
    }
    if (from >= track.times.back()) {
        out.append('H').append(track.values.back());
        return;
    }
    auto segment = [&](double time) {
        const auto after = std::upper_bound(track.times.begin(),
                                            track.times.end(), time);
        const auto index = std::distance(track.times.begin(), after) - 1;
        return static_cast<size_t>(std::clamp<std::ptrdiff_t>(
            index, 0, static_cast<std::ptrdiff_t>(count) - 2));
    };
    size_t first = count - 1;
    size_t last = 0;
    const size_t high = segment(to);
    for (size_t s = segment(from); s <= high; ++s) {
        /* A segment reads its two keys; automatic tangents also read around
         * them. */
        const size_t reach = track.reach.size() == count
            ? static_cast<size_t>(std::max(track.reach[s], track.reach[s + 1]))
            : 2;
        first = std::min(first, s > reach ? s - reach : 0);
        last = std::max(last, std::min(count - 1, s + 1 + reach));
    }
    for (size_t i = first; i <= last; ++i)
        field('S', track.keys[i]);
}

inline QByteArray chunk_digest(const Chunk &chunk, double local_time,
                               double title_time, double margin,
                               double origin = 0.0)
{
    QByteArray states;
    std::vector<qsizetype> ends;
    ends.reserve(chunk.tracks.size());
    for (const auto &entry : chunk.tracks) {
        const double time = entry.second.title_clock ? title_time : local_time;
        append_state(states, entry.second, time - margin, time + margin, origin);
        ends.push_back(states.size());
    }
    const auto known = chunk.digests.constFind(states);
    if (known != chunk.digests.cend())
        return known.value();

    QCryptographicHash hash(QCryptographicHash::Sha1);
    qsizetype byte_start = 0;
    qsizetype state_start = 0;
    for (size_t i = 0; i < chunk.tracks.size(); ++i) {
        const qsizetype offset = chunk.tracks[i].first;
        hash.addData(chunk.bytes.mid(byte_start, offset - byte_start));
        hash.addData(states.mid(state_start, ends[i] - state_start));
        byte_start = offset;
        state_start = ends[i];
    }
    hash.addData(chunk.bytes.mid(byte_start));
    const QByteArray digest = hash.result();
    chunk.digests.insert(states, digest);
    return digest;
}

inline QByteArray frame_digest(const Source &source, double time)
{
    const size_t count = source.layers.size();
    std::vector<char> included(count, 0);
    std::vector<int> pending;
    auto sample_time = [&](const LayerChunk &layer) {
        return layer.hold_time >= 0.0 ? layer.hold_time : time;
    };
    for (size_t i = 0; i < count; ++i) {
        const LayerChunk &layer = source.layers[i];
        const double sample = sample_time(layer);
        if (layer.always ||
            (layer.visible &&
             sample >= layer.in_time - source.margin - kTimeEpsilon &&
             sample <= layer.out_time + source.margin + kTimeEpsilon)) {
            included[i] = 1;
            pending.push_back(static_cast<int>(i));
        }
    }
    /* Parents, mattes, paths and effect sources matter even while they are
     * hidden or outside their own time range. */
    while (!pending.empty()) {
        const int index = pending.back();
        pending.pop_back();
        for (int reference : source.layers[index].references) {
            if (!included[reference]) {
                included[reference] = 1;
                pending.push_back(reference);
            }
        }
    }

    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(chunk_digest(source.global, time, time, source.margin));
    for (size_t i = 0; i < count; ++i) {
        if (!included[i])
            continue;
        const LayerChunk &layer = source.layers[i];
        const double sample = sample_time(layer);
        /* Both inclusive and exclusive edges, so a trim that lands exactly on
         * this frame is never mistaken for no change. */
        const char activity = static_cast<char>(
            (sample >= layer.in_time - kTimeEpsilon ? 1 : 0) |
            (sample > layer.in_time + kTimeEpsilon ? 2 : 0) |
            (sample <= layer.out_time + kTimeEpsilon ? 4 : 0) |
            (sample < layer.out_time - kTimeEpsilon ? 8 : 0));
        hash.addData(QByteArray(1, activity));
        hash.addData(chunk_digest(layer.chunk,
                                  std::max(0.0, sample - layer.in_time),
                                  time, source.margin, layer.in_time));
    }
    return hash.result();
}

} // namespace fxm::cache_signature
