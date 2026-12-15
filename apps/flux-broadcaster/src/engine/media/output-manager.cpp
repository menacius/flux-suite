#include "output-manager.h"

#include "../engine.h"
#include "media-clock.h"

#include <cstdio>

namespace flux::broadcaster::media {

OutputManager::OutputManager(engine::Engine &engine) : m_engine(engine), m_mixer(std::make_unique<AudioMixer>()) {}

OutputManager::~OutputManager()
{
    stopAll();
    m_mixer.reset();
}

bool OutputManager::startEncoders(const EncoderSettings &settings, std::string &error)
{
    const engine::Canvas canvas = m_engine.canvas();
    EncoderSettings actual = settings;
    actual.video.width = canvas.width;
    actual.video.height = canvas.height;
    actual.video.fpsNum = canvas.fps;
    actual.video.fpsDen = 1;
    try {
        m_haveOrigin = false;
        m_audio = std::make_unique<AacEncoder>(actual.audioBitrateKbps, [this](const PacketPtr &p) { dispatch(p); });
        m_audioListener = m_mixer->addListener([this](const float *samples, std::uint32_t frames, double time) {
            m_audio->push(samples, frames, time);
        });
        m_video = std::make_shared<NvencEncoder>(m_engine.context(), actual.video,
                                                 [this](const PacketPtr &p) { dispatch(p); });
    } catch (const std::exception &e) {
        error = e.what();
        stopEncoders();
        return false;
    }
    m_running = actual;
    m_engine.setVideoSinks({m_video});
    return true;
}

void OutputManager::stopEncoders()
{
    /* The engine lets go of the encoder first, then the mixer. */
    m_engine.setVideoSinks({});
    if (m_audioListener) {
        m_mixer->removeListener(m_audioListener);
        m_audioListener = 0;
    }
    m_video.reset();
    m_audio.reset();
}

bool OutputManager::start(OutputKind kind, const MuxerSettings &target, const EncoderSettings &settings,
                          std::string &error)
{
    std::lock_guard control(m_controlMutex);
    const int index = int(kind);
    {
        std::lock_guard lock(m_dispatchMutex);
        if (m_muxers[index])
            return true;
    }
    if (!m_video && !startEncoders(settings, error))
        return false;

    NvencEncoder *video = m_video.get();
    auto muxer = std::make_shared<Muxer>(target, m_video->info(), m_audio->info(), [video] { video->requestKeyframe(); });
    std::lock_guard lock(m_dispatchMutex);
    m_muxers[index] = std::move(muxer);
    m_startedAt[index] = now_seconds();
    return true;
}

void OutputManager::stop(OutputKind kind)
{
    std::lock_guard control(m_controlMutex);
    std::shared_ptr<Muxer> muxer;
    bool any = false;
    {
        std::lock_guard lock(m_dispatchMutex);
        muxer = std::move(m_muxers[int(kind)]);
        for (const auto &other : m_muxers)
            any = any || other;
    }
    muxer.reset(); /* finishes the file or closes the connection */
    if (!any)
        stopEncoders();
}

void OutputManager::stopAll()
{
    stop(OutputKind::Stream);
    stop(OutputKind::Record);
}

OutputStatus OutputManager::status(OutputKind kind) const
{
    std::lock_guard lock(m_dispatchMutex);
    OutputStatus status;
    const auto &muxer = m_muxers[int(kind)];
    if (muxer) {
        status.active = true;
        status.target = muxer->settings();
        status.stats = muxer->stats();
        status.startedAt = m_startedAt[int(kind)];
    }
    return status;
}

bool OutputManager::encoding() const
{
    std::lock_guard control(m_controlMutex);
    return m_video != nullptr;
}

VideoEncoderStats OutputManager::videoStats() const
{
    std::lock_guard control(m_controlMutex);
    return m_video ? m_video->stats() : VideoEncoderStats{};
}

std::string OutputManager::encoderLabel() const
{
    std::lock_guard control(m_controlMutex);
    if (!m_video)
        return {};
    const VideoEncoderSettings &v = m_running.video;
    std::string codec = v.codec == "hevc" ? "HEVC" : v.codec == "av1" ? "AV1" : "H.264";
    char text[160];
    if (v.rateControl == "cqp")
        std::snprintf(text, sizeof(text), "NVENC %s · CQ %u · P%d", codec.c_str(), v.cq, v.preset);
    else
        std::snprintf(text, sizeof(text), "NVENC %s · %u kbps %s · P%d", codec.c_str(), v.bitrateKbps,
                      v.rateControl == "vbr" ? "VBR" : "CBR", v.preset);
    return text;
}

void OutputManager::dispatch(const PacketPtr &packet)
{
    std::array<std::shared_ptr<Muxer>, 2> muxers;
    {
        std::lock_guard lock(m_dispatchMutex);
        if (packet->type == MediaType::Video && !m_haveOrigin && m_audio && m_video) {
            /* Time zero for audio: when video frame 0 was (or would have been). */
            const VideoEncoderSettings &v = m_running.video;
            m_audio->setOrigin(packet->time - double(packet->pts) * v.fpsDen / v.fpsNum);
            m_haveOrigin = true;
        }
        muxers = m_muxers;
    }
    for (const auto &muxer : muxers)
        if (muxer)
            muxer->push(packet);
}

} // namespace flux::broadcaster::media
