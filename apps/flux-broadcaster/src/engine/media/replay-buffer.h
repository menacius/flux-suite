#pragma once

/* The last N seconds of an encode, kept in memory; save() writes them to a
 * file in the background while recording goes on.
 *
 * The buffer always starts on a video keyframe, so it holds between N
 * seconds and N plus one keyframe interval. */

#include "muxer.h"
#include "packet.h"

#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::media {

class ReplayBuffer {
public:
    ReplayBuffer(double seconds, StreamInfo video, std::vector<StreamInfo> audio);
    /* Waits for a save in progress. */
    ~ReplayBuffer();

    ReplayBuffer(const ReplayBuffer &) = delete;
    ReplayBuffer &operator=(const ReplayBuffer &) = delete;

    void push(const PacketPtr &packet);

    /* Writes what is buffered now to target (a file). False when nothing is
     * buffered yet or a save is still running. */
    bool save(const MuxerSettings &target, std::string &error);

    double seconds() const { return m_seconds; }
    /* For the output card: buffered duration and size, the last saved file. */
    MuxerStats stats() const;
    std::string lastSaved() const;

private:
    double m_seconds;
    StreamInfo m_video;
    std::vector<StreamInfo> m_audio;

    mutable std::mutex m_mutex;
    std::deque<PacketPtr> m_packets;
    std::int64_t m_bytes = 0;
    std::string m_lastSaved;
    std::string m_lastError;
    std::thread m_saver;
    bool m_saving = false;
};

} // namespace flux::broadcaster::media
