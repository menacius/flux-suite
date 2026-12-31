#pragma once

/* The audio of Flux Motion titles: each title source is its own mixer
 * channel, like any source with sound.
 *
 * Each attached title brings a shared-memory ring from the title server
 * (title-audio-ring.h). A thread here reads every ring every 5 ms onto the
 * media clock, into the title source's own input (TitleAudioBuffer); the
 * mixer hears it while the title is in the program. One hub for the
 * process. */

#include "../media/audio-input.h"

#include <Windows.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace flux::broadcaster::engine {

struct TitleAudioRing;

/* One title's samples on the media clock: the title source's audio(). */
class TitleAudioBuffer final : public media::AudioInput {
public:
    void add(const float *samples, std::uint32_t frames, double time) {
        setHasSound(true);
        push(samples, frames, time + m_delay.load());
    }
    /* Seconds the sound is held back, as the title's pictures are (one
     * tick; see title-source.h). Any thread. */
    void setDelay(double seconds) { m_delay.store(seconds); }
    TitleAudioBuffer() { setHasSound(false); }
    std::string status() const override { return m_attached.load() ? "Graphic audio" : "No graphic audio"; }
    void setAttached(bool on) { m_attached.store(on); }

private:
    std::atomic<bool> m_attached{false};
    std::atomic<double> m_delay{0.0};
};

class TitlesAudioHub {
public:
    static TitlesAudioHub &instance();
    ~TitlesAudioHub();

    /* Maps a title's ring (our handle; closed here) and feeds it into
     * buffer. False when the mapping is not a ring of this version. */
    bool add(const std::string &key, HANDLE mapping, std::shared_ptr<TitleAudioBuffer> buffer);
    void remove(const std::string &key);

private:
    TitlesAudioHub();
    void run();
    struct Ring;

    mutable std::mutex m_mutex;
    std::map<std::string, std::shared_ptr<Ring>> m_rings;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
};

} // namespace flux::broadcaster::engine
