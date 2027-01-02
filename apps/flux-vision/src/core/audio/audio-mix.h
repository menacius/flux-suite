#pragma once

/* The sound of a sequence, any part of it. Blocks asked for one after the
 * other go on where the last one ended (filters keep their state); after a
 * jump they start afresh. The same for playing and for export. */

#include "../model/project.h"
#include "audio-cache.h"

#include "engine/media/audio-filters.h"
#include "engine/media/time-stretch.h"

#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace flux::vision {

class AudioMix {
public:
    /* guest: one beside the player's, with its own instances of the VST3
     * plugins (see VstRack). */
    explicit AudioMix(std::shared_ptr<AudioCache> cache, bool guest = false);
    ~AudioMix();
    AudioMix(const AudioMix &) = delete;
    AudioMix &operator=(const AudioMix &) = delete;

    /* Where a title's own sound is (a WAV file), for one that is there until
     * that second; or nothing. */
    using TitleSound = std::function<QString(const MediaItem &item, double until, bool exact)>;
    void setTitleSound(TitleSound sound) { m_titleSound = std::move(sound); }

    /* Told of the files an exact mix waits for; it can give them up. */
    void setWaiting(AudioCache::Waiting waiting) { m_waiting = std::move(waiting); }

    /* exact: waits for the files that are not read yet. */
    void mix(const Project &project, const QString &sequence, std::int64_t from, int frames, float *out, bool exact);
    /* One media item by itself (the source monitor). */
    void mixMedia(const Project &project, const QString &item, double from, int frames, float *out, bool exact);

    /* The loudest sample of the last block: of each track (by id), and of the
     * master (0). Left, right; 1 is full scale. */
    struct Peak {
        float left = 0, right = 0;
    };
    const std::map<qint64, Peak> &peaks() const { return m_peaks; }
    void reset();

    /* The gain of a transition's incoming clip, t from 0 to 1. */
    static float fade(const QString &kind, double t);

private:
    struct Chain {
        std::unique_ptr<broadcaster::media::AudioFilterChain> chain;
        std::vector<broadcaster::media::AudioFilterSpec> specs;
        std::int64_t next = -1;
        std::uint64_t used = 0;
        std::uint64_t arrivals = 0; /* of VST3 plugins, when it was made */
        bool waiting = false;       /* for one of them */
    };
    struct Stretch {
        broadcaster::media::TimeStretch stretch;
        std::vector<float> ready; /* made, not yet played */
        double source = 0;        /* the next sample of the media it takes */
        double speed = 1;
        std::int64_t next = -1;
        std::uint64_t used = 0;
    };
    struct Run {
        const Project &project;
        bool exact;
        int depth;
        QString prefix;
        double until = 0; /* of the title being read */
        const ChannelMap *files = nullptr; /* what is heard of the files right in it */
    };
    /* only: one track by itself, whatever is muted (the sound of a camera).
     * ways: which side of each track goes where. */
    void sequence(const Run &run, const Sequence &q, std::int64_t from, int frames, float *out, qint64 only = 0,
                  const ChannelMap *ways = nullptr);
    void clip(const Run &run, const Sequence &q, const Clip &clip, std::int64_t from, int frames, float *out);
    /* `frames` samples of a media item from a time on, `step` of its samples
     * apart. */
    void media(const Run &run, const MediaItem &item, const Clip &clip, double from, double step, int frames,
               float *out);
    void filter(const Run &run, const QString &key, const QList<Effect> &effects, double time, std::int64_t from, int frames,
                float *samples);

    const std::string m_name;
    std::shared_ptr<AudioCache> m_cache;
    TitleSound m_titleSound;
    AudioCache::Waiting m_waiting;
    std::map<QString, Chain> m_chains;
    std::map<QString, Stretch> m_stretches;
    std::map<qint64, Peak> m_peaks;
    std::uint64_t m_block = 0;
};

} // namespace flux::vision
