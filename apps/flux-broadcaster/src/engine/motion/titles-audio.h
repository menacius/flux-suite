#pragma once

/* The audio of Flux Motion titles, as one mixer input ("Flux Motion titles").
 *
 * Each attached title brings a shared-memory ring from the title server
 * (title-audio-ring.h). A thread here reads every ring every 5 ms onto the
 * media clock; the mixer hears the sum of the titles that are in the program
 * (the engine sets that per title every frame), as OBS mixes the sources of
 * its program scene. One instance for the process. */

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

class TitlesAudioInput final : public media::AudioInput {
public:
    static std::shared_ptr<TitlesAudioInput> instance();
    ~TitlesAudioInput() override;

    /* Maps a title's ring (our handle; closed here). Returns the switch for
     * "in the program", false at first; null when the mapping is not a
     * ring of this version. */
    std::shared_ptr<std::atomic<bool>> add(const std::string &key, HANDLE mapping);
    void remove(const std::string &key);

    void read(double start, std::uint32_t frames, float *out) override;
    std::string status() const override;

private:
    TitlesAudioInput();
    void run();
    struct Ring;

    mutable std::mutex m_mutex;
    std::map<std::string, std::shared_ptr<Ring>> m_rings;
    std::vector<float> m_scratch;
    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
};

} // namespace flux::broadcaster::engine
