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

#include "source.h"

#include <mfobjects.h>

#include <cstdio>

#include <atomic>
#include <condition_variable>
#include <deque>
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
     * camera. Opening happens on the reader thread; status() reports it. */
    explicit CameraSource(D3D12Context &context, const std::string &id);
    ~CameraSource() override;

    SourceKind kind() const override { return SourceKind::Camera; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    void setSyncOffset(double seconds) override { m_syncOffset.store(seconds); }

private:
    struct Pending {
        ComPtr<IMFMediaBuffer> buffer;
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
    /* Arrived frames not yet uploaded: the samples' NV12 buffers (Y rows then
     * interleaved CbCr), oldest first. */
    std::deque<Pending> m_pending;
    std::uint32_t m_frameWidth = 0, m_frameHeight = 0;
    std::uint64_t m_frameSerial = 0;
    double m_latency = 0; /* decaying maximum of arrival - capture, seconds */
    std::FILE *m_log = nullptr;
    double m_fps = 0;
    std::atomic<double> m_syncOffset{0};

    /* Engine thread only. Textures rest in PIXEL_SHADER_RESOURCE. */
    std::vector<Slot> m_ring;
    std::uint32_t m_textureWidth = 0, m_textureHeight = 0;
    std::uint64_t m_shownSerial = 0;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
