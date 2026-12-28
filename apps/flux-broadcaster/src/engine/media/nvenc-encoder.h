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
 * GPU copy there waits on the same fence, and NVENC reads the copy.
 *
 * On another GPU than the one that renders (settings.gpu), the frames are
 * read back (FrameReadback) and written into a D3D11 texture of that card. */

#include "../d3d12/d3d11-bridge.h"
#include "../d3d12/d3d12-context.h"
#include "frame-readback.h"
#include "video-encoder.h"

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

class NvencEncoder final : public VideoEncoder {
public:
    /* Throws std::runtime_error when NVENC is missing or refuses the settings. */
    NvencEncoder(D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket);
    ~NvencEncoder() override;

    NvencEncoder(const NvencEncoder &) = delete;
    NvencEncoder &operator=(const NvencEncoder &) = delete;

    const StreamInfo &info() const override { return m_info; }
    VideoEncoderStats stats() const override;
    void requestKeyframe() override { m_forceKeyframe = true; }
    std::string name() const override { return m_name; }
    void setName(std::string name) { m_name = std::move(name); }

    /* True when the GPU and driver can run NVENC with D3D12 input. */
    static bool available(std::string *reason = nullptr);
    /* The codecs (h264, hevc, av1) the NVIDIA GPU with this LUID encodes. */
    static std::vector<std::string> codecs(std::uint64_t gpu);

    VideoFeed feed() const override { return m_settings.feed; }
    VideoColor color() const override { return m_settings.color; }
    ID3D12Resource *beginFrame(double time) override;
    void endFrame(ID3D12Fence *fence, std::uint64_t value) override;

private:
    /* One of them holds the last picture, to repeat it over a gap. */
    static constexpr int kSlots = 7;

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
    std::unique_ptr<engine::D3D11Bridge> m_d3d11; /* AV1 on the rendering GPU */
    std::unique_ptr<FrameReadback> m_readback;     /* another GPU */
    /* The D3D11 device NVENC reads from, in either case; else null. */
    ComPtr<ID3D11Device> m_device11;
    ComPtr<ID3D11DeviceContext> m_context11;
    std::string m_name = "NVENC";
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
