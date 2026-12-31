#pragma once

/* NVIDIA Audio Effects (noise and room echo removal on the GPU), loaded at
 * run time from the redistributable the user installed, as OBS does. Nothing
 * of NVIDIA's is shipped: its licence and the GPL do not go together. */

#include <cstdint>
#include <memory>
#include <vector>

namespace flux::broadcaster::media {

enum class NvidiaAudioEffect { NoiseRemoval, EchoRemoval, Both };

/* Whether the redistributable is installed (and not safe mode). */
bool nvidia_audio_effects_available();

/* For the status bar: a model being loaded (the first time, the GPU builds it
 * for half a minute). Counted up before the loading starts, down after. */
void nvidia_audio_loading(int change);
bool nvidia_audio_is_loading();

/* One mono stream at 48 kHz. */
class NvidiaAudioStream {
public:
    /* Null when the runtime, the GPU or the model does not allow it. */
    static std::unique_ptr<NvidiaAudioStream> create(NvidiaAudioEffect effect, float intensity);
    ~NvidiaAudioStream();
    std::uint32_t frameSize() const { return m_frame; }
    void setIntensity(float intensity);
    /* frameSize() samples in, as many out; false: leave the sound as it is. */
    bool run(const float *in, float *out);

private:
    NvidiaAudioStream() = default;
    void *m_handle = nullptr;
    std::uint32_t m_frame = 480;
};

} // namespace flux::broadcaster::media
