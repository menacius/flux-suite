#include "output-manager.h"

#include "../engine.h"
#include "media-clock.h"
#include "audio-monitor.h"
#include "virtual-camera.h"

#include <algorithm>
#include <cstdio>
#include <tuple>

namespace flux::broadcaster::media {

struct OutputManager::Group {
    /* What makes two outputs share this encode. */
    VideoEncoderSettings video;
    std::string audioCodec;
    std::uint32_t audioBitrateKbps = 0;
    std::uint32_t audioTracks = 1;

    std::shared_ptr<VideoEncoder> encoder;
    std::vector<std::unique_ptr<AudioEncoder>> audio; /* one a track */
    std::vector<int> audioListeners;

    std::vector<StreamInfo> audioInfo() const
    {
        std::vector<StreamInfo> list;
        int bit = 0;
        for (const auto &encoder : audio) {
            while (bit < kAudioTracks && !(audioTracks & (1u << bit)))
                ++bit;
            list.push_back(encoder->info());
            list.back().title = "Track " + std::to_string(++bit);
        }
        return list;
    }

    std::mutex mutex; /* members and origin; taken by the encoder threads */
    bool haveOrigin = false;
    struct Member {
        OutputKind kind = OutputKind::Stream;
        std::shared_ptr<Muxer> muxer;
        std::shared_ptr<ReplayBuffer> replay;
        double startedAt = 0;
        std::uint64_t repeatedAtStart = 0;
        bool paused = false;
        double pausedAt = 0, pausedTotal = 0;
    };
    std::map<std::string, Member> members;

    bool matches(const VideoEncoderSettings &v, const std::string &codec, std::uint32_t bitrate,
                 std::uint32_t tracks) const
    {
        return video == v && audioCodec == codec && audioBitrateKbps == bitrate && audioTracks == tracks;
    }

    void dispatch(const PacketPtr &packet)
    {
        std::vector<std::shared_ptr<Muxer>> muxers;
        std::vector<std::shared_ptr<ReplayBuffer>> replays;
        {
            std::lock_guard lock(mutex);
            if (packet->type == MediaType::Video && !haveOrigin && !audio.empty()) {
                /* Time zero for audio: when video frame 0 was (or would have been). */
                for (const auto &track : audio)
                    track->setOrigin(packet->time - double(packet->pts) * video.fpsDen / video.fpsNum);
                haveOrigin = true;
            }
            for (const auto &[id, member] : members) {
                if (member.muxer)
                    muxers.push_back(member.muxer);
                if (member.replay)
                    replays.push_back(member.replay);
            }
        }
        for (const auto &muxer : muxers)
            muxer->push(packet);
        for (const auto &replay : replays)
            replay->push(packet);
    }
};

OutputManager::OutputManager(engine::Engine &engine) : m_engine(engine), m_mixer(std::make_unique<AudioMixer>()) {}

OutputManager::~OutputManager()
{
    stopAll();
    stopVirtualCamera();
    m_mixer.reset();
}

void OutputManager::updateSinks()
{
    std::vector<std::shared_ptr<VideoFrameSink>> sinks;
    for (const auto &group : m_groups)
        sinks.push_back(group->encoder);
    sinks.insert(sinks.end(), m_extraSinks.begin(), m_extraSinks.end());
    if (m_virtualCamera)
        sinks.push_back(m_virtualCamera);
    m_engine.setVideoSinks(std::move(sinks));
}

void OutputManager::setExtraSinks(std::vector<std::shared_ptr<VideoFrameSink>> sinks)
{
    std::lock_guard control(m_mutex);
    m_extraSinks = std::move(sinks);
    updateSinks();
}

bool OutputManager::startVirtualCamera(std::string &error)
{
    std::lock_guard control(m_mutex);
    if (m_virtualCamera)
        return true;
    if (!install_virtual_camera(error))
        return false;
    const engine::Canvas canvas = m_engine.canvas();
    try {
        m_virtualCamera = VirtualCameraSink::create(m_engine.context(), canvas.width, canvas.height, canvas.fps);
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
    updateSinks();
    m_virtualCameraAudio = VirtualCameraAudio::create();
    tapVirtualCamera();
    return true;
}

void OutputManager::setVirtualCameraOutput(const std::string &device)
{
    std::lock_guard control(m_mutex);
    if (device == m_virtualCameraOutput)
        return;
    m_virtualCameraOutput = device;
    if (m_virtualCamera)
        tapVirtualCamera();
}

/* m_mutex held. The tap is the master as the outputs hear it. */
void OutputManager::tapVirtualCamera()
{
    if (m_virtualCameraTap)
        m_mixer->removeTap(m_virtualCameraTap);
    m_virtualCameraTap = 0;
    std::shared_ptr<AudioMonitor> output;
    if (!m_virtualCameraOutput.empty())
        output = std::make_shared<AudioMonitor>(m_virtualCameraOutput);
    if (!m_virtualCameraAudio && !output)
        return;
    m_virtualCameraTap = m_mixer->addTap({}, [audio = m_virtualCameraAudio, output](const float *samples,
                                                                                    std::uint32_t frames, double) {
        if (audio)
            audio->push(samples, frames);
        if (output)
            output->push(samples, frames);
    });
}

void OutputManager::stopVirtualCamera()
{
    std::shared_ptr<VideoFrameSink> camera;
    {
        std::lock_guard control(m_mutex);
        camera = std::move(m_virtualCamera);
        m_virtualCamera.reset();
        if (m_virtualCameraTap)
            m_mixer->removeTap(m_virtualCameraTap);
        m_virtualCameraTap = 0;
        m_virtualCameraAudio.reset();
        if (camera)
            updateSinks(); /* returns once the engine let go of it */
    }
}

bool OutputManager::virtualCameraActive() const
{
    std::lock_guard control(m_mutex);
    return m_virtualCamera != nullptr;
}

std::string OutputManager::encoderLabel(const VideoEncoderSettings &v, const std::string &encoder)
{
    const std::string codec = v.codec == "hevc" ? "HEVC" : v.codec == "av1" ? "AV1" : "H.264";
    const char *color = v.color == VideoColor::Pq ? " · HDR PQ" : v.color == VideoColor::Hlg ? " · HDR HLG"
                        : v.color == VideoColor::Sdr10 ? " · 10-bit" : "";
    char text[160];
    if (v.rateControl == "cqp")
        std::snprintf(text, sizeof(text), "%s %s%s · %u×%u · CQ %u · P%d", encoder.c_str(), codec.c_str(), color,
                      v.width, v.height, v.cq, v.preset);
    else
        std::snprintf(text, sizeof(text), "%s %s%s · %u×%u · %u kbps %s · P%d", encoder.c_str(), codec.c_str(),
                      color, v.width, v.height, v.bitrateKbps, v.rateControl == "vbr" ? "VBR" : "CBR", v.preset);
    return text;
}

std::shared_ptr<OutputManager::Group> OutputManager::startGroup(const OutputConfig &config, std::string &error)
{
    auto group = std::make_shared<Group>();
    group->video = config.video;
    group->audioCodec = config.audioCodec;
    group->audioBitrateKbps = config.audioBitrateKbps;
    group->audioTracks = config.audioTracks & kAllAudioTracks ? config.audioTracks & kAllAudioTracks : 1u;
    Group *raw = group.get();
    try {
        for (int track = 0; track < kAudioTracks; ++track)
            if (group->audioTracks & (1u << track))
                group->audio.push_back(std::make_unique<AudioEncoder>(
                    config.audioCodec, config.audioBitrateKbps, [raw](const PacketPtr &p) { raw->dispatch(p); },
                    int(group->audio.size())));
        group->encoder = create_video_encoder(m_engine.context(), config.video,
                                              [raw](const PacketPtr &p) { raw->dispatch(p); });
    } catch (const std::exception &e) {
        error = e.what();
        return nullptr;
    }
    std::size_t stream = 0;
    for (int track = 0; track < kAudioTracks; ++track) {
        if (!(group->audioTracks & (1u << track)))
            continue;
        AudioEncoder *audio = group->audio[stream++].get();
        group->audioListeners.push_back(m_mixer->addListener(
            [audio](const float *samples, std::uint32_t frames, double time) { audio->push(samples, frames, time); },
            track));
    }
    return group;
}

void OutputManager::stopGroup(const std::shared_ptr<Group> &group)
{
    /* The engine has let go of the encoder (updateSinks waited); then the
     * mixer lets go of the audio encoder. */
    for (const int listener : group->audioListeners)
        m_mixer->removeListener(listener);
    group->audioListeners.clear();
    group->encoder.reset();
    group->audio.clear();
}

bool OutputManager::start(const std::string &id, const OutputConfig &requested, std::string &error)
{
    std::lock_guard control(m_mutex);
    for (const auto &group : m_groups) {
        std::lock_guard lock(group->mutex);
        if (group->members.count(id))
            return true;
    }

    /* Size and rate: the feed's own size unless one is set, always even;
     * the canvas's frame rate. */
    OutputConfig config = requested;
    VideoEncoderSettings &v = config.video;
    const engine::Canvas canvas = m_engine.canvas();
    if (v.width == 0 || v.height == 0) {
        auto [w, h] = m_engine.feedSize(v.feed);
        if (w == 0 || h == 0)
            std::tie(w, h) = std::pair{canvas.width, canvas.height};
        v.width = w;
        v.height = h;
    }
    v.width = std::clamp<std::uint32_t>(v.width & ~1u, 64, 8192);
    v.height = std::clamp<std::uint32_t>(v.height & ~1u, 64, 8192);
    v.fpsNum = canvas.fps;
    v.fpsDen = 1;

    std::shared_ptr<Group> group;
    for (const auto &candidate : m_groups)
        if (candidate->matches(v, config.audioCodec, config.audioBitrateKbps,
                               config.audioTracks & kAllAudioTracks ? config.audioTracks & kAllAudioTracks : 1u))
            group = candidate;
    const bool created = !group;
    if (created) {
        group = startGroup(config, error);
        if (!group)
            return false;
    }

    Group::Member member;
    member.kind = config.kind;
    member.startedAt = now_seconds();
    member.repeatedAtStart = group->encoder->stats().repeated;
    if (config.kind == OutputKind::Replay) {
        member.replay =
            std::make_shared<ReplayBuffer>(config.replaySeconds, group->encoder->info(), group->audioInfo());
        group->encoder->requestKeyframe();
    } else {
        VideoEncoder *encoder = group->encoder.get();
        member.muxer = std::make_shared<Muxer>(config.target, group->encoder->info(), group->audioInfo(),
                                               [encoder] { encoder->requestKeyframe(); });
    }
    {
        std::lock_guard lock(group->mutex);
        group->members[id] = std::move(member);
    }
    if (created) {
        m_groups.push_back(group);
        updateSinks();
    }
    return true;
}

void OutputManager::stop(const std::string &id)
{
    std::shared_ptr<Group> emptied;
    Group::Member member;
    {
        std::lock_guard control(m_mutex);
        for (auto it = m_groups.begin(); it != m_groups.end(); ++it) {
            std::shared_ptr<Group> group = *it;
            bool empty = false;
            {
                std::lock_guard lock(group->mutex);
                const auto found = group->members.find(id);
                if (found == group->members.end())
                    continue;
                member = std::move(found->second);
                group->members.erase(found);
                empty = group->members.empty();
            }
            if (empty) {
                m_groups.erase(it);
                updateSinks();
                emptied = group;
            }
            break;
        }
    }
    /* Finishes the file or closes the connection, outside the lock. */
    member.muxer.reset();
    member.replay.reset();
    if (emptied)
        stopGroup(emptied);
}

void OutputManager::stopAll()
{
    std::vector<std::string> ids;
    {
        std::lock_guard control(m_mutex);
        for (const auto &group : m_groups) {
            std::lock_guard lock(group->mutex);
            for (const auto &[id, member] : group->members)
                ids.push_back(id);
        }
    }
    for (const std::string &id : ids)
        stop(id);
}

void OutputManager::setPaused(const std::string &id, bool paused)
{
    std::lock_guard control(m_mutex);
    for (const auto &group : m_groups) {
        std::lock_guard lock(group->mutex);
        const auto found = group->members.find(id);
        if (found == group->members.end())
            continue;
        Group::Member &member = found->second;
        if (member.kind != OutputKind::Record || !member.muxer || member.paused == paused)
            return;
        member.paused = paused;
        if (paused) {
            member.pausedAt = now_seconds();
            member.muxer->pause();
        } else {
            member.pausedTotal += now_seconds() - member.pausedAt;
            member.muxer->resume();
        }
        return;
    }
}

void OutputManager::reconnect(const std::string &id)
{
    std::lock_guard control(m_mutex);
    for (const auto &group : m_groups) {
        std::lock_guard lock(group->mutex);
        const auto found = group->members.find(id);
        if (found != group->members.end() && found->second.muxer)
            found->second.muxer->reconnect();
    }
}

bool OutputManager::active(const std::string &id) const
{
    std::lock_guard control(m_mutex);
    for (const auto &group : m_groups) {
        std::lock_guard lock(group->mutex);
        if (group->members.count(id))
            return true;
    }
    return false;
}

OutputStatus OutputManager::status(const std::string &id) const
{
    std::lock_guard control(m_mutex);
    OutputStatus status;
    for (std::size_t index = 0; index < m_groups.size(); ++index) {
        const auto &group = m_groups[index];
        std::lock_guard lock(group->mutex);
        const auto found = group->members.find(id);
        if (found == group->members.end())
            continue;
        const Group::Member &member = found->second;
        status.active = true;
        status.kind = member.kind;
        status.startedAt = member.startedAt;
        status.encode = int(index);
        status.repeated = group->encoder->stats().repeated - member.repeatedAtStart;
        status.audioTracks = group->audioTracks;
        status.paused = member.paused;
        status.pausedSeconds = member.pausedTotal + (member.paused ? now_seconds() - member.pausedAt : 0.0);
        if (member.muxer) {
            status.target = member.muxer->settings();
            status.stats = member.muxer->stats();
        } else if (member.replay) {
            status.stats = member.replay->stats();
            status.lastSaved = member.replay->lastSaved();
        }
        break;
    }
    return status;
}

std::vector<EncodeInfo> OutputManager::encodes() const
{
    std::lock_guard control(m_mutex);
    std::vector<EncodeInfo> list;
    for (const auto &group : m_groups) {
        EncodeInfo info;
        info.label = encoderLabel(group->video, group->encoder->name());
        info.feed = group->video.feed;
        info.width = group->video.width;
        info.height = group->video.height;
        info.stats = group->encoder ? group->encoder->stats() : VideoEncoderStats{};
        std::lock_guard lock(group->mutex);
        for (const auto &[id, member] : group->members)
            info.outputs.push_back(id);
        list.push_back(std::move(info));
    }
    return list;
}

bool OutputManager::encoding() const
{
    std::lock_guard control(m_mutex);
    return !m_groups.empty();
}

bool OutputManager::saveReplay(const std::string &id, const MuxerSettings &target, std::string &error)
{
    std::shared_ptr<ReplayBuffer> replay;
    {
        std::lock_guard control(m_mutex);
        for (const auto &group : m_groups) {
            std::lock_guard lock(group->mutex);
            const auto found = group->members.find(id);
            if (found != group->members.end())
                replay = found->second.replay;
        }
    }
    if (!replay) {
        error = "The replay buffer is not running";
        return false;
    }
    return replay->save(target, error);
}

} // namespace flux::broadcaster::media
