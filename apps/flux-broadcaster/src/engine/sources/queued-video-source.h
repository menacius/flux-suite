#pragma once

/* A source whose pictures arrive in system memory with the media clock time
 * they are to be shown at: decoded media files and network streams, NDI.
 *
 * The producer (the source's own thread) submits frames, NV12 or BGRA,
 * packed at their width; at each tick the engine uploads the newest frame
 * whose time has come and drops the older ones, so the source keeps its own
 * pace whatever the canvas frame rate. Frames due later wait in the queue. */

#include "frame-cadence.h"
#include "frame-health.h"
#include "source.h"

#include <deque>
#include <mutex>
#include <vector>

namespace flux::broadcaster::engine {

struct QueuedFrame {
    enum class Format { Nv12, Bgra, Bgrx };
    Format format = Format::Nv12;
    std::uint32_t width = 0, height = 0;
    /* Nv12: Y rows then CbCr rows, `width` bytes each (width and height
     * even). Bgra: rows of width * 4 bytes, straight alpha; Bgrx the same
     * with the alpha ignored. */
    std::vector<std::uint8_t> data;
    double time = 0; /* media clock seconds */
};

class QueuedVideoSource : public Source {
public:
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    /* Live sources (see setRegularize) are judged on how their pictures
     * arrive; files are always ok. */
    SourceHealth health() const override;

    /* Frames waiting, for producers that pace themselves. */
    std::size_t queued() const;

protected:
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
    std::vector<std::pair<ComPtr<ID3D12Resource>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
