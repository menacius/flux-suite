#pragma once

/* Outputs and the encodes they share.
 *
 * An output is a stream, a recording or a replay buffer of one feed (a
 * canvas, or one source for an ISO recording). Outputs whose feed, size and
 * encoder settings are the same share one encode: one video encoder and
 * one audio encoder, whose packets every output of the group muxes. The
 * first output of a group brings its encoders up; the last one to stop
 * shuts them down. Within a group, video and audio share time zero: the
 * media clock time of the group's first frame. */

#include "audio-encoder.h"
#include "audio-mixer.h"
#include "muxer.h"
#include "video-encoder.h"
#include "replay-buffer.h"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {
class Engine;
}

namespace flux::broadcaster::media {

enum class OutputKind { Stream = 0, Record = 1, Replay = 2 };

struct OutputConfig {
    OutputKind kind = OutputKind::Stream;
    MuxerSettings target;  /* stream and record; replay: the format of saves */
    VideoEncoderSettings video; /* feed and codec; size 0 x 0 means the feed's own, fps the canvas's */
    std::string audioCodec = "aac"; /* aac, opus (WHIP) */
    std::uint32_t audioBitrateKbps = 160;
    /* The mixer tracks it carries, an audio stream each: bit n is track
     * n + 1. */
    std::uint32_t audioTracks = 1;
    double replaySeconds = 30;
};

struct OutputStatus {
    bool active = false;
    OutputKind kind = OutputKind::Stream;
    MuxerSettings target;
    MuxerStats stats;
    double startedAt = 0; /* media clock */
    int encode = -1;      /* index into encodes() */
    std::string lastSaved; /* replay */
    std::uint32_t audioTracks = 1;
    /* Pictures repeated (see VideoEncoderStats) since the output started. */
    std::uint64_t repeated = 0;
    bool paused = false;       /* a recording on hold */
    double pausedSeconds = 0;  /* on hold since it started */
};

struct EncodeInfo {
    std::string label;
    VideoFeed feed;
    std::uint32_t width = 0, height = 0;
    VideoEncoderStats stats;
    std::vector<std::string> outputs;
};

class OutputManager {
public:
    explicit OutputManager(engine::Engine &engine);
    ~OutputManager();

    OutputManager(const OutputManager &) = delete;
    OutputManager &operator=(const OutputManager &) = delete;

    AudioMixer &mixer() { return *m_mixer; }

    /* Video sinks besides the encoders' (plugin captures). As
     * Engine::setVideoSinks, returns once removed ones are no longer used. */
    void setExtraSinks(std::vector<std::shared_ptr<VideoFrameSink>> sinks);

    /* The program of the main canvas as a camera of this computer, for other
     * programs (virtual-camera.h). False with error when it cannot start. */
    bool startVirtualCamera(std::string &error);
    /* The camera's sound also plays on this playback device (a virtual audio
     * cable, for programs that only take a microphone); empty: on none. */
    void setVirtualCameraOutput(const std::string &device);
    void stopVirtualCamera();
    bool virtualCameraActive() const;

    /* Starts output `id` (any string the caller keeps stable). It joins the
     * running encode with the same settings, or starts a new one. Returns
     * false and sets error when the encoders cannot start. */
    bool start(const std::string &id, const OutputConfig &config, std::string &error);
    void stop(const std::string &id);
    void stopAll();
    /* A recording that runs is put on hold, or goes on; nothing for the
     * other kinds. */
    void setPaused(const std::string &id, bool paused);
    /* A stream that runs drops its connection and opens it again. */
    void reconnect(const std::string &id);

    bool active(const std::string &id) const;
    OutputStatus status(const std::string &id) const;
    std::vector<EncodeInfo> encodes() const;
    bool encoding() const;

    /* Replay buffer `id`: writes the buffered seconds to target. */
    bool saveReplay(const std::string &id, const MuxerSettings &target, std::string &error);

    static std::string encoderLabel(const VideoEncoderSettings &video, const std::string &encoder);

private:
    struct Group;

    void updateSinks();
    std::shared_ptr<Group> startGroup(const OutputConfig &config, std::string &error);
    void stopGroup(const std::shared_ptr<Group> &group);

    engine::Engine &m_engine;
    std::unique_ptr<AudioMixer> m_mixer;

    mutable std::mutex m_mutex; /* groups and their membership */
    std::vector<std::shared_ptr<Group>> m_groups;
    std::vector<std::shared_ptr<VideoFrameSink>> m_extraSinks;
    std::shared_ptr<VideoFrameSink> m_virtualCamera;
    std::shared_ptr<class VirtualCameraAudio> m_virtualCameraAudio;
    int m_virtualCameraTap = 0;
    std::string m_virtualCameraOutput;
    void tapVirtualCamera();
};

} // namespace flux::broadcaster::media
