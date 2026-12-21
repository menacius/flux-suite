#pragma once

/* Cameras and capture cards through Media Foundation.
 *
 * A reader thread pulls frames as NV12 (Media Foundation decodes MJPEG and
 * converts other formats) and queues them with their capture time. The
 * engine uploads every arrived frame into a small ring of NV12 textures and
 * shows the frame captured a fixed delay before the tick: the delay covers
 * the slowest camera's capture-to-app latency, so every camera shows frames
 * captured at the same moment and arrival jitter never changes which frame
 * a tick gets. A per-source sync offset adds to the delay. */

#include "../media/media-clock.h"
#include "frame-health.h"
#include "source.h"

#include <mfobjects.h>

#include <cstdio>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

struct CameraDevice {
    std::string id;   /* symbolic link */
    std::string name;
};

std::vector<CameraDevice> list_cameras();

class CameraSource final : public Source {
public:
    /* id: symbolic link from list_cameras(); an empty id opens the first
     * camera. Opening happens on the reader thread; status() reports it.
     * audio: "auto" (the recording device in the same physical device, as a
     * capture card's HDMI audio), "none", or a recording endpoint id. The
     * sound is held back as long as the pictures, so the two stay in step. */
    CameraSource(D3D12Context &context, const std::string &id, const std::string &audio = "auto");
    ~CameraSource() override;

    SourceKind kind() const override { return SourceKind::Camera; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    SourceHealth health() const override { return m_health.health(media::now_seconds()); }
    void setSyncOffset(double seconds) override { m_syncOffset->store(seconds); }
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    struct Pending {
        std::vector<std::uint8_t> data; /* NV12, packed: Y rows then CbCr rows, width bytes each */
        std::uint64_t serial = 0;
        double capture = 0; /* device time, or arrival when the driver gives none */
        double arrival = 0;
        double device = 0;
    };
    struct Slot {
        ComPtr<ID3D12Resource> texture;
        std::uint64_t serial = 0;
        double capture = 0;
        double arrival = 0;
        double device = 0;
    };

    void run();
    void capture();
    void setStatus(std::string status);
    bool upload(SourceFrameContext &frame, Slot &slot, const Pending &pending, std::uint32_t width,
                std::uint32_t height);
    /* Capture-to-app latency of the slowest open camera: all cameras use it,
     * so frames captured together show together. */
    static double sharedLatency();
    void publishLatency(double latency);

    D3D12Context &m_context;
    std::string m_id;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    mutable std::mutex m_mutex;
    std::string m_status = "Opening";
    /* Arrived frames not yet uploaded, oldest first. Each is copied out of
     * the driver's sample at once: holding the samples starves the driver of
     * buffers and some (Cam Link 4K) then stop streaming. */
    std::deque<Pending> m_pending;
    /* Frame memory the engine is done with, for the next frames. */
    std::vector<std::vector<std::uint8_t>> m_spare;
    std::uint32_t m_frameWidth = 0, m_frameHeight = 0;
    std::uint64_t m_frameSerial = 0;
    double m_latency = 0; /* decaying maximum of arrival - capture, seconds */
    std::FILE *m_log = nullptr;
    double m_fps = 0;
    FrameHealth m_health;
    /* Shared with the delayed audio, which may outlive the source in the mixer. */
    std::shared_ptr<std::atomic<double>> m_syncOffset = std::make_shared<std::atomic<double>>(0.0);
    std::shared_ptr<media::AudioInput> m_audio;

    /* Engine thread only. Textures rest in PIXEL_SHADER_RESOURCE. */
    std::vector<Slot> m_ring;
    std::uint32_t m_textureWidth = 0, m_textureHeight = 0;
    std::uint64_t m_shownSerial = 0;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
