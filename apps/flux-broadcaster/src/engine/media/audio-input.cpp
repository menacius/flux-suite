#include "audio-input.h"

#include "media-clock.h"

#include <windows.h>

#include <audioclient.h>
#include <initguid.h> /* defines PKEY_Device_FriendlyName here */
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <audioclientactivationparams.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstdio>
#include <cmath>

namespace flux::broadcaster::media {

using Microsoft::WRL::ComPtr;

namespace {

constexpr double kResyncSeconds = 0.05;   /* beyond this the buffer jumps */
constexpr double kDriftSeconds = 0.002;   /* beyond this a sample is added or dropped */
constexpr double kMaxBufferSeconds = 2.0;

std::string narrow(const wchar_t *text)
{
    if (!text)
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? size - 1 : 0, '\0');
    if (size > 1)
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string &text)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(size > 0 ? size - 1 : 0, L'\0');
    if (size > 1)
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}

struct ComScope {
    bool initialized = false;
    ComScope() { initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComScope()
    {
        if (initialized)
            CoUninitialize();
    }
};

/* WASAPI reports QPC positions in 100 ns units. */
double seconds_from_wasapi(UINT64 position)
{
    const std::int64_t frequency = qpc_frequency();
    const std::int64_t ticks = std::int64_t(position / 10'000'000) * frequency +
                               std::int64_t(position % 10'000'000) * frequency / 10'000'000;
    return seconds_from_qpc(ticks);
}

} // namespace

const char *audio_input_kind_id(AudioInputKind kind)
{
    switch (kind) {
    case AudioInputKind::OutputCapture: return "desktop";
    case AudioInputKind::InputCapture: return "input";
    case AudioInputKind::Tone: return "tone";
    }
    return "input";
}

bool audio_input_kind_from_id(const std::string &id, AudioInputKind &kind)
{
    if (id == "desktop")
        kind = AudioInputKind::OutputCapture;
    else if (id == "input")
        kind = AudioInputKind::InputCapture;
    else if (id == "tone")
        kind = AudioInputKind::Tone;
    else
        return false;
    return true;
}

namespace {
std::mutex g_deviceNamesMutex;
std::map<std::string, std::string> g_deviceNames;
} // namespace

void set_device_names(std::map<std::string, std::string> names)
{
    std::erase_if(names, [](const auto &entry) { return entry.first.empty() || entry.second.empty(); });
    std::lock_guard lock(g_deviceNamesMutex);
    g_deviceNames = std::move(names);
}

std::string device_name(const std::string &id, const std::string &fallback)
{
    std::lock_guard lock(g_deviceNamesMutex);
    const auto found = g_deviceNames.find(id);
    return found != g_deviceNames.end() ? found->second : fallback;
}

std::vector<AudioDevice> list_audio_devices(bool outputs)
{
    ComScope com;
    std::vector<AudioDevice> devices;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
        return devices;
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(outputs ? eRender : eCapture, DEVICE_STATE_ACTIVE, &collection)))
        return devices;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device)))
            continue;
        LPWSTR id = nullptr;
        device->GetId(&id);
        AudioDevice entry;
        entry.id = narrow(id);
        CoTaskMemFree(id);
        ComPtr<IPropertyStore> properties;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
            PROPVARIANT name;
            PropVariantInit(&name);
            if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR)
                entry.deviceName = narrow(name.pwszVal);
            PropVariantClear(&name);
        }
        entry.name = device_name(entry.id, entry.deviceName);
        devices.push_back(std::move(entry));
    }
    return devices;
}

std::string default_audio_device(bool outputs)
{
    ComScope com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->GetDefaultAudioEndpoint(outputs ? eRender : eCapture, eConsole, &device)))
        return {};
    LPWSTR id = nullptr;
    if (FAILED(device->GetId(&id)))
        return {};
    std::string result = narrow(id);
    CoTaskMemFree(id);
    return result;
}

/* ---- AudioInput: samples on the media time line ---- */

void AudioInput::reset()
{
    std::lock_guard lock(m_mutex);
    m_buffer.clear();
    m_haveTime = false;
    m_error = 0;
}

bool AudioInput::empty() const
{
    std::lock_guard lock(m_mutex);
    return m_buffer.empty();
}

void AudioInput::shiftTime(double seconds)
{
    std::lock_guard lock(m_mutex);
    m_frontTime += seconds;
}

void LevelEnvelope::set(double time, float level)
{
    std::lock_guard lock(m_mutex);
    const std::size_t size = m_points.size();
    if (m_count > 0) {
        Point &last = m_points[(m_count - 1) % size];
        if (time <= last.time) {
            last.level = level;
            return;
        }
        /* A level that holds is two points, its start and its end so far. */
        if (m_count > 1 && last.level == level && m_points[(m_count - 2) % size].level == level) {
            last.time = time;
            return;
        }
    }
    m_points[m_count++ % size] = {time, level};
}

float LevelEnvelope::at(double time) const
{
    std::lock_guard lock(m_mutex);
    const std::size_t size = m_points.size();
    if (m_count == 0)
        return 0.0f;
    const std::size_t kept = std::min(m_count, size);
    const Point *later = nullptr;
    for (std::size_t i = 0; i < kept; ++i) {
        const Point &point = m_points[(m_count - 1 - i) % size];
        if (point.time <= time) {
            if (!later)
                return point.level;
            const double t = (time - point.time) / (later->time - point.time);
            return point.level + (later->level - point.level) * float(t);
        }
        later = &point;
    }
    return later->level;
}

void AudioInput::push(const float *samples, std::uint32_t frames, double time)
{
    std::lock_guard lock(m_mutex);
    pushLocked(samples, frames, time);
}

void AudioInput::pushSilence(std::uint32_t frames, double time)
{
    std::vector<float> zeros(std::size_t(frames) * kAudioChannels, 0.0f);
    push(zeros.data(), frames, time);
}

AudioInputStats AudioInput::stats() const
{
    std::lock_guard lock(m_mutex);
    return m_stats;
}

void AudioInput::pushLocked(const float *samples, std::uint32_t frames, double time)
{
    if (m_stats.frames == 0)
        m_stats.firstTime = time;
    m_stats.frames += frames;
    m_stats.lastTime = time;
    const auto append = [&] { m_buffer.insert(m_buffer.end(), samples, samples + std::size_t(frames) * kAudioChannels); };
    const std::size_t buffered = m_buffer.size() / kAudioChannels;

    if (!m_haveTime || buffered == 0) {
        m_frontTime = time;
        m_haveTime = true;
        m_error = 0;
        append();
        return;
    }

    const double expected = m_frontTime + double(buffered) / kAudioRate;
    const double error = time - expected;
    m_stats.maxError = std::max(m_stats.maxError, std::abs(error));
    if (std::abs(error) > kResyncSeconds) {
        ++m_stats.resyncs;
        if (error > 0) {
            /* A gap (the device stalled): silence keeps later samples on time. */
            const std::size_t gap = std::size_t(std::llround(error * kAudioRate));
            m_buffer.insert(m_buffer.end(), gap * kAudioChannels, 0.0f);
        } else {
            m_buffer.clear();
            m_frontTime = time;
        }
        m_error = 0;
        append();
        return;
    }

    /* Drift: the device clock runs fast or slow against QPC. One sample in
     * or out per packet corrects up to ~0.2 %, far beyond real drift. The
     * whole packet is stretched or squeezed by it: a sample repeated or left
     * out at one point would tick. */
    m_error = m_error * 0.98 + error * 0.02;
    if (m_error > kDriftSeconds && frames > 1) {
        appendResized(samples, frames, frames + 1);
        m_error -= 1.0 / kAudioRate;
        ++m_stats.inserted;
    } else if (m_error < -kDriftSeconds && frames > 1) {
        appendResized(samples, frames, frames - 1);
        m_error += 1.0 / kAudioRate;
        ++m_stats.removed;
    } else {
        append();
    }

    /* Nobody reads (no mixer yet): keep the newest seconds only. */
    const std::size_t maxFrames = std::size_t(kMaxBufferSeconds * kAudioRate);
    const std::size_t total = m_buffer.size() / kAudioChannels;
    if (total > maxFrames) {
        const std::size_t drop = total - maxFrames;
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(drop * kAudioChannels));
        m_frontTime += double(drop) / kAudioRate;
    }
}

void AudioInput::appendResized(const float *samples, std::uint32_t frames, std::uint32_t wanted)
{
    const double step = double(frames) / double(wanted);
    for (std::uint32_t i = 0; i < wanted; ++i) {
        const double at = double(i) * step;
        const std::uint32_t first = std::min(std::uint32_t(at), frames - 1);
        const std::uint32_t second = std::min(first + 1, frames - 1);
        const float share = float(at - double(first));
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            const float a = samples[std::size_t(first) * kAudioChannels + c];
            const float b = samples[std::size_t(second) * kAudioChannels + c];
            m_buffer.push_back(a + (b - a) * share);
        }
    }
}

void AudioInput::read(double start, std::uint32_t frames, float *out)
{
    std::fill(out, out + std::size_t(frames) * kAudioChannels, 0.0f);
    std::lock_guard lock(m_mutex);
    std::size_t buffered = m_buffer.size() / kAudioChannels;
    if (!m_haveTime || buffered == 0)
        return;

    const std::int64_t offset = std::llround((start - m_frontTime) * kAudioRate);
    if (offset > 0) {
        /* Samples older than the block: late, dropped. */
        const std::size_t drop = std::min<std::size_t>(std::size_t(offset), buffered);
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(drop * kAudioChannels));
        buffered -= drop;
        if (buffered == 0)
            return;
    }
    const std::uint32_t pad = offset < 0 ? std::uint32_t(std::min<std::int64_t>(-offset, frames)) : 0u;
    if (pad >= frames)
        return; /* the samples start after this block */

    const std::size_t count = std::min<std::size_t>(frames - pad, buffered);
    std::copy_n(m_buffer.begin(), count * kAudioChannels, out + std::size_t(pad) * kAudioChannels);
    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(count * kAudioChannels));
    m_frontTime = start + double(pad + count) / kAudioRate;
}

/* ---- Delayed input ---- */

namespace {

/* Windowed-sinc interpolation between samples (Kaiser window), as a table:
 * kTaps weights for each of kPhases positions between two samples. */
constexpr int kTaps = 32;
constexpr int kBefore = kTaps / 2 - 1; /* taps before the sample at or before the position */
constexpr int kPhases = 512;

const std::vector<float> &sinc_table()
{
    static const std::vector<float> table = [] {
        const auto bessel = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 40; ++k) {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        constexpr double kPi = 3.14159265358979323846, kBeta = 9.0;
        std::vector<float> weights(std::size_t(kPhases + 1) * kTaps);
        for (int phase = 0; phase <= kPhases; ++phase) {
            double row[kTaps], sum = 0;
            for (int tap = 0; tap < kTaps; ++tap) {
                const double x = double(tap - kBefore) - double(phase) / kPhases;
                const double edge = x / (kTaps / 2);
                const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x);
                row[tap] = std::abs(edge) >= 1 ? 0.0 : sinc * bessel(kBeta * std::sqrt(1 - edge * edge)) / bessel(kBeta);
                sum += row[tap];
            }
            for (int tap = 0; tap < kTaps; ++tap)
                weights[std::size_t(phase) * kTaps + std::size_t(tap)] = float(row[tap] / sum);
        }
        return weights;
    }();
    return table;
}

} // namespace

void DelayedInput::read(double start, std::uint32_t frames, float *out)
{
    if (frames == 0)
        return;
    const double target = m_delay ? m_delay() : 0.0;
    const double duration = double(frames) / kAudioRate;
    bool restart = false, fadeOut = false;
    if (!m_started || m_jumping) {
        m_applied = target;
        m_started = restart = true;
        m_jumping = m_gliding = false;
    }
    const double from = m_applied, off = target - from;
    double to = from;
    if (std::abs(off) > kJump) {
        fadeOut = m_jumping = true;
    } else {
        if (std::abs(off) > kHold)
            m_gliding = true;
        if (m_gliding) {
            const double most = (std::abs(off) > kFar ? kFastGlide : kGlide) * duration;
            if (std::abs(off) <= most) {
                to = target;
                m_gliding = false;
            } else {
                to = from + std::copysign(most, off);
            }
        }
    }
    m_applied = to;

    /* Positions of this block's first sample and of the next block's. */
    const double first = (start - from) * kAudioRate;
    const double next = (start + duration - to) * kAudioRate;
    const double step = (next - first) / double(frames);
    /* The caller's own time moved (it skipped ahead, or its offset changed). */
    if (!restart && std::abs(first - m_next) > 0.5)
        restart = true;
    m_next = next;
    if (restart) {
        m_held.clear();
        m_heldStart = first - kBefore;
    }

    /* Rounding must not turn "exactly on a sample" into "just before it". */
    constexpr double kRounding = 1e-5;
    const double begin = first - m_heldStart;
    const std::size_t needed =
        std::size_t(std::floor(begin + double(frames - 1) * step + kRounding)) + std::size_t(kTaps - kBefore);
    std::size_t held = m_held.size() / kAudioChannels;
    if (needed > held) {
        m_held.resize(needed * kAudioChannels);
        m_input->read((m_heldStart + double(held)) / kAudioRate, std::uint32_t(needed - held),
                      m_held.data() + held * kAudioChannels);
        held = needed;
    }

    const std::vector<float> &table = sinc_table();
    for (std::uint32_t f = 0; f < frames; ++f) {
        const double at = begin + double(f) * step;
        const double whole = std::floor(at + kRounding);
        const double share = std::max(0.0, at - whole);
        const float *in = m_held.data() + (std::size_t(whole) - std::size_t(kBefore)) * kAudioChannels;
        float *frame = out + std::size_t(f) * kAudioChannels;
        if (share < 2 * kRounding) { /* on a sample: as it is */
            for (std::uint32_t c = 0; c < kAudioChannels; ++c)
                frame[c] = in[std::size_t(kBefore) * kAudioChannels + c];
            continue;
        }
        const double phase = share * kPhases;
        const int row = std::min(int(phase), kPhases - 1);
        const float blend = float(phase - row);
        const float *a = table.data() + std::size_t(row) * kTaps, *b = a + kTaps;
        float sum[kAudioChannels] = {};
        for (int tap = 0; tap < kTaps; ++tap) {
            const float weight = a[tap] + (b[tap] - a[tap]) * blend;
            for (std::uint32_t c = 0; c < kAudioChannels; ++c)
                sum[c] += in[std::size_t(tap) * kAudioChannels + c] * weight;
        }
        for (std::uint32_t c = 0; c < kAudioChannels; ++c)
            frame[c] = sum[c];
    }

    /* Keep what the next block's first samples still look back at. */
    const std::size_t used = std::size_t(std::floor(next - m_heldStart + kRounding)) - std::size_t(kBefore);
    const std::size_t drop = std::min(used, held);
    m_held.erase(m_held.begin(), m_held.begin() + std::ptrdiff_t(drop * kAudioChannels));
    m_heldStart += double(drop);

    const std::uint32_t fade = std::min<std::uint32_t>(kAudioRate / 200, frames); /* 5 ms */
    for (std::uint32_t f = 0; f < fade; ++f) {
        const float gain = float(f) / float(fade);
        for (std::uint32_t c = 0; c < kAudioChannels; ++c) {
            if (restart)
                out[std::size_t(f) * kAudioChannels + c] *= gain;
            if (fadeOut)
                out[std::size_t(frames - 1 - f) * kAudioChannels + c] *= gain;
        }
    }
}

/* ---- WASAPI ---- */

WasapiInput::WasapiInput(AudioInputKind kind, std::string deviceId) : m_kind(kind), m_deviceId(std::move(deviceId))
{
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread([this] { run(); });
}

WasapiInput::~WasapiInput()
{
    m_stopping = true;
    SetEvent(m_stopEvent);
    if (m_thread.joinable())
        m_thread.join();
    CloseHandle(m_stopEvent);
}

std::string WasapiInput::status() const
{
    std::lock_guard lock(m_statusMutex);
    return m_status;
}

void WasapiInput::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster audio capture");
    ComScope com;
    while (!m_stopping) {
        m_stalled = false;
        if (!captureOnce() && !m_stopping) {
            /* Device missing or lost: try again shortly; one that only went
             * quiet opens again at once. */
            reset();
            std::fprintf(stderr, "[audio] %.3f s: capture of %s failed: %s; trying again\n", now_seconds(),
                         m_deviceId.empty() ? "the default device" : m_deviceId.c_str(), status().c_str());
            WaitForSingleObject(m_stopEvent, m_stalled ? 50 : 2000);
        }
    }
}

bool WasapiInput::captureOnce()
{
    const auto setStatus = [this](std::string text) {
        std::lock_guard lock(m_statusMutex);
        m_status = std::move(text);
    };
    const bool loopback = m_kind == AudioInputKind::OutputCapture;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        setStatus("Audio system unavailable");
        return false;
    }
    ComPtr<IMMDevice> device;
    HRESULT hr = m_deviceId.empty()
                     ? enumerator->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eConsole, &device)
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

    WAVEFORMATEX *deviceFormat = nullptr;
    if (SUCCEEDED(client->GetMixFormat(&deviceFormat)) && deviceFormat) {
        setMonoSound(deviceFormat->nChannels == 1);
        CoTaskMemFree(deviceFormat);
    }

    /* Ask for 48 kHz stereo float; WASAPI converts from the device format. */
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

    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                  AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (loopback)
        flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2'000'000 /* 200 ms */, 0,
                            reinterpret_cast<WAVEFORMATEX *>(&format), nullptr);
    if (FAILED(hr)) {
        setStatus("Device refused the format");
        return false;
    }
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    client->SetEventHandle(ready);
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || FAILED(client->Start())) {
        CloseHandle(ready);
        setStatus("Device unavailable");
        return false;
    }
    /* Loopback only delivers while something plays. A silent stream of our
     * own on the same device keeps it delivering, so the capture time line
     * never stops and restarts when sound comes and goes (inaudible). */
    ComPtr<IAudioClient> silenceClient;
    ComPtr<IAudioRenderClient> silence;
    UINT32 silenceFrames = 0;
    if (loopback && SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &silenceClient))) {
        if (SUCCEEDED(silenceClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                                1'000'000 /* 100 ms */, 0, reinterpret_cast<WAVEFORMATEX *>(&format), nullptr)) &&
            SUCCEEDED(silenceClient->GetBufferSize(&silenceFrames)) &&
            SUCCEEDED(silenceClient->GetService(IID_PPV_ARGS(&silence)))) {
            BYTE *data = nullptr;
            if (SUCCEEDED(silence->GetBuffer(silenceFrames, &data)))
                silence->ReleaseBuffer(silenceFrames, AUDCLNT_BUFFERFLAGS_SILENT);
            silenceClient->Start();
        } else {
            silence.Reset();
        }
    }
    setStatus("Capturing");

    bool ok = true;
    HANDLE handles[] = {m_stopEvent, ready};
    /* A device can stop delivering with no error (a USB capture card's
     * sound) and mostly comes back by itself: the stream stays open, and
     * the gap becomes silence when it does (pushLocked keeps the time line).
     * One that brings nothing for this long is opened again. Not loopback
     * without the silent stream, which is quiet whenever nothing plays. */
    constexpr double kQuietSeconds = 0.5;
    constexpr double kStallSeconds = 8.0;
    const bool watch = !loopback || silence;
    static std::atomic<int> s_capturing{0};
    const int capturing = ++s_capturing;
    const double opened = now_seconds();
    double lastPacket = opened;
    bool quiet = false;
    std::uint64_t delivered = 0;
    const char *name = m_deviceId.empty() ? "the default device" : m_deviceId.c_str();
    /* Diagnostics of a quiet stream: what the stream itself reports. */
    ComPtr<IAudioClock> clock;
    client->GetService(IID_PPV_ARGS(&clock));
    UINT64 clockFrequency = 0;
    if (clock)
        clock->GetFrequency(&clockFrequency);
    std::uint64_t wakeEvents = 0, wakeTimeouts = 0;
    double lastDiagnosis = 0;
    bool probed = false;
    while (!m_stopping && ok) {
        /* Loopback only signals while something plays; poll as well. */
        const DWORD woke = WaitForMultipleObjects(2, handles, FALSE, 10);
        if (woke == WAIT_OBJECT_0 + 1)
            ++wakeEvents;
        else if (woke == WAIT_TIMEOUT)
            ++wakeTimeouts;
        if (silence) {
            UINT32 padding = 0;
            BYTE *data = nullptr;
            if (SUCCEEDED(silenceClient->GetCurrentPadding(&padding)) && padding < silenceFrames &&
                SUCCEEDED(silence->GetBuffer(silenceFrames - padding, &data)))
                silence->ReleaseBuffer(silenceFrames - padding, AUDCLNT_BUFFERFLAGS_SILENT);
        }
        UINT32 packet = 0;
        while (!m_stopping && SUCCEEDED(hr = capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD bufferFlags = 0;
            UINT64 position = 0, qpcPosition = 0;
            hr = capture->GetBuffer(&data, &frames, &bufferFlags, &position, &qpcPosition);
            if (FAILED(hr))
                break;
            double time = (bufferFlags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || qpcPosition == 0
                              ? now_seconds() - double(frames) / kAudioRate
                              : seconds_from_wasapi(qpcPosition);
            if (bufferFlags & AUDCLNT_BUFFERFLAGS_SILENT)
                pushSilence(frames, time);
            else
                push(reinterpret_cast<const float *>(data), frames, time);
            capture->ReleaseBuffer(frames);
            const double now = now_seconds();
            if (quiet && watch) {
                std::fprintf(stderr, "[audio] %.3f s: %s delivers again after %.2f s (flags %lu)\n", now, name,
                             now - lastPacket, static_cast<unsigned long>(bufferFlags));
                setStatus("Capturing");
            }
            quiet = false;
            lastPacket = now;
            delivered += frames;
            wakeEvents = wakeTimeouts = 0;
        }
        const double now = now_seconds();
        if (FAILED(hr)) {
            ok = false; /* AUDCLNT_E_DEVICE_INVALIDATED: unplugged or format changed */
            setStatus("Device lost; retrying");
            std::fprintf(stderr, "[audio] %.3f s: %s lost (0x%08lx)\n", now, name, static_cast<unsigned long>(hr));
        } else if (watch && !quiet && now - lastPacket > kQuietSeconds) {
            quiet = true;
            std::fprintf(stderr,
                         "[audio] %.3f s: %s went quiet (%.1f s after opening, %llu frames; %d captures open)\n",
                         now, name, lastPacket - opened, static_cast<unsigned long long>(delivered), capturing);
        } else if (watch && quiet && now - lastDiagnosis >= 0.5) {
            lastDiagnosis = now;
            UINT32 padding = 0;
            const HRESULT paddingHr = client->GetCurrentPadding(&padding);
            UINT64 devicePosition = 0, qpc = 0;
            if (clock)
                clock->GetPosition(&devicePosition, &qpc);
            std::fprintf(stderr,
                         "[audio-diag] %.3f s: quiet %.2f s; padding %u (0x%08lx); device clock %.3f s; "
                         "woken by event %llu, by timeout %llu\n",
                         now, now - lastPacket, padding, static_cast<unsigned long>(paddingHr),
                         clockFrequency ? double(devicePosition) / double(clockFrequency) : -1.0,
                         static_cast<unsigned long long>(wakeEvents), static_cast<unsigned long long>(wakeTimeouts));
            /* Once per stream: does a fresh stream in this process, on the
             * same device and format, get sound? */
            if (!probed) {
                probed = true;
                ComPtr<IAudioClient> second;
                ComPtr<IAudioCaptureClient> secondCapture;
                std::uint64_t got = 0;
                HRESULT secondHr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &second);
                if (SUCCEEDED(secondHr))
                    secondHr = second->Initialize(AUDCLNT_SHAREMODE_SHARED, flags & ~AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                  2'000'000, 0, reinterpret_cast<WAVEFORMATEX *>(&format), nullptr);
                if (SUCCEEDED(secondHr))
                    secondHr = second->GetService(IID_PPV_ARGS(&secondCapture));
                if (SUCCEEDED(secondHr))
                    secondHr = second->Start();
                const double probeStart = now_seconds();
                while (SUCCEEDED(secondHr) && now_seconds() - probeStart < 1.0) {
                    Sleep(10);
                    UINT32 next = 0;
                    while (SUCCEEDED(secondCapture->GetNextPacketSize(&next)) && next > 0) {
                        BYTE *data = nullptr;
                        UINT32 n = 0;
                        DWORD f = 0;
                        if (FAILED(secondCapture->GetBuffer(&data, &n, &f, nullptr, nullptr)))
                            break;
                        got += n;
                        secondCapture->ReleaseBuffer(n);
                    }
                }
                if (second)
                    second->Stop();
                std::fprintf(stderr, "[audio-diag] %.3f s: a fresh stream in this process got %llu frames in 1 s (0x%08lx)\n",
                             now_seconds(), static_cast<unsigned long long>(got), static_cast<unsigned long>(secondHr));
            }
        } else if (watch && now - lastPacket > kStallSeconds) {
            ok = false;
            m_stalled = true;
            setStatus("No sound from the device; opening it again");
            std::fprintf(stderr, "[audio] %.3f s: %s brought nothing for %.0f s; opening it again\n", now, name,
                         kStallSeconds);
        }
    }
    --s_capturing;
    client->Stop();
    if (silenceClient)
        silenceClient->Stop();
    CloseHandle(ready);
    return ok;
}

/* ---- Process loopback ---- */

namespace {

/* ActivateAudioInterfaceAsync calls back on a worker thread; the capture
 * thread waits for it. */
class ActivationHandler final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    ActivationHandler() { m_done = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivationHandler() override { CloseHandle(m_done); }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation *operation) override
    {
        HRESULT result = E_FAIL;
        ComPtr<IUnknown> unknown;
        if (SUCCEEDED(operation->GetActivateResult(&result, &unknown)) && SUCCEEDED(result))
            unknown.As(&m_client);
        m_result = result;
        SetEvent(m_done);
        return S_OK;
    }
    HANDLE done() const { return m_done; }
    HRESULT result() const { return m_result; }
    ComPtr<IAudioClient> client() const { return m_client; }

private:
    HANDLE m_done = nullptr;
    HRESULT m_result = E_FAIL;
    ComPtr<IAudioClient> m_client;
};

WAVEFORMATEXTENSIBLE float_stereo_format()
{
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
    return format;
}

} // namespace

ProcessLoopbackInput::ProcessLoopbackInput(std::uint32_t processId) : m_processId(processId)
{
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread([this] { run(); });
}

ProcessLoopbackInput::~ProcessLoopbackInput()
{
    m_stopping = true;
    SetEvent(m_stopEvent);
    if (m_thread.joinable())
        m_thread.join();
    CloseHandle(m_stopEvent);
}

std::string ProcessLoopbackInput::status() const
{
    std::lock_guard lock(m_statusMutex);
    return m_status;
}

void ProcessLoopbackInput::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster application audio");
    ComScope com;
    while (!m_stopping) {
        if (!captureOnce() && !m_stopping) {
            reset();
            std::fprintf(stderr, "[audio] %.3f s: application audio failed: %s; trying again\n", now_seconds(),
                         status().c_str());
            WaitForSingleObject(m_stopEvent, 2000);
        }
    }
}

bool ProcessLoopbackInput::captureOnce()
{
    const auto setStatus = [this](std::string text) {
        std::lock_guard lock(m_statusMutex);
        m_status = std::move(text);
    };
    if (m_processId == 0) {
        setStatus("No application");
        return false;
    }
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, m_processId);
    if (!process) {
        setStatus("Application closed");
        return false;
    }

    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = m_processId;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT activation{};
    activation.vt = VT_BLOB;
    activation.blob.cbSize = sizeof(params);
    activation.blob.pBlobData = reinterpret_cast<BYTE *>(&params);

    auto handler = Microsoft::WRL::Make<ActivationHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                             &activation, handler.Get(), &operation);
    if (FAILED(hr)) {
        CloseHandle(process);
        setStatus("Application audio unavailable");
        return false;
    }
    HANDLE waits[] = {m_stopEvent, handler->done()};
    if (WaitForMultipleObjects(2, waits, FALSE, 5000) != WAIT_OBJECT_0 + 1 || !handler->client()) {
        CloseHandle(process);
        setStatus("Application audio unavailable");
        return false;
    }
    ComPtr<IAudioClient> client = handler->client();
    WAVEFORMATEXTENSIBLE format = float_stereo_format();
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                            2'000'000, 0, reinterpret_cast<WAVEFORMATEX *>(&format), nullptr);
    if (FAILED(hr)) {
        CloseHandle(process);
        setStatus("Application audio refused the format");
        return false;
    }
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    client->SetEventHandle(ready);
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || FAILED(client->Start())) {
        CloseHandle(ready);
        CloseHandle(process);
        setStatus("Application audio unavailable");
        return false;
    }
    setStatus("Capturing");

    bool ok = true;
    HANDLE handles[] = {m_stopEvent, ready, process};
    while (!m_stopping && ok) {
        const DWORD woke = WaitForMultipleObjects(3, handles, FALSE, 20);
        if (woke == WAIT_OBJECT_0 + 2) {
            ok = false;
            setStatus("Application closed");
            break;
        }
        UINT32 packet = 0;
        while (!m_stopping && SUCCEEDED(hr = capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD bufferFlags = 0;
            UINT64 position = 0, qpcPosition = 0;
            hr = capture->GetBuffer(&data, &frames, &bufferFlags, &position, &qpcPosition);
            if (FAILED(hr))
                break;
            const double time = (bufferFlags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || qpcPosition == 0
                                    ? now_seconds() - double(frames) / kAudioRate
                                    : seconds_from_wasapi(qpcPosition);
            if (bufferFlags & AUDCLNT_BUFFERFLAGS_SILENT)
                pushSilence(frames, time);
            else
                push(reinterpret_cast<const float *>(data), frames, time);
            capture->ReleaseBuffer(frames);
        }
        if (FAILED(hr)) {
            ok = false;
            setStatus("Application audio lost; retrying");
        }
    }
    client->Stop();
    CloseHandle(ready);
    CloseHandle(process);
    return ok;
}

/* ---- Devices of a camera ---- */

std::string audio_capture_for_container(const std::string &containerId)
{
    if (containerId.empty())
        return {};
    GUID wanted{};
    if (FAILED(CLSIDFromString(widen(containerId).c_str(), &wanted)))
        return {};
    ComScope com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
        return {};
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection)))
        return {};
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> properties;
        if (FAILED(collection->Item(i, &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &properties)))
            continue;
        PROPVARIANT value;
        PropVariantInit(&value);
        const bool match = SUCCEEDED(properties->GetValue(PKEY_Device_ContainerId, &value)) &&
                           value.vt == VT_CLSID && value.puuid && IsEqualGUID(*value.puuid, wanted);
        PropVariantClear(&value);
        if (!match)
            continue;
        LPWSTR id = nullptr;
        if (FAILED(device->GetId(&id)))
            continue;
        std::string result = narrow(id);
        CoTaskMemFree(id);
        return result;
    }
    return {};
}

/* ---- Test tone ---- */

ToneInput::ToneInput()
{
    m_thread = std::thread([this] { run(); });
}

ToneInput::~ToneInput()
{
    m_stopping = true;
    if (m_thread.joinable())
        m_thread.join();
}

void ToneInput::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster test tone");
    constexpr std::uint32_t kChunk = kAudioRate / 100; /* 10 ms */
    const double start = std::ceil(now_seconds() * 100.0) / 100.0;
    std::uint64_t produced = 0;
    std::vector<float> chunk(std::size_t(kChunk) * kAudioChannels);
    constexpr double kTwoPi = 6.283185307179586;
    while (!m_stopping) {
        const double chunkStart = start + double(produced) / kAudioRate;
        if (now_seconds() < chunkStart + double(kChunk) / kAudioRate) {
            Sleep(2);
            continue;
        }
        for (std::uint32_t i = 0; i < kChunk; ++i) {
            const double t = chunkStart + double(i) / kAudioRate;
            const double second = t - std::floor(t);
            const float value = second < 0.1 ? float(0.3 * std::sin(kTwoPi * 1000.0 * t)) : 0.0f;
            chunk[i * 2] = value;
            chunk[i * 2 + 1] = value;
        }
        push(chunk.data(), kChunk, chunkStart);
        produced += kChunk;
    }
}

} // namespace flux::broadcaster::media
