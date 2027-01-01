#pragma once

/* The pictures of a video file, by time.
 *
 * A thread of its own decodes ahead of where it was last asked, so that
 * playing finds the pictures ready, and keeps some behind, so that stepping
 * back and playing backwards do not decode the same group again for each one.
 * frame() can wait for the exact picture (export, a still) or take what there
 * is (playing: late is worse than a picture off). */

#include <dxgiformat.h>

#include <QString>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace flux::vision {

/* Rows without padding; NV12 and P010: the luma, then the chroma. */
struct VideoFrame {
    std::uint32_t width = 0, height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_NV12; /* or P010, R8G8B8A8, B8G8R8A8, R16G16B16A16 (UNORM) */
    std::uint32_t yuv = 0;                 /* engine kYuv flags */
    bool premultiplied = false;
    bool opaque = true;
    std::vector<std::uint8_t> data;
    double time = 0; /* seconds from the start of the file */
    std::uint64_t serial = 0; /* its own among all: what is on the GPU already */
};
using FramePtr = std::shared_ptr<const VideoFrame>;
std::uint64_t next_frame_serial();

class FrameReader {
public:
    /* hardware: decode on the GPU where it can. */
    explicit FrameReader(const QString &path, bool hardware = true);
    ~FrameReader();
    FrameReader(const FrameReader &) = delete;
    FrameReader &operator=(const FrameReader &) = delete;

    /* The picture showing at `time`. wait: until it is decoded; otherwise the
     * nearest there is, or null. backwards: which way it is being read.
     * Past the end: the last picture. */
    FramePtr frame(double time, bool wait, bool backwards = false);
    /* Whether frame(time, false) would give the exact picture. */
    bool ready(double time);
    /* Decodes there now, without being asked for the picture. */
    void prepare(double time, bool backwards = false);

    /* The shape of a picture on screen, 0 until the file is open. */
    double pixelAspect() const { return m_aspect.load(); }
    QString error() const;

private:
    struct Decoder;
    struct Cached {
        FramePtr frame;
        double end = 0; /* when the next one starts */
    };
    void run();
    const Cached *find(double time) const;
    void aim(double time, bool backwards);
    void trim();

    const QString m_path;
    const bool m_hardware;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    std::deque<Cached> m_cache; /* in order of time, without gaps */
    double m_target = 0;
    bool m_backwards = false;
    bool m_asked = false;
    bool m_follow = false; /* asked for one after the other: reads well ahead */
    bool m_quit = false;
    bool m_ended = false; /* the cache's last picture is the file's last */
    bool m_failed = false;
    QString m_error;
    std::size_t m_keep = 12; /* pictures */
    std::atomic<double> m_aspect{0};
    std::thread m_thread;
};

} // namespace flux::vision
