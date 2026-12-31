#include "nvidia-afx.h"

#include "engine/safe-mode.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <string>
#include <type_traits>

namespace flux::broadcaster::media {
namespace {

/* The SDK's C interface (nvAudioEffects.h); 0 is success. */
struct Api {
    int (*createEffect)(const char *, void **) = nullptr;
    int (*destroyEffect)(void *) = nullptr;
    int (*setU32)(void *, const char *, unsigned) = nullptr;
    int (*setString)(void *, const char *, const char *) = nullptr;
    int (*setFloat)(void *, const char *, float) = nullptr;
    int (*getU32)(void *, const char *, unsigned *) = nullptr;
    int (*load)(void *) = nullptr;
    int (*run)(void *, const float **, float **, unsigned, unsigned) = nullptr;
    std::filesystem::path folder;
    bool ok = false;
};

std::filesystem::path sdk_folder()
{
    wchar_t value[1024];
    for (const wchar_t *variable : {L"NVAFX_SDK_DIR", L"AFX_SDK_DIR"}) {
        const DWORD n = GetEnvironmentVariableW(variable, value, 1024);
        if (n > 0 && n < 1024)
            return value;
    }
    const DWORD n = GetEnvironmentVariableW(L"ProgramFiles", value, 1024);
    if (n == 0 || n >= 1024)
        return {};
    return std::filesystem::path(value) / L"NVIDIA Corporation" / L"NVIDIA Audio Effects SDK";
}

const Api &api()
{
    static const Api loaded = [] {
        Api a;
        a.folder = sdk_folder();
        std::error_code error;
        const std::filesystem::path dll = a.folder / L"NVAudioEffects.dll";
        if (a.folder.empty() || !std::filesystem::exists(dll, error))
            return a;
        const HMODULE module = LoadLibraryExW(dll.c_str(), nullptr,
                                              LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!module)
            return a;
        const auto find = [module](auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(GetProcAddress(module, name));
            return function != nullptr;
        };
        a.ok = find(a.createEffect, "NvAFX_CreateEffect") && find(a.destroyEffect, "NvAFX_DestroyEffect") &&
               find(a.setU32, "NvAFX_SetU32") && find(a.setString, "NvAFX_SetString") &&
               find(a.setFloat, "NvAFX_SetFloat") && find(a.getU32, "NvAFX_GetU32") && find(a.load, "NvAFX_Load") &&
               find(a.run, "NvAFX_Run");
        return a;
    }();
    return loaded;
}

std::string utf8(const std::filesystem::path &path)
{
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

} // namespace

namespace {
std::atomic<int> g_loading{0};
}

void nvidia_audio_loading(int change)
{
    g_loading += change;
}

bool nvidia_audio_is_loading()
{
    return g_loading > 0;
}

bool nvidia_audio_effects_available()
{
    return !safe_mode() && api().ok;
}

std::unique_ptr<NvidiaAudioStream> NvidiaAudioStream::create(NvidiaAudioEffect effect, float intensity)
{
    if (!nvidia_audio_effects_available())
        return nullptr;
    const Api &a = api();
    const char *name = effect == NvidiaAudioEffect::NoiseRemoval  ? "denoiser"
                       : effect == NvidiaAudioEffect::EchoRemoval ? "dereverb"
                                                                  : "dereverb_denoiser";
    std::unique_ptr<NvidiaAudioStream> stream(new NvidiaAudioStream);
    int status = a.createEffect(name, &stream->m_handle);
    if (status != 0 || !stream->m_handle) {
        std::fprintf(stderr, "[nvidia] audio effect %s: create failed (%d)\n", name, status);
        stream->m_handle = nullptr;
        return nullptr;
    }
    const std::string model = utf8(a.folder / L"models" / (std::string(name) + "_48k.trtpkg"));
    a.setU32(stream->m_handle, "input_sample_rate", 48000);
    a.setU32(stream->m_handle, "output_sample_rate", 48000);
    a.setString(stream->m_handle, "model_path", model.c_str());
    stream->setIntensity(intensity);
    status = a.load(stream->m_handle);
    if (status != 0) {
        std::fprintf(stderr, "[nvidia] audio effect %s: load failed (%d)\n", name, status);
        return nullptr;
    }
    unsigned frame = 0;
    if (a.getU32(stream->m_handle, "num_input_samples_per_frame", &frame) == 0 && frame > 0 && frame <= 4800)
        stream->m_frame = frame;
    return stream;
}

NvidiaAudioStream::~NvidiaAudioStream()
{
    if (m_handle)
        api().destroyEffect(m_handle);
}

void NvidiaAudioStream::setIntensity(float intensity)
{
    api().setFloat(m_handle, "intensity_ratio", intensity);
}

bool NvidiaAudioStream::run(const float *in, float *out)
{
    const float *inputs[1] = {in};
    float *outputs[1] = {out};
    return api().run(m_handle, inputs, outputs, m_frame, 1) == 0;
}

} // namespace flux::broadcaster::media
