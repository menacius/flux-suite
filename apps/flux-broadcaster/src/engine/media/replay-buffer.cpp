#include "replay-buffer.h"

#include <windows.h>

#include <algorithm>

namespace flux::broadcaster::media {

ReplayBuffer::ReplayBuffer(double seconds, StreamInfo video, std::vector<StreamInfo> audio)
    : m_seconds(std::clamp(seconds, 5.0, 600.0)), m_video(std::move(video)), m_audio(std::move(audio))
{
}

ReplayBuffer::~ReplayBuffer()
{
    if (m_saver.joinable())
        m_saver.join();
}

void ReplayBuffer::push(const PacketPtr &packet)
{
    std::lock_guard lock(m_mutex);
    if (m_packets.empty() && !(packet->type == MediaType::Video && packet->keyframe))
        return; /* the buffer starts on a keyframe */
    m_packets.push_back(packet);
    m_bytes += std::int64_t(packet->data.size());

    /* Drop the oldest group of pictures while the next keyframe is already
     * older than the window: what is left still covers the window. */
    const double windowStart = packet->time - m_seconds;
    for (;;) {
        auto next = std::find_if(m_packets.begin() + 1, m_packets.end(), [](const PacketPtr &p) {
            return p->type == MediaType::Video && p->keyframe;
        });
        if (next == m_packets.end() || (*next)->time > windowStart)
            break;
        for (auto it = m_packets.begin(); it != next; ++it)
            m_bytes -= std::int64_t((*it)->data.size());
        m_packets.erase(m_packets.begin(), next);
    }
}

bool ReplayBuffer::save(const MuxerSettings &target, std::string &error)
{
    std::deque<PacketPtr> packets;
    {
        std::lock_guard lock(m_mutex);
        if (m_saving) {
            error = "A replay is still being saved";
            return false;
        }
        if (m_packets.empty()) {
            error = "The replay buffer is still empty";
            return false;
        }
        packets = m_packets;
        m_saving = true;
    }
    if (m_saver.joinable())
        m_saver.join();
    m_saver = std::thread([this, target, packets = std::move(packets)] {
        SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster replay save");
        std::string failure;
        {
            /* The muxer starts on the first keyframe, which is the front. */
            Muxer muxer(target, m_video, m_audio, nullptr);
            for (const PacketPtr &packet : packets)
                muxer.push(packet);
            muxer.finish();
            const MuxerStats stats = muxer.stats();
            if (stats.state == MuxerState::Failed)
                failure = stats.error;
        }
        std::lock_guard lock(m_mutex);
        m_saving = false;
        if (failure.empty())
            m_lastSaved = target.url;
        m_lastError = failure;
    });
    return true;
}

MuxerStats ReplayBuffer::stats() const
{
    std::lock_guard lock(m_mutex);
    MuxerStats stats;
    stats.state = m_lastError.empty() ? MuxerState::Active : MuxerState::Failed;
    stats.error = m_lastError;
    stats.bytes = m_bytes;
    if (m_packets.size() > 1)
        stats.seconds = m_packets.back()->time - m_packets.front()->time;
    return stats;
}

std::string ReplayBuffer::lastSaved() const
{
    std::lock_guard lock(m_mutex);
    return m_lastSaved;
}

} // namespace flux::broadcaster::media
