#include "audio-out.h"

#include <windows.h>

#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace flux::vision {

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kRate = 48000, kBlock = 480;
constexpr std::size_t kAhead = std::size_t(kRate * 0.1); /* samples kept ready */

double now()
{
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return double(count.QuadPart) / double(frequency.QuadPart);
}

} // namespace

AudioOut::AudioOut()
{
    m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_mixer = std::thread([this] { mixer(); });
    m_device = std::thread([this] { device(); });
}

AudioOut::~AudioOut()
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
        m_active = false;
    }
    m_wake.notify_all();
    SetEvent(m_event);
    m_mixer.join();
    m_device.join();
    CloseHandle(m_event);
}

void AudioOut::setDevice(const QString &id)
{
    std::lock_guard lock(m_mutex);
    if (m_id == id)
        return;
    m_id = id;
    m_reopen = true;
    SetEvent(m_event);
}

void AudioOut::start(Pull pull)
{
    stop();
    {
        std::lock_guard pulling(m_pullMutex);
        m_pull = std::move(pull);
    }
    std::lock_guard lock(m_mutex);
    ++m_session;
    m_ready.clear();
    m_active = true;
    m_began = -1;
    m_given = 0;
    m_wall = 0;
    m_base = 0;
    m_wake.notify_all();
}

void AudioOut::stop()
{
    {
        std::lock_guard lock(m_mutex);
        m_active = false;
        m_ready.clear();
    }
    std::lock_guard pulling(m_pullMutex);
    m_pull = nullptr;
}

double AudioOut::played() const
{
    std::lock_guard lock(m_mutex);
    if (!m_active)
        return 0;
    if (!m_open)
        return m_wall > 0 ? std::max(0.0, now() - m_wall) : 0;
    if (m_began < 0)
        return m_base;
    const double heard = m_heard + (now() - m_heardAt) * kRate;
    return m_base + std::clamp(heard - m_began, 0.0, m_given) / kRate;
}

void AudioOut::mixer()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Vision mixer");
    std::vector<float> block(kBlock * 2);
    std::unique_lock lock(m_mutex);
    double drained = 0;
    while (!m_quit) {
        if (!m_active) {
            m_wake.wait(lock, [this] { return m_quit || m_active; });
            drained = 0;
            continue;
        }
        if (!m_open && m_wall > 0) {
            /* Nobody takes it: it goes by as if it had been heard. */
            const double due = (now() - m_wall) * kRate;
            while (drained < due && m_ready.size() >= 2) {
                m_ready.pop_front();
                m_ready.pop_front();
                ++drained;
            }
        }
        if (m_ready.size() / 2 >= kAhead) {
            if (!m_open && m_wall <= 0) {
                m_wall = now();
                drained = 0;
            }
            m_wake.wait_for(lock, std::chrono::milliseconds(5));
            continue;
        }
        const std::uint64_t session = m_session;
        lock.unlock();
        bool made = false;
        {
            std::lock_guard pulling(m_pullMutex);
            if (m_pull) {
                m_pull(block.data(), kBlock);
                made = true;
            }
        }
        lock.lock();
        if (made && session == m_session && m_active)
            m_ready.insert(m_ready.end(), block.begin(), block.end());
    }
}

void AudioOut::device()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Vision sound");
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    DWORD index = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &index);
    for (;;) {
        {
            std::lock_guard lock(m_mutex);
            if (m_quit)
                break;
            m_reopen = false;
        }
        const bool ended = playOnce();
        {
            std::lock_guard lock(m_mutex);
            if (m_open || m_wall <= 0) {
                /* The clock goes on from where the device left it. */
                const double at = m_base + (m_began >= 0 ? std::clamp(m_heard - m_began, 0.0, m_given) / kRate : 0);
                m_wall = m_active && m_open ? now() - at : 0;
            }
            m_open = false;
        }
        if (!ended)
            WaitForSingleObject(m_event, 2000);
    }
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
    if (com)
        CoUninitialize();
}

/* False when there is no device, or it went. */
bool AudioOut::playOnce()
{
    QString id;
    {
        std::lock_guard lock(m_mutex);
        id = m_id;
    }
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
        return false;
    if (id.isEmpty() || FAILED(devices->GetDevice(reinterpret_cast<const wchar_t *>(id.utf16()), &endpoint)))
        if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint)))
            return false;
    if (FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
        return false;
    WAVEFORMATEXTENSIBLE format{};
    format.Format = {WAVE_FORMAT_EXTENSIBLE, 2, kRate, kRate * 8, 8, 32, sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)};
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                  AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                  300'000, 0, &format.Format, nullptr)))
        return false;
    UINT32 size = 0;
    ComPtr<IAudioRenderClient> render;
    ComPtr<IAudioClock> clock;
    UINT64 frequency = 0;
    client->SetEventHandle(static_cast<HANDLE>(m_event));
    if (FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&render))) ||
        FAILED(client->GetService(IID_PPV_ARGS(&clock))) || FAILED(clock->GetFrequency(&frequency)) || !frequency)
        return false;
    BYTE *data = nullptr;
    double written = 0;
    if (SUCCEEDED(render->GetBuffer(size, &data))) {
        render->ReleaseBuffer(size, AUDCLNT_BUFFERFLAGS_SILENT);
        written = size;
    }
    if (FAILED(client->Start()))
        return false;
    {
        std::lock_guard lock(m_mutex);
        /* Playing already, on the computer's clock: what was heard counts. */
        m_base = m_active && m_wall > 0 ? std::max(0.0, now() - m_wall) : 0;
        m_began = -1;
        m_given = 0;
        m_open = true;
    }
    bool ended = false, lost = false;
    while (!ended && !lost) {
        WaitForSingleObject(m_event, 100);
        UINT32 padding = 0;
        UINT64 position = 0, at = 0;
        if (FAILED(client->GetCurrentPadding(&padding)) || FAILED(clock->GetPosition(&position, &at))) {
            lost = true;
            break;
        }
        const UINT32 room = size - padding;
        if (room && FAILED(render->GetBuffer(room, &data))) {
            lost = true;
            break;
        }
        UINT32 copied = 0;
        {
            std::lock_guard lock(m_mutex);
            ended = m_quit || m_reopen;
            m_heard = double(position) * kRate / double(frequency);
            m_heardAt = double(at) / 1e7;
            /* It starts once there is some, so that it does not stutter. */
            if (m_active && room && (m_began >= 0 || m_ready.size() / 2 >= kAhead / 2)) {
                copied = UINT32(std::min<std::size_t>(room, m_ready.size() / 2));
                if (copied && m_began < 0)
                    m_began = written;
                const float gain = m_gain;
                auto *out = reinterpret_cast<float *>(data);
                for (UINT32 i = 0; i < copied * 2; ++i)
                    out[i] = std::clamp(m_ready[i] * gain, -1.0f, 1.0f);
                m_ready.erase(m_ready.begin(), m_ready.begin() + std::ptrdiff_t(copied) * 2);
                /* Too late for some: the clock waits with the sound. */
                if (copied < room && m_began >= 0)
                    m_began += room - copied;
                m_given += copied;
            }
        }
        if (room) {
            std::memset(data + std::size_t(copied) * 8, 0, std::size_t(room - copied) * 8);
            render->ReleaseBuffer(room, 0);
            written += room;
        }
        m_wake.notify_one();
    }
    client->Stop();
    return ended;
}

} // namespace flux::vision
