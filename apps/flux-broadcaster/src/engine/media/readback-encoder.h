#pragma once

/* The base of the encoders that take frames from memory: the render
 * thread's side, the queue, the thread, timestamps and statistics. A derived
 * class encodes; open(), encode() and close() all run on that thread. */

#include "frame-readback.h"
#include "video-encoder.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace flux::broadcaster::media {

class ReadbackEncoder : public VideoEncoder {
public:
    const StreamInfo &info() const override { return m_info; }
    VideoEncoderStats stats() const override;
    void requestKeyframe() override { m_forceKeyframe = true; }

    VideoFeed feed() const override { return m_settings.feed; }
    VideoColor color() const override { return m_settings.color; }
    ID3D12Resource *beginFrame(double time) override;
    void endFrame(ID3D12Fence *fence, std::uint64_t value) override;

protected:
    struct Frame {
        FrameReadback::Planes planes;
        std::int64_t pts = 0; /* in frames */
        double time = 0;
        bool keyframe = false;
    };

    ReadbackEncoder(engine::D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket);

    /* The derived constructor's last call: runs open() on the thread, and
     * throws what it threw. */
    void start();
    /* The derived destructor's first call. */
    void stop();

    virtual void open() = 0; /* fills m_info, the extradata too */
    virtual void encode(const Frame &frame) = 0;
    virtual void close() = 0;

    /* A packet of `pts`; its time is the one that frame had. */
    void deliver(std::shared_ptr<EncodedPacket> packet);

    VideoEncoderSettings m_settings;
    StreamInfo m_info;

private:
    /* One of them holds the last picture, to repeat it over a gap. */
    static constexpr int kSlots = 7;
    struct Pending {
        int slot = -1;
        ID3D12Fence *fence = nullptr;
        std::uint64_t fenceValue = 0;
        std::int64_t pts = 0;
        double time = 0;
    };

    void run();

    PacketCallback m_onPacket;
    std::unique_ptr<FrameReadback> m_readback;
    std::array<std::atomic<bool>, kSlots> m_busy{};

    /* Render thread */
    int m_recordingSlot = -1;
    double m_recordingTime = 0;
    std::int64_t m_recordingPts = 0;
    bool m_started = false;
    double m_startTime = 0;
    std::int64_t m_lastPts = -1;

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<Pending> m_queue;
    bool m_stopping = false;
    bool m_ready = false;
    std::string m_openError;
    std::thread m_thread;
    std::atomic<bool> m_forceKeyframe{false};

    /* Encoder thread: each frame's media clock time until its packet. */
    std::deque<std::pair<std::int64_t, double>> m_times;
    std::int64_t m_submitted = 0; /* qpc */

    mutable std::mutex m_statsMutex;
    VideoEncoderStats m_stats;
};

} // namespace flux::broadcaster::media
