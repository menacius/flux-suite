#pragma once

/* Outputs and the encoders they share.
 *
 * The first output to start brings up one video encoder (NVENC, fed by the
 * engine) and one AAC encoder (fed by the mixer); every output then muxes
 * the same packets, so streaming and recording together cost one encode.
 * The last output to stop shuts the encoders down. Video and audio share
 * time zero: the media clock time of the first encoded frame. */

#include "aac-encoder.h"
#include "audio-mixer.h"
#include "muxer.h"
#include "nvenc-encoder.h"

#include <array>
#include <memory>
#include <mutex>

namespace flux::broadcaster::engine {
class Engine;
}

namespace flux::broadcaster::media {

enum class OutputKind { Stream = 0, Record = 1 };

struct EncoderSettings {
    VideoEncoderSettings video; /* size and rate are the canvas's */
    std::uint32_t audioBitrateKbps = 160;
};

struct OutputStatus {
    bool active = false;
    MuxerSettings target;
    MuxerStats stats;
    double startedAt = 0; /* media clock */
};

class OutputManager {
public:
    explicit OutputManager(engine::Engine &engine);
    ~OutputManager();

    OutputManager(const OutputManager &) = delete;
    OutputManager &operator=(const OutputManager &) = delete;

    AudioMixer &mixer() { return *m_mixer; }

    /* Starts an output. When encoders are already running for another
     * output, their settings stay as they are. Returns false and sets error
     * when the encoders cannot start. */
    bool start(OutputKind kind, const MuxerSettings &target, const EncoderSettings &settings, std::string &error);
    void stop(OutputKind kind);
    void stopAll();

    OutputStatus status(OutputKind kind) const;
    bool encoding() const;
    VideoEncoderStats videoStats() const;
    std::string encoderLabel() const;

private:
    bool startEncoders(const EncoderSettings &settings, std::string &error);
    void stopEncoders();
    void dispatch(const PacketPtr &packet);

    engine::Engine &m_engine;
    std::unique_ptr<AudioMixer> m_mixer;

    mutable std::mutex m_controlMutex; /* start/stop */
    std::shared_ptr<NvencEncoder> m_video;
    std::unique_ptr<AacEncoder> m_audio;
    int m_audioListener = 0;
    EncoderSettings m_running;

    mutable std::mutex m_dispatchMutex;
    std::array<std::shared_ptr<Muxer>, 2> m_muxers;
    std::array<double, 2> m_startedAt{};
    bool m_haveOrigin = false;
};

} // namespace flux::broadcaster::media
