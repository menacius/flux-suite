#pragma once

/* The Broadcaster's side of the virtual camera (src/virtual-camera): a video
 * sink of the program that leaves each picture in shared memory, and the
 * registration of the filter that reads it for the current user (no
 * administrator rights). */

#include "readback-encoder.h"

#include <windows.h>

#include <memory>
#include <string>

namespace flux::broadcaster::media {

/* The camera's size for a canvas: its own, within the camera's limit. */
void virtual_camera_size(std::uint32_t &width, std::uint32_t &height);

/* Copies the filter beside the user's data (a program that has the camera
 * open keeps its DLL locked, which must not stop an update) and registers it.
 * False with `error` set. */
bool install_virtual_camera(std::string &error);

class VirtualCameraSink final : public ReadbackEncoder {
public:
    /* Throws std::runtime_error. */
    static std::shared_ptr<VirtualCameraSink> create(engine::D3D12Context &context, std::uint32_t width,
                                                     std::uint32_t height, std::uint32_t fps);
    VirtualCameraSink(engine::D3D12Context &context, const VideoEncoderSettings &settings);
    ~VirtualCameraSink() override;

    std::string name() const override { return "Virtual camera"; }

protected:
    void open() override;
    void encode(const Frame &frame) override;
    void close() override;

private:
    HANDLE m_mapping = nullptr;
    std::uint8_t *m_view = nullptr;
    bool m_owner = false;
};

/* The camera's sound: the blocks of the mixer's master, left in shared memory
 * for the filter of the audio device. */
class VirtualCameraAudio {
public:
    /* Null when the memory could not be made. */
    static std::shared_ptr<VirtualCameraAudio> create();
    ~VirtualCameraAudio();

    /* Mixer thread: interleaved stereo, 48 kHz. */
    void push(const float *samples, std::uint32_t frames);

private:
    HANDLE m_mapping = nullptr;
    std::uint8_t *m_view = nullptr;
};

} // namespace flux::broadcaster::media
