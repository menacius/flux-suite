#pragma once

/* A capture card's pictures through DirectShow. Off unless the development
 * switch FLUX_BROADCASTER_CAMERA_DSHOW=1 is set: Media Foundation
 * (camera-source.cpp) reads every camera. Kept as the start of support for
 * older cards that only DirectShow knows.
 *
 * It was tried against a Cam Link 4K whose HDMI sound stalled (50 ms every
 * 2 s, for every program) while its picture was read. It did not help: on an
 * ASMedia USB controller the sound stalled both ways, on the AMD one neither.
 *
 * Only NV12 as the device sends it: nothing is decoded or converted here. */

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace flux::broadcaster::engine {

class DirectShowCamera {
public:
    enum class Result {
        Opened,
        Unsupported, /* not this way: no NV12 mode or no sample grabber */
        Unavailable, /* in use or disconnected: worth trying again */
    };
    struct Frame {
        const std::uint8_t *data = nullptr; /* NV12: Y rows, then CbCr rows */
        std::uint32_t pitch = 0;            /* bytes a row */
    };
    /* On DirectShow's streaming thread; the data is only valid during the
     * call, and the device waits for it to return. */
    using Handler = std::function<void(const Frame &frame)>;

    /* Whether this device (its symbolic link, as list_cameras() gives it) is
     * one this was made and measured for: the Cam Link 4K. */
    static bool supported(const std::string &symbolicLink);

    DirectShowCamera();
    ~DirectShowCamera(); /* stops */

    /* COM must be initialized (multithreaded) on the calling thread. Chooses
     * the mode as the Media Foundation way does: smooth motion first, then
     * size up to 3840×2160, then rate. */
    Result open(const std::string &symbolicLink);
    bool start(Handler handler);
    void stop(); /* no handler call after it */
    /* The device went away or the stream broke off. */
    bool lost();

    std::uint32_t width() const;
    std::uint32_t height() const;
    double fps() const;
    /* Seconds from a frame's capture to its arrival here. DirectShow stamps
     * frames as they arrive; Media Foundation gives this device's own stamp,
     * steadily 33.3 ms before that at 4K25 (the frame's way over USB). At
     * higher rates it cannot be more than a frame. */
    double transferTime() const;

private:
    struct Graph;
    std::unique_ptr<Graph> m_graph;
};

/* The driver's own settings windows for a video device, as OBS's Configure
 * Video and Configure Crossbar open them. They act on the device itself, also
 * while something else reads it. */
enum class CameraDialog { Video, Crossbar };
/* Shows it and returns when the user closes it; the calling thread must have
 * nothing else to do and no COM of its own. False: the device is not there or
 * has no such window. */
bool show_camera_dialog(const std::string &symbolicLink, CameraDialog dialog, const std::wstring &title);

} // namespace flux::broadcaster::engine
