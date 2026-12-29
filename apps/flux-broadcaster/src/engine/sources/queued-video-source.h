#pragma once

/* A source whose pictures arrive in system memory with the media clock time
 * they are to be shown at: decoded media files and network streams, NDI.
 *
 * The producer (the source's own thread) submits frames, NV12, UYVY or BGRA,
 * packed at their width; at each tick the engine uploads the newest frame
 * whose time has come and drops the older ones, so the source keeps its own
 * pace whatever the canvas frame rate. Frames due later wait in the queue.
 * While nothing draws the source, the producer drops the frames overtaken by
 * newer ones, so few are held and drawing it again costs nothing extra.
 *
 * A frame may instead be on the GPU already (GpuFrame): a texture shared
 * with the producer's D3D11 device, shown as it is, without a copy. */

#include "frame-cadence.h"
#include "frame-health.h"
#include "source.h"

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace flux::broadcaster::engine {

/* A picture on the GPU: NV12, BT.709 limited range, in a texture the engine
 * opened from the producer's device. It may be read once the engine's queue
 * has waited for `ready` to reach readyValue; the engine notes in readUntil
 * the frame fence value of its last read, and the producer writes the
 * texture again only when nothing holds the frame and, on the GPU, after
 * that value. */
struct GpuFrame {
    ComPtr<ID3D12Resource> texture;
    std::uint32_t width = 0, height = 0;
    ComPtr<ID3D12Fence> ready;
    std::uint64_t readyValue = 0;
    std::atomic<std::uint64_t> readUntil{0};
};

struct QueuedFrame {
    enum class Format { Nv12, Bgra, Bgrx, Uyvy };
    Format format = Format::Nv12;
    std::uint32_t width = 0, height = 0;
    /* Nv12: Y rows then CbCr rows, `width` bytes each (width and height
     * even). Bgra: rows of width * 4 bytes, straight alpha; Bgrx the same
     * with the alpha ignored. Uyvy: rows of width * 2 bytes (Cb Y0 Cr Y1
     * per pair of pixels, width even), limited range, BT.709 unless bt601;
     * converted on the GPU once when it arrives. */
    std::vector<std::uint8_t> data;
    bool bt601 = false;
    /* Instead of data: the picture on the GPU (Nv12, width x height). */
    std::shared_ptr<GpuFrame> gpu;
    double time = 0; /* media clock seconds */
    double place = 0; /* files: seconds from the file's start */
};

/* Off: each canvas frame shows one picture of the source. Blend: between two
 * of them, a mix by how near each is. Smooth: the mix stays on one of the two
 * longer, with less ghosting. */
enum class FrameBlend { Off, Blend, Smooth };

class QueuedVideoSource : public Source {
public:
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    /* Live sources (see setRegularize) are judged on how their pictures
     * arrive; files are always ok. */
    SourceHealth health() const override;

    /* interval: seconds between the source's pictures as they play (0: not
     * known, no blending). A blending producer submits each picture at least
     * that long before its time. Any thread. */
    void setBlend(FrameBlend blend, double interval);
    /* Frames waiting, for producers that pace themselves; of them, those on
     * the GPU. */
    std::size_t queued() const;
    std::size_t queuedOnGpu() const;

protected:
    /* The place in its file of the picture that shows. */
    double shownPlace() const { return m_shownPlace.load(); }
    /* Any thread. Frames are expected in time order; one earlier than the
     * last queued replaces the queue (a seek or a restart). */
    void submitFrame(QueuedFrame frame);
    /* Live sources whose stamps jitter (a network stream, NDI): the times of
     * the frames are smoothed to the even grid the source runs at, so the
     * picture changes at a steady cadence on any canvas (see FrameCadence).
     * Files carry exact times and stay as they are. */
    void setRegularize(bool on);
    /* A live source's name for the log, the rate it announces (0: not
     * known) and what to check when it falls short. */
    void describeLive(std::string label, double nominalFps, std::string hint);
    /* What this source is called in the report of a GPU stall; set it in the
     * constructor. */
    void setGpuName(std::string name) { m_gpuName = std::move(name); }
    /* Memory for a frame of this size, reused from frames already shown. */
    std::vector<std::uint8_t> takeBuffer(std::size_t bytes);
    /* Drops the frames not shown yet; the current picture stays. */
    void clearFrames();
    /* Moves the times of the frames waiting by this many seconds. */
    void shiftFrames(double seconds);
    /* Drops the picture too: the source shows nothing until the next frame. */
    void clearPicture();

private:
    bool upload(SourceFrameContext &frame, const QueuedFrame &queued);
    /* A frame's memory back to the spares (with m_mutex held). */
    void recycleLocked(std::vector<std::uint8_t> &&data);
    /* Stops showing the GPU frame; its texture lives until the GPU is done. */
    void dropGpuPicture(std::uint64_t frameFence);
    /* The picture shown is kept to blend from, as the next one comes. */
    void keepBefore(std::uint64_t frameFence);
    void forgetBefore(std::uint64_t frameFence);
    /* The mix of the two, into the graph; false: the current one shows. */
    bool blend(SourceFrameContext &frame, SourcePicture &picture);

    std::string m_gpuName = "a video source";
    std::atomic<double> m_shownPlace{0};
    mutable std::mutex m_mutex;
    std::deque<QueuedFrame> m_queue;
    std::vector<std::vector<std::uint8_t>> m_spare;
    bool m_clearPicture = false;
    bool m_regularize = false;
    FrameCadence m_cadence;
    FrameHealth m_health;

    /* Engine thread. The texture rests in PIXEL_SHADER_RESOURCE. */
    ComPtr<ID3D12Resource> m_texture;
    QueuedFrame::Format m_format = QueuedFrame::Format::Nv12;
    std::uint32_t m_textureWidth = 0, m_textureHeight = 0;
    bool m_havePicture = false;
    std::uint64_t m_lastFrameFence = 0;
    /* Uyvy: m_texture holds the packed pairs (RGBA8, half as wide) and this
     * the converted picture (kSdrFormat), which is what shows. */
    ComPtr<ID3D12Resource> m_converted;
    /* Its handle in the graph of the frame that converted it. */
    RGHandle m_convertedHandle;
    std::uint64_t m_convertedFrame = 0;
    /* The GPU frame shown, instead of m_texture. */
    std::shared_ptr<GpuFrame> m_gpu;
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
    /* Guarded by m_mutex. */
    FrameBlend m_blend = FrameBlend::Off;
    double m_interval = 0;
    bool m_cut = false; /* what comes next does not follow what shows */
    /* Engine thread: the picture before the one shown, and both times. */
    struct Before {
        ComPtr<ID3D12Resource> texture;
        std::shared_ptr<GpuFrame> gpu;
        QueuedFrame::Format format = QueuedFrame::Format::Nv12;
        std::uint32_t width = 0, height = 0;
        double time = 0;
        bool have = false;
    } m_before;
    double m_time = 0;
    RGHandle m_blended;
    std::uint64_t m_blendedFrame = 0;
};

} // namespace flux::broadcaster::engine
