/* A test NDI sender, "Flux Test": 1280x720 at 30 fps, black with a white
 * flash for the first 100 ms of every second, and a 1 kHz beep at the same
 * time (48 kHz stereo), for checking the NDI source's picture, sound and
 * sync. usage: flux-broadcaster-ndi-send [seconds] */

#include <Processing.NDI.Lib.h>

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char **argv)
{
    const double seconds = argc > 1 ? std::atof(argv[1]) : 20.0;
    char folder[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableA(NDILIB_REDIST_FOLDER, folder, MAX_PATH);
    HMODULE module = length > 0 && length < MAX_PATH
                         ? LoadLibraryA((std::string(folder) + "\\" + NDILIB_LIBRARY_NAME).c_str())
                         : nullptr;
    if (!module)
        module = LoadLibraryA(NDILIB_LIBRARY_NAME);
    using Load = const NDIlib_v6 *(*)();
    const auto load = module ? reinterpret_cast<Load>(GetProcAddress(module, "NDIlib_v6_load")) : nullptr;
    const NDIlib_v6 *ndi = load ? load() : nullptr;
    if (!ndi || !ndi->initialize()) {
        std::fprintf(stderr, "no NDI runtime\n");
        return 1;
    }
    NDIlib_send_create_t create{};
    create.p_ndi_name = "Flux Test";
    create.clock_video = true;
    create.clock_audio = false;
    NDIlib_send_instance_t send = ndi->send_create(&create);
    if (!send)
        return 1;

    const int width = 1280, height = 720, fps = 30, rate = 48000, perFrame = rate / fps;
    std::vector<std::uint8_t> picture(std::size_t(width) * height * 4);
    std::vector<float> sound(std::size_t(perFrame) * 2);
    std::int64_t sample = 0;
    for (int frame = 0; frame < int(seconds * fps); ++frame) {
        const bool flash = frame % fps < fps / 10;
        std::fill(picture.begin(), picture.end(), std::uint8_t(flash ? 255 : 0));
        for (int i = 0; i < perFrame; ++i, ++sample) {
            const bool beep = sample % rate < rate / 10;
            const float v = beep ? 0.25f * float(std::sin(2.0 * 3.14159265358979 * 1000.0 * double(sample) / rate)) : 0.0f;
            sound[std::size_t(i)] = v;                    /* left plane */
            sound[std::size_t(perFrame + i)] = v;         /* right plane */
        }
        NDIlib_audio_frame_v3_t audio{};
        audio.sample_rate = rate;
        audio.no_channels = 2;
        audio.no_samples = perFrame;
        audio.timecode = NDIlib_send_timecode_synthesize;
        audio.FourCC = NDIlib_FourCC_audio_type_FLTP;
        audio.p_data = reinterpret_cast<std::uint8_t *>(sound.data());
        audio.channel_stride_in_bytes = perFrame * int(sizeof(float));
        ndi->send_send_audio_v3(send, &audio);

        NDIlib_video_frame_v2_t video{};
        video.xres = width;
        video.yres = height;
        video.FourCC = NDIlib_FourCC_video_type_BGRX;
        video.frame_rate_N = fps;
        video.frame_rate_D = 1;
        video.picture_aspect_ratio = 16.0f / 9.0f;
        video.frame_format_type = NDIlib_frame_format_type_progressive;
        video.timecode = NDIlib_send_timecode_synthesize;
        video.p_data = picture.data();
        video.line_stride_in_bytes = width * 4;
        ndi->send_send_video_v2(send, &video); /* clocked: waits for the frame's time */
    }
    ndi->send_destroy(send);
    ndi->destroy();
    return 0;
}
