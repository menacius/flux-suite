#include "audio-monitor.h"

#include <windows.h>

#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace flux::broadcaster::media {

using Microsoft::WRL::ComPtr;

namespace {

std::wstring widen(const std::string &text)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(size > 0 ? size - 1 : 0, L'\0');
    if (size > 1)
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}

constexpr std::size_t frames_for(double seconds)
{
    return std::size_t(seconds * kAudioRate);
}

} // namespace

AudioMonitor::AudioMonitor(std::string deviceId) : m_deviceId(std::move(deviceId))
{
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread([this] { run(); });
}

AudioMonitor::~AudioMonitor()
{
    m_stopping = true;
    if (m_stopEvent)
        SetEvent(m_stopEvent);
    if (m_thread.joinable())
        m_thread.join();
    if (m_stopEvent)
        CloseHandle(m_stopEvent);
}

std::string AudioMonitor::status() const
{
    std::lock_guard lock(m_statusMutex);
    return m_status;
}

void AudioMonitor::push(const float *samples, std::uint32_t frames)
{
    std::lock_guard lock(m_mutex);
    m_buffer.insert(m_buffer.end(), samples, samples + std::size_t(frames) * kAudioChannels);
    /* The device plays slower than the media clock, or stopped: drop the
     * oldest samples back to the starting depth. */
    const std::size_t most = frames_for(kMaxSeconds) * kAudioChannels;
    if (m_buffer.size() > most)
        m_buffer.erase(m_buffer.begin(),
                       m_buffer.begin() + std::ptrdiff_t(m_buffer.size() - frames_for(kStartSeconds) * kAudioChannels));
}

void AudioMonitor::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster audio monitor");
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    while (!m_stopping) {
        if (!playOnce() && !m_stopping) {
            std::fprintf(stderr, "[audio] monitor on %s failed: %s; trying again\n",
                         m_deviceId.empty() ? "the default device" : m_deviceId.c_str(), status().c_str());
            WaitForSingleObject(m_stopEvent, 2000); /* device missing or lost: try again */
        }
    }
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
    if (com)
        CoUninitialize();
}

bool AudioMonitor::playOnce()
{
    const auto setStatus = [this](std::string text) {
        std::lock_guard lock(m_statusMutex);
        m_status = std::move(text);
    };
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        setStatus("Audio system unavailable");
        return false;
    }
    ComPtr<IMMDevice> device;
    HRESULT hr = m_deviceId.empty() ? enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)
                                    : enumerator->GetDevice(widen(m_deviceId).c_str(), &device);
    if (FAILED(hr)) {
        setStatus("Device not found");
        return false;
    }
    ComPtr<IAudioClient> client;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) {
        setStatus("Device unavailable");
        return false;
    }
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = WORD(kAudioChannels);
    format.Format.nSamplesPerSec = kAudioRate;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = WORD(kAudioChannels * 4);
    format.Format.nAvgBytesPerSec = kAudioRate * format.Format.nBlockAlign;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                            300'000 /* 30 ms */, 0, reinterpret_cast<WAVEFORMATEX *>(&format), nullptr);
    if (FAILED(hr)) {
        setStatus("Device refused the format");
        return false;
    }
    UINT32 bufferFrames = 0;
    ComPtr<IAudioRenderClient> render;
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    client->SetEventHandle(ready);
    if (FAILED(client->GetBufferSize(&bufferFrames)) || FAILED(client->GetService(IID_PPV_ARGS(&render)))) {
        CloseHandle(ready);
        setStatus("Device unavailable");
        return false;
    }
    /* Start with silence in the device buffer. */
    BYTE *data = nullptr;
    if (SUCCEEDED(render->GetBuffer(bufferFrames, &data)))
        render->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    if (FAILED(client->Start())) {
        CloseHandle(ready);
        setStatus("Device unavailable");
        return false;
    }
    {
        std::lock_guard lock(m_mutex);
        m_started = false;
    }
    setStatus("Monitoring");

    bool ok = true;
    HANDLE handles[] = {static_cast<HANDLE>(m_stopEvent), ready};
    while (!m_stopping && ok) {
        WaitForMultipleObjects(2, handles, FALSE, 50);
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) {
            ok = false; /* the device went away */
            break;
        }
        const UINT32 frames = bufferFrames - padding;
        if (frames == 0)
            continue;
        if (FAILED(render->GetBuffer(frames, &data))) {
            ok = false;
            break;
        }
        auto *out = reinterpret_cast<float *>(data);
        UINT32 copied = 0;
        {
            std::lock_guard lock(m_mutex);
            const std::size_t available = m_buffer.size() / kAudioChannels;
            if (!m_started && available >= frames_for(kStartSeconds))
                m_started = true;
            if (m_started) {
                copied = UINT32(std::min<std::size_t>(frames, available));
                std::copy_n(m_buffer.begin(), std::size_t(copied) * kAudioChannels, out);
                m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(copied) * kAudioChannels);
                /* Ran dry: wait for the starting depth again. */
                if (copied < frames)
                    m_started = false;
            }
        }
        if (copied < frames)
            std::memset(out + std::size_t(copied) * kAudioChannels, 0,
                        std::size_t(frames - copied) * kAudioChannels * sizeof(float));
        render->ReleaseBuffer(frames, 0);
    }
    client->Stop();
    CloseHandle(ready);
    if (!m_stopping)
        setStatus("Device lost");
    return ok;
}

} // namespace flux::broadcaster::media
