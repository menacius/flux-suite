#include "audio-out.h"

#include "engine/media/asio-driver.h"
#include "engine/media/asio-input.h"

#include <windows.h>

#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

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

using namespace broadcaster::media;

/* One sample into a device's buffer, in the format it takes. */
void put_sample(void *buffer, std::size_t index, long type, float value)
{
    const double v = std::clamp(double(value), -1.0, 1.0);
    const auto whole = [&](double scale) { return std::int32_t(std::lround(v * (scale - 1))); };
    switch (type) {
    case kInt16: static_cast<std::int16_t *>(buffer)[index] = std::int16_t(whole(32768)); break;
    case kInt24: {
        const std::int32_t s = whole(8388608);
        std::memcpy(static_cast<std::uint8_t *>(buffer) + index * 3, &s, 3);
        break;
    }
    case kInt32: static_cast<std::int32_t *>(buffer)[index] = std::int32_t(std::llround(v * 2147483647.0)); break;
    case kFloat32: static_cast<float *>(buffer)[index] = float(v); break;
    case kFloat64: static_cast<double *>(buffer)[index] = v; break;
    case kInt32In16: static_cast<std::int32_t *>(buffer)[index] = whole(32768); break;
    case kInt32In18: static_cast<std::int32_t *>(buffer)[index] = whole(131072); break;
    case kInt32In20: static_cast<std::int32_t *>(buffer)[index] = whole(524288); break;
    case kInt32In24: static_cast<std::int32_t *>(buffer)[index] = whole(8388608); break;
    default: break;
    }
}

std::size_t sample_size(long type) { return type == kInt16 ? 2 : type == kInt24 ? 3 : type == kFloat64 ? 8 : 4; }

WAVEFORMATEXTENSIBLE wave(long type, int bits = 0)
{
    WAVEFORMATEXTENSIBLE format{};
    const WORD size = WORD(sample_size(type));
    format.Format = {WAVE_FORMAT_EXTENSIBLE, 2, kRate, DWORD(kRate * 2 * size), WORD(2 * size), WORD(8 * size),
                     sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)};
    format.Samples.wValidBitsPerSample = WORD(bits ? bits : 8 * size);
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = type == kFloat32 ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return format;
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

void AudioOut::setDevice(const Choice &choice)
{
    std::lock_guard lock(m_mutex);
    if (m_choice == choice)
        return;
    m_choice = choice;
    m_reopen = true;
    SetEvent(m_event);
}

AudioOut::State AudioOut::state() const
{
    std::lock_guard lock(m_mutex);
    return m_state;
}

void AudioOut::setTold(std::function<void()> told)
{
    std::lock_guard lock(m_mutex);
    m_told = std::move(told);
}

void AudioOut::openPanel()
{
    std::lock_guard lock(m_mutex);
    m_panel = true;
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
        Choice choice;
        {
            std::lock_guard lock(m_mutex);
            if (m_quit)
                break;
            m_reopen = false;
            m_panel = false;
            choice = m_choice;
        }
        End end = End::Refused;
        QString problem;
        if (choice.engine == Engine::Asio) {
            /* On a thread of its own: drivers want a single-threaded one. */
            std::thread([&] { end = playAsio(choice, problem); }).join();
            if (end == End::Refused)
                end = playWindows({}, problem);
        } else {
            end = playWindows(choice, {});
        }
        {
            std::lock_guard lock(m_mutex);
            if (m_open || m_wall <= 0) {
                /* The clock goes on from where the device left it. */
                const double at = m_base + (m_began >= 0 ? std::clamp(m_heard - m_began, 0.0, m_given) / kRate : 0);
                m_wall = m_active && m_open ? now() - at : 0;
            }
            m_open = false;
        }
        if (end == End::Refused) {
            State none;
            none.problem = problem.isEmpty() ? tr("There is no device to play on") : problem;
            opened(none);
        }
        if (end != End::Asked && !asked())
            WaitForSingleObject(m_event, end == End::Lost ? 200 : 2000);
    }
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
    if (com)
        CoUninitialize();
}

bool AudioOut::asked() const
{
    std::lock_guard lock(m_mutex);
    return m_quit || m_reopen;
}

void AudioOut::opened(State state)
{
    std::function<void()> told;
    {
        std::lock_guard lock(m_mutex);
        if (state.open) {
            /* Playing already, on the computer's clock: what was heard counts. */
            m_base = m_active && m_wall > 0 ? std::max(0.0, now() - m_wall) : 0;
            m_began = -1;
            m_given = 0;
            m_open = true;
        } else if (state.problem == m_state.problem && !m_state.open) {
            return; /* tried again, and the same */
        }
        m_state = std::move(state);
        told = m_told;
    }
    if (told)
        told();
}

void AudioOut::take(float *out, std::uint32_t room, double written, double heard, double at)
{
    std::uint32_t copied = 0;
    {
        std::lock_guard lock(m_mutex);
        m_heard = heard;
        m_heardAt = at;
        /* It starts once there is some, so that it does not stutter. */
        if (m_active && room && (m_began >= 0 || m_ready.size() / 2 >= kAhead / 2)) {
            copied = std::uint32_t(std::min<std::size_t>(room, m_ready.size() / 2));
            if (copied && m_began < 0)
                m_began = written;
            const float gain = m_gain;
            for (std::uint32_t i = 0; i < copied * 2; ++i)
                out[i] = std::clamp(m_ready[i] * gain, -1.0f, 1.0f);
            m_ready.erase(m_ready.begin(), m_ready.begin() + std::ptrdiff_t(copied) * 2);
            /* Too late for some: the clock waits with the sound. */
            if (copied < room && m_began >= 0)
                m_began += room - copied;
            m_given += copied;
        }
    }
    std::fill(out + std::size_t(copied) * 2, out + std::size_t(room) * 2, 0.0f);
    m_wake.notify_one();
}

/* ---- Windows: through its mixer, or the device by itself ---- */

AudioOut::End AudioOut::playWindows(const Choice &choice, const QString &problem)
{
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
        return End::Refused;
    if (choice.id.isEmpty() || FAILED(devices->GetDevice(reinterpret_cast<const wchar_t *>(choice.id.utf16()), &endpoint)))
        if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint)))
            return End::Refused;
    const bool exclusive = choice.engine == Engine::Exclusive;
    long type = kFloat32;
    if (exclusive) {
        HRESULT result = AUDCLNT_E_UNSUPPORTED_FORMAT;
        /* The best it takes: most take whole numbers only. */
        struct Way {
            long type;
            int bits;
        };
        for (const Way way : {Way{kInt32, 32}, Way{kInt32, 24}, Way{kInt24, 24}, Way{kFloat32, 32}, Way{kInt16, 16}}) {
            type = way.type;
            const WAVEFORMATEXTENSIBLE format = wave(type, way.bits);
            client.Reset();
            if (FAILED(result = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
                break;
            if (FAILED(result = client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &format.Format, nullptr)))
                continue;
            REFERENCE_TIME usual = 0, least = 0;
            client->GetDevicePeriod(&usual, &least);
            REFERENCE_TIME period = std::max(usual, least);
            result = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, period, period,
                                        &format.Format, nullptr);
            if (UINT32 size = 0; result == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED && SUCCEEDED(client->GetBufferSize(&size))) {
                /* It says what size it wants, to a client made again. */
                period = REFERENCE_TIME(10'000'000.0 / kRate * size + 0.5);
                client.Reset();
                if (FAILED(result = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
                    break;
                result = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, period, period,
                                            &format.Format, nullptr);
            }
            if (SUCCEEDED(result) || result != AUDCLNT_E_UNSUPPORTED_FORMAT)
                break;
        }
        if (FAILED(result)) {
            client.Reset();
            endpoint.Reset();
            Choice shared = choice;
            shared.engine = Engine::Shared;
            return playWindows(shared, result == AUDCLNT_E_DEVICE_IN_USE ? tr("Another program uses the device by itself")
                                       : result == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED
                                           ? tr("Windows' settings for the device do not let a program have it for itself")
                                       : result == AUDCLNT_E_UNSUPPORTED_FORMAT ? tr("The device does not play 48 kHz stereo by itself")
                                                                                : tr("The device could not be had for this program only"));
        }
    } else {
        const WAVEFORMATEXTENSIBLE format = wave(type);
        if (FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)) ||
            FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                          AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                      300'000, 0, &format.Format, nullptr)))
            return End::Refused;
    }
    UINT32 size = 0;
    ComPtr<IAudioRenderClient> render;
    ComPtr<IAudioClock> clock;
    UINT64 frequency = 0;
    client->SetEventHandle(static_cast<HANDLE>(m_event));
    if (FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&render))) ||
        FAILED(client->GetService(IID_PPV_ARGS(&clock))) || FAILED(clock->GetFrequency(&frequency)) || !frequency)
        return End::Refused;
    BYTE *data = nullptr;
    double written = 0;
    if (SUCCEEDED(render->GetBuffer(size, &data))) {
        render->ReleaseBuffer(size, AUDCLNT_BUFFERFLAGS_SILENT);
        written = size;
    }
    if (FAILED(client->Start()))
        return End::Refused;
    State state;
    state.open = true;
    state.problem = problem;
    state.buffer = int(size);
    REFERENCE_TIME latency = 0;
    client->GetStreamLatency(&latency);
    state.latency = double(size) / kRate + double(latency) / 1e7;
    opened(state);
    std::vector<float> block(std::size_t(size) * 2);
    End end = End::Lost;
    for (int quiet = 0;;) {
        const bool woke = WaitForSingleObject(m_event, 100) == WAIT_OBJECT_0;
        if (asked()) {
            end = End::Asked;
            break;
        }
        UINT32 room = size;
        UINT64 position = 0, at = 0;
        if (exclusive) {
            /* A whole buffer each time it asks, and only then. */
            if (!woke && ++quiet < 20)
                continue;
            if (!woke)
                break;
            quiet = 0;
        } else {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding)))
                break;
            room = size - padding;
        }
        if (FAILED(clock->GetPosition(&position, &at)))
            break;
        if (room) {
            const HRESULT got = render->GetBuffer(room, &data);
            if (exclusive && got == AUDCLNT_E_BUFFER_TOO_LARGE)
                continue; /* woken by something else */
            if (FAILED(got))
                break;
        }
        take(block.data(), room, written, double(position) * kRate / double(frequency), double(at) / 1e7);
        if (room) {
            if (type == kFloat32)
                std::memcpy(data, block.data(), std::size_t(room) * 8);
            else
                for (std::size_t i = 0; i < std::size_t(room) * 2; ++i)
                    put_sample(data, i, type, block[i]);
            render->ReleaseBuffer(room, 0);
            written += room;
        }
    }
    client->Stop();
    return end;
}

/* ---- ASIO ---- */

/* The driver calls functions that carry nothing of ours: there is one of
 * these at a time. */
struct AsioOut {
    AudioOut *out = nullptr;
    AsioBufferInfo buffers[2] = {};
    long types[2] = {};
    long size = 0, latency = 0;
    double written = 0;
    std::vector<float> block;
    std::atomic<bool> reset{false};
    std::atomic<double> last{0};
    IAsioDriver *driver = nullptr;
    bool tellReady = false;

    static inline std::atomic<AsioOut *> s_now{nullptr};

    void play(long index)
    {
        const double at = now();
        last = at;
        /* What goes in now is heard after the driver's latency. */
        out->take(block.data(), std::uint32_t(size), written, written - double(latency), at);
        for (int side = 0; side < 2; ++side)
            if (void *buffer = buffers[side].buffers[index & 1])
                for (long i = 0; i < size; ++i)
                    put_sample(buffer, std::size_t(i), types[side], block[std::size_t(i) * 2 + std::size_t(side)]);
        written += double(size);
        if (tellReady)
            driver->outputReady();
    }
    static void bufferSwitch(long index, long)
    {
        if (AsioOut *one = s_now)
            one->play(index);
    }
    static void rateChanged(double rate)
    {
        if (AsioOut *one = s_now; one && std::abs(rate - kRate) > 1)
            one->reset = true;
    }
    static long message(long selector, long value, void *, double *)
    {
        switch (selector) {
        case kSelectorSupported:
            return value == kEngineVersion || value == kResetRequest || value == kBufferSizeChange || value == kResyncRequest ||
                   value == kLatenciesChanged;
        case kEngineVersion: return 2;
        case kResetRequest:
        case kBufferSizeChange:
            if (AsioOut *one = s_now)
                one->reset = true;
            return 1;
        case kResyncRequest:
        case kLatenciesChanged: return 1;
        default: return 0;
        }
    }
    static void *timeInfo(void *time, long index, long direct)
    {
        bufferSwitch(index, direct);
        return time;
    }
};

AudioOut::End AudioOut::playAsio(const Choice &choice, QString &problem)
{
    SetThreadDescription(GetCurrentThread(), L"Flux Vision ASIO");
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    const auto session = [&]() -> End {
        const QString name = choice.id.mid(int(std::strlen(kAsioPrefix)));
        CLSID id;
        IAsioDriver *driver = nullptr;
        /* A driver's interface id is its class id. */
        if (FAILED(CLSIDFromString(reinterpret_cast<const wchar_t *>(name.utf16()), &id)) ||
            FAILED(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, id, reinterpret_cast<void **>(&driver))) || !driver) {
            problem = choice.id.isEmpty() ? tr("No ASIO driver is chosen") : tr("The ASIO driver did not load");
            return End::Refused;
        }
        const std::unique_ptr<IAsioDriver, void (*)(IAsioDriver *)> release(driver, [](IAsioDriver *d) { d->Release(); });
        const auto refused = [&](const QString &what) {
            char text[256] = {};
            driver->getErrorMessage(text);
            text[sizeof text - 1] = 0;
            problem = text[0] ? what + QStringLiteral(": ") + QString::fromLocal8Bit(text) : what;
            return End::Refused;
        };
        if (!driver->init(GetDesktopWindow()))
            return refused(tr("The ASIO device did not open"));
        long inputs = 0, outputs = 0;
        if (driver->getChannels(&inputs, &outputs) != kAsioOk || outputs <= 0)
            return refused(tr("The ASIO device has no outputs"));
        if (driver->canSampleRate(kRate) != kAsioOk || driver->setSampleRate(kRate) != kAsioOk) {
            double rate = 0;
            if (driver->getSampleRate(&rate) != kAsioOk || std::abs(rate - kRate) > 1)
                return refused(tr("The ASIO device does not play at 48 kHz"));
        }
        long least = 0, most = 0, preferred = 0, steps = 0;
        if (driver->getBufferSize(&least, &most, &preferred, &steps) != kAsioOk || preferred <= 0)
            return refused(tr("The ASIO device gave no buffer size"));
        State state;
        for (long i = 0; i < std::min(outputs, 64L); ++i) {
            AsioChannelInfo info{};
            info.channel = i;
            driver->getChannelInfo(&info);
            info.name[sizeof info.name - 1] = 0;
            state.outputs << QString::fromLocal8Bit(info.name).trimmed();
        }
        AsioOut play;
        play.out = this;
        play.driver = driver;
        const long left = choice.channel < outputs ? std::max(0, choice.channel) : 0;
        const long count = left + 1 < outputs ? 2 : 1;
        for (long i = 0; i < count; ++i) {
            play.buffers[i].channel = left + i;
            AsioChannelInfo info{};
            info.channel = left + i;
            driver->getChannelInfo(&info);
            if (!known_type(info.type)) {
                problem = tr("The ASIO device takes sound in a way that is not known (%1)").arg(info.type);
                return End::Refused;
            }
            play.types[i] = info.type;
        }
        play.size = preferred;
        play.block.resize(std::size_t(preferred) * 2);
        AsioCallbacks callbacks{AsioOut::bufferSwitch, AsioOut::rateChanged, AsioOut::message, AsioOut::timeInfo};
        if (driver->createBuffers(play.buffers, count, preferred, &callbacks) != kAsioOk)
            return refused(tr("The ASIO device gave no buffers"));
        for (long i = 0; i < count; ++i)
            for (void *buffer : play.buffers[i].buffers)
                if (buffer)
                    std::memset(buffer, 0, std::size_t(preferred) * sample_size(play.types[i]));
        long in = 0;
        if (driver->getLatencies(&in, &play.latency) != kAsioOk || play.latency <= 0)
            play.latency = preferred * 2;
        play.tellReady = driver->outputReady() == kAsioOk;
        play.last = now();
        End end = End::Lost;
        AsioOut::s_now = &play;
        if (driver->start() != kAsioOk) {
            end = refused(tr("The ASIO device did not start"));
        } else {
            state.open = true;
            state.buffer = int(preferred);
            state.latency = double(play.latency) / kRate;
            opened(state);
            for (;;) {
                MsgWaitForMultipleObjects(1, &m_event, FALSE, 100, QS_ALLINPUT);
                /* Drivers may use window messages on their thread. */
                for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (asked()) {
                    end = End::Asked;
                    break;
                }
                bool panel = false;
                {
                    std::lock_guard lock(m_mutex);
                    panel = std::exchange(m_panel, false);
                }
                if (panel)
                    driver->controlPanel();
                if (play.reset)
                    break;
                if (now() - play.last > 3.0) {
                    problem = tr("The ASIO device stopped");
                    end = End::Refused;
                    break;
                }
            }
            driver->stop();
        }
        AsioOut::s_now = nullptr;
        driver->disposeBuffers();
        return end;
    };
    const End end = session();
    if (com)
        CoUninitialize();
    return end;
}

} // namespace flux::vision
