#include "asio-input.h"

#include "media-clock.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

namespace flux::broadcaster::media {

namespace {

/* ---- the ASIO driver interface, as drivers implement it (64-bit) ---- */

constexpr long kAsioOk = 0;

enum AsioSampleType : long {
    kInt16 = 16, kInt24 = 17, kInt32 = 18, kFloat32 = 19, kFloat64 = 20,
    kInt32In16 = 24, kInt32In18 = 25, kInt32In20 = 26, kInt32In24 = 27,
};

enum AsioMessage : long {
    kSelectorSupported = 1, kEngineVersion = 2, kResetRequest = 3, kBufferSizeChange = 4, kResyncRequest = 5,
    kLatenciesChanged = 6,
};

#pragma pack(push, 4)
struct AsioChannelInfo {
    long channel;
    long isInput;
    long isActive;
    long channelGroup;
    long type;
    char name[32];
};
struct AsioBufferInfo {
    long isInput;
    long channel;
    void *buffers[2];
};
struct AsioCallbacks {
    void (*bufferSwitch)(long index, long directProcess);
    void (*sampleRateDidChange)(double rate);
    long (*message)(long selector, long value, void *message, double *opt);
    void *(*bufferSwitchTimeInfo)(void *time, long index, long directProcess);
};
#pragma pack(pop)

struct IAsioDriver : IUnknown {
    virtual long init(void *window) = 0; /* a boolean, the others are errors */
    virtual void getDriverName(char *name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char *text) = 0;
    virtual long start() = 0;
    virtual long stop() = 0;
    virtual long getChannels(long *inputs, long *outputs) = 0;
    virtual long getLatencies(long *input, long *output) = 0;
    virtual long getBufferSize(long *least, long *most, long *preferred, long *granularity) = 0;
    virtual long canSampleRate(double rate) = 0;
    virtual long getSampleRate(double *rate) = 0;
    virtual long setSampleRate(double rate) = 0;
    virtual long getClockSources(void *clocks, long *count) = 0;
    virtual long setClockSource(long reference) = 0;
    virtual long getSamplePosition(void *position, void *time) = 0;
    virtual long getChannelInfo(AsioChannelInfo *info) = 0;
    virtual long createBuffers(AsioBufferInfo *buffers, long channels, long size, AsioCallbacks *callbacks) = 0;
    virtual long disposeBuffers() = 0;
    virtual long controlPanel() = 0;
    virtual long future(long selector, void *opt) = 0;
    virtual long outputReady() = 0;
};

std::string narrow(const wchar_t *text)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(std::max(size, 1) - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

float sample_at(const void *buffer, long index, long type)
{
    switch (type) {
    case kInt16: return float(static_cast<const std::int16_t *>(buffer)[index]) / 32768.0f;
    case kInt24: {
        const auto *b = static_cast<const std::uint8_t *>(buffer) + index * 3;
        return float(std::int32_t(std::uint32_t(b[0]) << 8 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 24)) /
               2147483648.0f;
    }
    case kInt32: return float(static_cast<const std::int32_t *>(buffer)[index]) / 2147483648.0f;
    case kFloat32: return static_cast<const float *>(buffer)[index];
    case kFloat64: return float(static_cast<const double *>(buffer)[index]);
    case kInt32In16: return float(static_cast<const std::int32_t *>(buffer)[index]) / 32768.0f;
    case kInt32In18: return float(static_cast<const std::int32_t *>(buffer)[index]) / 131072.0f;
    case kInt32In20: return float(static_cast<const std::int32_t *>(buffer)[index]) / 524288.0f;
    case kInt32In24: return float(static_cast<const std::int32_t *>(buffer)[index]) / 8388608.0f;
    default: return 0.0f;
    }
}

bool known_type(long type)
{
    return (type >= kInt16 && type <= kFloat64) || (type >= kInt32In16 && type <= kInt32In24);
}

} // namespace

/* One driver, on a thread of its own: drivers want the thread that made them
 * for everything but their callbacks. */
class AsioDevice {
public:
    static std::shared_ptr<AsioDevice> get(const std::string &classId)
    {
        static std::mutex mutex;
        static std::map<std::string, std::weak_ptr<AsioDevice>> devices;
        std::lock_guard lock(mutex);
        if (auto open = devices[classId].lock())
            return open;
        auto device = std::make_shared<AsioDevice>(classId);
        devices[classId] = device;
        return device;
    }

    explicit AsioDevice(std::string classId) : m_classId(std::move(classId))
    {
        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_thread = std::thread([this] { run(); });
    }
    ~AsioDevice()
    {
        SetEvent(m_stopEvent);
        m_thread.join();
        CloseHandle(m_stopEvent);
    }

    void add(AsioInput *input)
    {
        std::lock_guard lock(m_mutex);
        m_inputs.push_back(input);
    }
    void remove(AsioInput *input)
    {
        std::lock_guard lock(m_mutex);
        std::erase(m_inputs, input);
    }
    std::string status() const
    {
        std::lock_guard lock(m_statusMutex);
        return m_status;
    }
    int channels() const { return m_channelCount; }

private:
    /* The callbacks carry no pointer of ours: each place has functions of
     * its own. */
    static constexpr int kPlaces = 4;
    static inline std::atomic<AsioDevice *> s_places[kPlaces] = {};

    template <int Place> struct Callbacks {
        static void bufferSwitch(long index, long)
        {
            if (AsioDevice *device = s_places[Place])
                device->onBuffer(index);
        }
        static void rateChanged(double)
        {
            if (AsioDevice *device = s_places[Place])
                device->m_reset = true;
        }
        static long message(long selector, long value, void *, double *)
        {
            switch (selector) {
            case kSelectorSupported:
                return value == kEngineVersion || value == kResetRequest || value == kBufferSizeChange ||
                               value == kResyncRequest || value == kLatenciesChanged
                           ? 1
                           : 0;
            case kEngineVersion:
                return 2;
            case kResetRequest:
            case kBufferSizeChange:
                if (AsioDevice *device = s_places[Place])
                    device->m_reset = true;
                return 1;
            case kResyncRequest:
            case kLatenciesChanged:
                return 1;
            default:
                return 0;
            }
        }
        static void *timeInfo(void *time, long index, long direct)
        {
            bufferSwitch(index, direct);
            return time;
        }
        static AsioCallbacks table() { return {bufferSwitch, rateChanged, message, timeInfo}; }
    };
    static AsioCallbacks callbacks(int place)
    {
        switch (place) {
        case 0: return Callbacks<0>::table();
        case 1: return Callbacks<1>::table();
        case 2: return Callbacks<2>::table();
        default: return Callbacks<3>::table();
        }
    }

    void setStatus(std::string text)
    {
        std::lock_guard lock(m_statusMutex);
        m_status = std::move(text);
    }

    void onBuffer(long index)
    {
        const double now = now_seconds();
        m_lastBuffer = now;
        const double time = now - double(std::max(m_latency, m_bufferSize)) / kAudioRate;
        std::lock_guard lock(m_mutex);
        for (AsioInput *input : m_inputs) {
            const int count = int(m_buffers.size());
            const int left = input->left(), right = input->right();
            m_mixed.assign(std::size_t(m_bufferSize) * kAudioChannels, 0.0f);
            for (int side = 0; side < 2; ++side) {
                const int channel = side ? right : left;
                if (channel < 0 || channel >= count)
                    continue;
                const void *buffer = m_buffers[std::size_t(channel)].buffers[index & 1];
                const long type = m_types[std::size_t(channel)];
                if (!buffer)
                    continue;
                for (long i = 0; i < m_bufferSize; ++i)
                    m_mixed[std::size_t(i) * 2 + std::size_t(side)] = sample_at(buffer, i, type);
            }
            input->deliver(m_mixed.data(), std::uint32_t(m_bufferSize), time);
        }
    }

    void run()
    {
        SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster ASIO");
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (;;) {
            session();
            {
                std::lock_guard lock(m_mutex);
                for (AsioInput *input : m_inputs)
                    input->silence();
            }
            if (WaitForSingleObject(m_stopEvent, m_reset.exchange(false) ? 200 : 3000) == WAIT_OBJECT_0)
                break;
        }
        CoUninitialize();
    }

    /* Opens the driver and runs it until it asks for a reset or stops. */
    void session()
    {
        CLSID id;
        const std::wstring wide(m_classId.begin(), m_classId.end());
        IAsioDriver *driver = nullptr;
        /* A driver's interface id is its class id. */
        if (FAILED(CLSIDFromString(wide.c_str(), &id)) ||
            FAILED(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, id, reinterpret_cast<void **>(&driver))) || !driver)
            return setStatus("The ASIO driver did not load");
        int place = -1;
        for (int i = 0; i < kPlaces && place < 0; ++i) {
            AsioDevice *none = nullptr;
            if (s_places[i].compare_exchange_strong(none, this))
                place = i;
        }
        if (place < 0)
            setStatus("Four ASIO devices are open already");
        else
            play(*driver, place);
        if (place >= 0)
            s_places[place] = nullptr;
        driver->Release();
    }

    void play(IAsioDriver &driver, int place)
    {
        const auto refused = [&](const char *what) {
            char text[256] = {};
            driver.getErrorMessage(text);
            text[sizeof text - 1] = 0;
            setStatus(text[0] ? std::string(what) + ": " + text : std::string(what));
        };
        if (!driver.init(GetDesktopWindow()))
            return refused("The ASIO device did not open");
        long inputs = 0, outputs = 0;
        if (driver.getChannels(&inputs, &outputs) != kAsioOk || inputs <= 0)
            return refused("The ASIO device has no inputs");
        if (driver.canSampleRate(kAudioRate) != kAsioOk || driver.setSampleRate(kAudioRate) != kAsioOk) {
            double rate = 0;
            if (driver.getSampleRate(&rate) != kAsioOk || std::abs(rate - kAudioRate) > 1.0)
                return refused("The ASIO device does not run at 48 kHz");
        }
        long least = 0, most = 0, preferred = 0, granularity = 0;
        if (driver.getBufferSize(&least, &most, &preferred, &granularity) != kAsioOk || preferred <= 0)
            return refused("The ASIO device gave no buffer size");

        inputs = std::min<long>(inputs, 64);
        std::vector<AsioBufferInfo> buffers(std::size_t(inputs), AsioBufferInfo{});
        std::vector<long> types;
        for (long i = 0; i < inputs; ++i) {
            buffers[std::size_t(i)].isInput = 1;
            buffers[std::size_t(i)].channel = i;
            AsioChannelInfo info{};
            info.channel = i;
            info.isInput = 1;
            driver.getChannelInfo(&info);
            if (!known_type(info.type))
                return setStatus("The ASIO device's sample format is not supported (" + std::to_string(info.type) + ")");
            types.push_back(info.type);
        }
        AsioCallbacks table = callbacks(place);
        if (driver.createBuffers(buffers.data(), inputs, preferred, &table) != kAsioOk)
            return refused("The ASIO device gave no buffers");
        long inputLatency = 0, outputLatency = 0;
        driver.getLatencies(&inputLatency, &outputLatency);
        {
            std::lock_guard lock(m_mutex);
            m_buffers = buffers;
            m_types = types;
            m_bufferSize = preferred;
            m_latency = inputLatency;
            m_channelCount = int(inputs);
        }
        m_lastBuffer = now_seconds();
        if (driver.start() != kAsioOk) {
            refused("The ASIO device did not start");
        } else {
            char text[96];
            std::snprintf(text, sizeof text, "Capturing (ASIO, %ld inputs, %ld samples)", inputs, preferred);
            setStatus(text);
            /* Drivers may use window messages on their thread. */
            for (;;) {
                const DWORD woke = MsgWaitForMultipleObjects(1, &m_stopEvent, FALSE, 100, QS_ALLINPUT);
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (woke == WAIT_OBJECT_0 || m_reset)
                    break;
                if (now_seconds() - m_lastBuffer > 3.0) {
                    setStatus("The ASIO device stopped");
                    break;
                }
            }
            driver.stop();
        }
        driver.disposeBuffers();
        std::lock_guard lock(m_mutex);
        m_buffers.clear();
        m_types.clear();
    }

    std::string m_classId;
    HANDLE m_stopEvent = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_reset{false};
    std::atomic<double> m_lastBuffer{0};
    std::atomic<int> m_channelCount{0};

    /* The inputs, and what the callback reads. */
    std::mutex m_mutex;
    std::vector<AsioInput *> m_inputs;
    std::vector<AsioBufferInfo> m_buffers;
    std::vector<long> m_types;
    std::vector<float> m_mixed;
    long m_bufferSize = 0;
    long m_latency = 0;

    mutable std::mutex m_statusMutex;
    std::string m_status = "Opening the ASIO device";
};

std::vector<AudioDevice> list_asio_devices()
{
    std::vector<AudioDevice> devices;
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS)
        return devices;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD size = DWORD(std::size(name));
        if (RegEnumKeyExW(root, i, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        wchar_t id[64] = {}, label[256] = {}, server[MAX_PATH] = {};
        DWORD bytes = sizeof id;
        if (RegGetValueW(root, name, L"CLSID", RRF_RT_REG_SZ, nullptr, id, &bytes) != ERROR_SUCCESS)
            continue;
        /* Registered, but its program is gone: not listed. */
        bytes = sizeof server;
        const std::wstring path = std::wstring(L"CLSID\\") + id + L"\\InprocServer32";
        if (RegGetValueW(HKEY_CLASSES_ROOT, path.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, server, &bytes) != ERROR_SUCCESS)
            continue;
        bytes = sizeof label;
        if (RegGetValueW(root, name, L"Description", RRF_RT_REG_SZ, nullptr, label, &bytes) != ERROR_SUCCESS || !label[0])
            wcscpy_s(label, name);
        std::string text = narrow(label);
        if (text.find("ASIO") == std::string::npos)
            text += " (ASIO)";
        const std::string deviceId = kAsioPrefix + narrow(id);
        devices.push_back({deviceId, device_name(deviceId, text), text});
    }
    RegCloseKey(root);
    return devices;
}

AsioInput::AsioInput(const std::string &deviceId, const std::string &channels)
{
    const int first = std::atoi(channels.c_str());
    if (const std::size_t dash = channels.find('-'); dash != std::string::npos) {
        m_left = std::max(1, first) - 1;
        m_right = std::max(1, std::atoi(channels.c_str() + dash + 1)) - 1;
    } else if (first > 0) {
        m_left = m_right = first - 1;
    }
    setMonoSound(m_left == m_right);
    m_device = AsioDevice::get(deviceId.substr(std::strlen(kAsioPrefix)));
    m_device->add(this);
}

AsioInput::~AsioInput()
{
    m_device->remove(this);
}

std::string AsioInput::status() const
{
    const int channels = m_device->channels();
    if (channels > 0 && std::max(m_left, m_right) >= channels)
        return "The ASIO device has " + std::to_string(channels) + " inputs only";
    return m_device->status();
}

} // namespace flux::broadcaster::media
