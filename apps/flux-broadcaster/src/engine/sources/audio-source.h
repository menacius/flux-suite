#pragma once

/* A source that only makes sound: a recording device (microphone, line in),
 * what a playback device plays (desktop audio), or what one application
 * plays (by its executable, through process loopback). It has no picture;
 * its layers draw nothing, and its sound is heard while it is in the
 * program, like any source's. */

#include "source.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

/* Applications that can be heard: the programs with a visible window,
 * by executable name ("spotify.exe"), with a label for the list. */
struct AudioApplication {
    std::string executable;
    std::string label;
};
std::vector<AudioApplication> list_audio_applications();

class AudioSource final : public Source {
public:
    /* device: the endpoint id, "" for the system default; "tone" makes the
     * test tone (a beep a second, with the test pattern's flash). For
     * AudioApplication, the executable name. An ASIO driver is "asio:" and
     * its class id, with the channels to take (media::AsioInput). */
    AudioSource(SourceKind kind, const std::string &device, const std::string &asioChannels = "1-2");
    ~AudioSource() override;

    SourceKind kind() const override { return m_kind; }
    bool addToGraph(SourceFrameContext &, SourcePicture &) override { return false; }
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override { return m_input; }

private:
    /* AudioApplication: finds the process again when it closes and opens. */
    void watch();

    SourceKind m_kind;
    std::string m_executable;
    std::shared_ptr<media::AudioInput> m_input;
    std::shared_ptr<media::SwitchableInput> m_application;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    std::atomic<std::uint32_t> m_process{0};
};

} // namespace flux::broadcaster::engine
