#pragma once

/* NVENC on the engine's Direct3D 12 device.
 *
 * Frames never leave the GPU: the render thread converts the program into
 * one of the encoder's NV12 or P010 textures, and NVENC waits on the engine's frame
 * fence on the GPU before reading it. The bitstream comes back in a
 * readback buffer guarded by the encoder's own fence. The encode thread
 * only submits pictures and copies out bitstreams.
 *
 * AV1 goes through Direct3D 11: with D3D12 input the driver (621.24, SDK 13)
 * accepts AV1 pictures but returns no bitstream, whatever the settings. The
 * engine draws into textures shared with a D3D11 device of the encoder's, a
 * GPU copy there waits on the same fence, and NVENC reads the copy. */

#include "../d3d12/d3d11-bridge.h"
#include "../d3d12/d3d12-context.h"
#include "packet.h"
#include "video-frame-sink.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace flux::broadcaster::media {

using engine::ComPtr;
using engine::D3D12Context;

struct VideoEncoderSettings {
    std::string codec = "h264";       /* h264, hevc, av1 */
    std::string rateControl = "cbr";  /* cbr, vbr, cqp */
    std::uint32_t bitrateKbps = 6000; /* cbr and vbr */
    std::uint32_t cq = 20;            /* cqp: constant quality, lower is better */
    int preset = 5;                   /* NVENC P1 (fastest) to P7 (best) */
    double keyframeSeconds = 2.0;
    std::uint32_t width = 1920, height = 1080;
    std::uint32_t fpsNum = 60, fpsDen = 1;
    /* Colour format; 10-bit and HDR need HEVC or AV1. */
    VideoColor color = VideoColor::Sdr;
    VideoFeed feed; /* what the engine renders for it */

    bool operator==(const VideoEncoderSettings &) const = default;
};

struct VideoEncoderStats {
    std::uint64_t encoded = 0;
    std::uint64_t skipped = 0; /* no free input slot: the encoder fell behind */
    double encodeMs = 0;       /* submit to bitstream, smoothed */
    std::int64_t bytes = 0;
};

class NvencEncoder final : public VideoFrameSink {
public:
    /* Throws std::runtime_error when NVENC is missing or refuses the settings. */
    NvencEncoder(D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket);
    ~NvencEncoder() override;

    NvencEncoder(const NvencEncoder &) = delete;
    NvencEncoder &operator=(const NvencEncoder &) = delete;

    const StreamInfo &info() const { return m_info; }
    const VideoEncoderSettings &settings() const { return m_settings; }
    VideoEncoderStats stats() const;

    /* The next frame is encoded as a keyframe (after a reconnect). */
    void requestKeyframe() { m_forceKeyframe = true; }

    /* True when the GPU and driver can run NVENC with D3D12 input. */
    static bool available(std::string *reason = nullptr);

    VideoFeed feed() const override { return m_settings.feed; }
    VideoColor color() const override { return m_settings.color; }
    ID3D12Resource *beginFrame(double time) override;
    void endFrame(ID3D12Fence *fence, std::uint64_t value) override;

private:
    static constexpr int kSlots = 6;

    struct Slot;
    struct Pending {
        int slot = -1;
        ID3D12Fence *fence = nullptr;
        std::uint64_t fenceValue = 0;
        std::int64_t pts = 0;
        double time = 0;
    };

    void run();
    void encode(const Pending &pending, bool deliver = true);
    void warmUp();
    void destroySession();

    D3D12Context &m_context;
    std::unique_ptr<engine::D3D11Bridge> m_d3d11; /* AV1; else null */
    VideoEncoderSettings m_settings;
    PacketCallback m_onPacket;
    StreamInfo m_info;

    void *m_library = nullptr;
    struct Api;
    std::unique_ptr<Api> m_api;
    void *m_session = nullptr;
    int m_bufferFormat = 0; /* NV_ENC_BUFFER_FORMAT of the inputs */

    std::array<std::unique_ptr<Slot>, kSlots> m_slots;
    ComPtr<ID3D12Fence> m_outputFence;
    std::uint64_t m_outputFenceValue = 0;
    HANDLE m_outputEvent = nullptr;

    /* Render thread */
    int m_recordingSlot = -1;
    double m_recordingTime = 0;
    std::int64_t m_recordingPts = 0;
    bool m_started = false;
    double m_startTime = 0;
    std::int64_t m_lastPts = -1;
    ID3D12Fence *m_lastFence = nullptr;
    std::uint64_t m_lastFenceValue = 0;

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<Pending> m_queue;
    bool m_stopping = false;
    std::thread m_thread;
    std::atomic<bool> m_forceKeyframe{false};

    mutable std::mutex m_statsMutex;
    VideoEncoderStats m_stats;
};

} // namespace flux::broadcaster::media
