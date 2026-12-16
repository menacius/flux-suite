#pragma once

/* Cameras and capture cards through Media Foundation.
 *
 * A reader thread pulls frames as NV12 (Media Foundation decodes MJPEG and
 * converts other formats); the engine uploads the newest frame once per
 * engine frame into an NV12 texture, and the compositor converts it to RGB
 * while drawing the layer. */

#include "source.h"

#include <mfobjects.h>

#include <cstdio>

#include <atomic>
#include <condition_variable>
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

private:
    void run();
    void setStatus(std::string status);
    bool importPicture(SourceFrameContext &frame, SourcePicture &picture, std::uint32_t width,
                       std::uint32_t height, D3D12_RESOURCE_STATES current);

    D3D12Context &m_context;
    std::string m_id;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    mutable std::mutex m_mutex;
    std::string m_status = "Opening";
    /* Newest frame: the sample's NV12 buffer (Y rows then interleaved CbCr). */
    ComPtr<IMFMediaBuffer> m_buffer;
    std::uint32_t m_frameWidth = 0, m_frameHeight = 0;
    std::uint64_t m_frameSerial = 0;
    double m_frameArrival = 0, m_frameDevice = 0; /* QPC seconds */
    std::FILE *m_log = nullptr;
    double m_fps = 0;

    /* Engine thread only. */
    ComPtr<ID3D12Resource> m_texture;
    std::uint32_t m_textureWidth = 0, m_textureHeight = 0;
    std::uint64_t m_uploadedSerial = 0;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
