#pragma once

/* Cameras and capture cards through Media Foundation. DirectShow is there as
 * a development switch only (directshow-camera.h).
 *
 * A reader thread pulls frames as NV12 (Media Foundation decodes MJPEG and
 * converts other formats, on the GPU: the reader has a D3D11 device on the
 * engine's adapter) and queues them with their capture time. Frames on the
 * GPU are copied there into shared NV12 textures; others (no D3D11 device,
 * or the reader gave system memory) are copied out and uploaded by the
 * engine into a small ring of NV12 textures. The engine
 * shows the frame captured a fixed delay before the tick: the delay covers
 * the slowest camera's capture-to-app latency, so every camera shows frames
 * captured at the same moment and arrival jitter never changes which frame
 * a tick gets. A per-source sync offset adds to the delay. A camera set on
 * its own waits for no other: its delay is its own latency.
 *
 * The mode (size, rate, format) is chosen here, or by the user from those the
 * device lists. */

#include "../media/media-clock.h"
#include "frame-cadence.h"
#include "frame-health.h"
#include "queued-video-source.h"
#include "source.h"

#include <d3d11.h>
#include <mfobjects.h>

#include <cstdio>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

struct CameraDevice {
    std::string id;         /* symbolic link */
    std::string name;       /* the user's name for it (media::set_device_names), else deviceName */
    std::string deviceName; /* the driver's, numbered from the second of devices that share it */
};

/* A mode a camera lists: its picture size, rate and format ("NV12", "YUY2",
 * "MJPEG", ...). */
struct CameraMode {
    std::uint32_t width = 0, height = 0;
    double fps = 0;
    std::string format;
    bool operator==(const CameraMode &) const = default;
};

struct CameraSettings {
    std::string id;             /* symbolic link; empty: the first camera */
    std::string audio = "auto"; /* see CameraSource */
    /* The mode: chosen here, or this one. */
    bool custom = false;
    std::uint32_t width = 0, height = 0;
    double fps = 0;             /* 0: the highest; -1: the canvas's; else the nearest to it */
    std::string format;         /* empty: any */
    /* These apply at once (CameraSource::apply). */
    std::uint32_t yuv = 0;      /* SourcePicture::yuv */
    bool onItsOwn = false;      /* not held back to the slowest camera */
    bool closeWhenInactive = false; /* let go of while nothing shows it */
};

/* The mode to open of those listed: its index, or -1 when none will do.
 * Unless the settings name one: smooth motion (24 fps or more) first, then the
 * largest size up to 3840x2160, then the highest rate. `found` is false when
 * they name one the device does not have. */
int choose_camera_mode(const std::vector<CameraMode> &modes, const CameraSettings &settings, bool &found);

/* With the user's names (media::set_device_names, by symbolic link). */
std::vector<CameraDevice> list_cameras();

class CameraSource final : public Source {
public:
    /* id: symbolic link from list_cameras(); an empty id opens the first
     * camera. Opening happens on the reader thread; status() reports it.
     * audio: "auto" (the recording device in the same physical device, as a
     * capture card's HDMI audio), "none", or a recording endpoint id. The
     * sound is held back as long as the pictures, so the two stay in step.
     * Nothing here waits for devices: the reader thread finds the camera
     * (and, for "auto", its sound). */
    CameraSource(D3D12Context &context, const std::string &id, const std::string &audio = "auto")
        : CameraSource(context, CameraSettings{id, audio})
    {
    }
    CameraSource(D3D12Context &context, CameraSettings settings);
    ~CameraSource() override;

    SourceKind kind() const override { return SourceKind::Camera; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    SourceHealth health() const override { return m_health.health(media::now_seconds()); }
    void setSyncOffset(double seconds) override { m_timing->offset.store(seconds); }
    void setInUse(bool inUse) override { m_inUse = inUse; }
    void prepare() override;
    bool loading() const override;
    /* The settings that need no new start: colours, flip, delay, closing.
     * Any thread. */
    void apply(const CameraSettings &settings);
    /* The canvas's rate, for those set to follow it when they open. */
    static void setCanvasRate(double fps);
    /* The modes the device lists (empty until it was found), and the one it
     * was opened in. Any thread. */
    std::vector<CameraMode> modes() const;
    CameraMode mode() const;
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    struct GpuShare;
    class LateAudio;
    /* A frame on the GPU: a shared NV12 texture (see GpuFrame). */
    struct GpuSlot : GpuFrame {
        ComPtr<ID3D11Texture2D> d3d11;
    };
    struct Pending {
        std::vector<std::uint8_t> data; /* NV12, packed: Y rows then CbCr rows, width bytes each */
        std::shared_ptr<GpuSlot> gpu;   /* instead of data */
        std::uint64_t serial = 0;
        double capture = 0; /* device time, or arrival when the driver gives none */
        double arrival = 0;
        double device = 0;
    };
    struct Slot {
        ComPtr<ID3D12Resource> texture;
        std::shared_ptr<GpuSlot> gpu; /* instead of texture */
        std::uint64_t serial = 0;
        double capture = 0;
        double arrival = 0;
        double device = 0;
    };

    void run();
    void capture();
    /* The DirectShow way, until the device stops or the source closes; false
     * when this device cannot be read that way. */
    bool captureDirectShow(const std::string &id, const std::string &label);
    void findSound(const std::string &id);
    /* The mode the camera opened in, for the status and the health check. */
    void opened(const std::string &label, std::uint32_t width, std::uint32_t height, double fps);
    void closed();
    /* Frame memory to fill: one the engine is done with, when there is one. */
    std::vector<std::uint8_t> takeSpare();
    /* A frame arrived (data or gpu): time it and queue it for the engine. */
    void deliver(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> data,
                 std::shared_ptr<GpuSlot> gpu, double arrival, double device, double sampleTime);
    void setStatus(std::string status);
    bool upload(SourceFrameContext &frame, Slot &slot, const Pending &pending, std::uint32_t width,
                std::uint32_t height);
    /* Capture-to-app latency of the slowest open camera: all cameras use it,
     * so frames captured together show together. */
    static double sharedLatency();
    void publishLatency(double latency);
    /* Closed until something shows it. */
    bool idle() const;

    /* What the delay is made of. */
    struct Timing {
        std::atomic<double> offset{0.0};  /* the user's */
        std::atomic<double> latency{0.0}; /* this camera's own */
        std::atomic<bool> onItsOwn{false};
        /* From capture to the program: the slowest camera's latency or its
         * own, a margin for its jitter, and the user's offset. */
        double delay() const
        {
            return std::max(0.0, (onItsOwn ? latency.load() : sharedLatency()) + 0.004 + offset.load());
        }
    };

    D3D12Context &m_context;
    const CameraSettings m_settings; /* those apply() changes are below */
    const std::string m_id;
    std::atomic<std::uint32_t> m_yuv{0};
    std::atomic<bool> m_closeWhenInactive{false};
    std::atomic<bool> m_inUse{false};
    std::atomic<double> m_openUntil{0.0}; /* prepare(): in use until then */
    std::atomic<bool> m_closed{false};    /* for being inactive */
    std::atomic<double> m_opening{0.0};   /* since when, after that; 0: not */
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
    std::uint64_t m_goneSerial = 0; /* frames up to here are not shown any more */
    std::vector<CameraMode> m_modes;
    CameraMode m_mode;
    double m_latency = 0; /* decaying maximum of arrival - capture, seconds */
    std::FILE *m_log = nullptr;
    double m_fps = 0;
    FrameHealth m_health;
    /* The thread that delivers frames only. */
    FrameCadence m_cadence;
    /* Shared with the delayed audio, which may outlive the source in the mixer. */
    std::shared_ptr<Timing> m_timing = std::make_shared<Timing>();
    std::shared_ptr<media::AudioInput> m_audio;
    /* "auto": the sound the reader thread finds for the device it opens. */
    std::shared_ptr<LateAudio> m_lateAudio;

    /* Reader thread: the D3D11 device Media Foundation works on, and the
     * ring of shared textures its frames are copied into. */
    std::unique_ptr<GpuShare> m_share;
    bool m_shareFailed = false;

    /* Engine thread only. Textures rest in PIXEL_SHADER_RESOURCE. */
    std::vector<Slot> m_ring;
    /* Frames that arrived on the GPU, oldest first. */
    std::deque<Slot> m_gpuRing;
    std::uint32_t m_textureWidth = 0, m_textureHeight = 0;
    std::uint64_t m_shownSerial = 0;
    FramePicker m_picker;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
