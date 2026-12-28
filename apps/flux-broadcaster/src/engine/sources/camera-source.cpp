#include "camera-source.h"

#include "../d3d12/d3d11-bridge.h"
#include "../media/media-clock.h"
#include "directshow-camera.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include <algorithm>
#include <cmath>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <thread>
#include <map>

namespace flux::broadcaster::engine {

namespace {

std::string narrow(const wchar_t *text)
{
    if (!text)
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string result(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring widen(const std::string &text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size);
    return result;
}

/* COM and Media Foundation for the calling thread. */
struct MediaFoundationScope {
    bool com = false;
    bool mf = false;
    MediaFoundationScope()
    {
        com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~MediaFoundationScope()
    {
        if (mf)
            MFShutdown();
        if (com)
            CoUninitialize();
    }
};

std::string attribute_string(IMFActivate *activate, const GUID &key)
{
    WCHAR *value = nullptr;
    UINT32 length = 0;
    if (FAILED(activate->GetAllocatedString(key, &value, &length)))
        return {};
    std::string result = narrow(value);
    CoTaskMemFree(value);
    return result;
}

} // namespace

std::vector<CameraDevice> list_cameras()
{
    MediaFoundationScope scope;
    std::vector<CameraDevice> cameras;
    ComPtr<IMFAttributes> attributes;
    if (FAILED(MFCreateAttributes(&attributes, 1)))
        return cameras;
    attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate **devices = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attributes.Get(), &devices, &count)))
        return cameras;
    /* Two identical devices (two Cam Links) share a friendly name: number
     * the second and later ones so the picker can tell them apart. */
    std::map<std::string, int> seen;
    for (UINT32 i = 0; i < count; ++i) {
        std::string name = attribute_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
        if (const int n = ++seen[name]; n > 1)
            name += " (" + std::to_string(n) + ")";
        CameraDevice camera;
        camera.id = attribute_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        camera.deviceName = std::move(name);
        cameras.push_back(std::move(camera));
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    for (CameraDevice &camera : cameras)
        camera.name = media::device_name(camera.id, camera.deviceName);
    return cameras;
}

namespace {

/* The name of a format, as OBS lists them; others by their FourCC. */
std::string format_name(const GUID &subtype)
{
    if (subtype == MFVideoFormat_MJPG)
        return "MJPEG";
    if (subtype == MFVideoFormat_H264 || subtype == MFVideoFormat_H264_ES)
        return "H.264";
    if (subtype == MFVideoFormat_HEVC || subtype == MFVideoFormat_HEVC_ES)
        return "HEVC";
    if (subtype == MFVideoFormat_RGB24)
        return "RGB24";
    if (subtype == MFVideoFormat_RGB32)
        return "RGB32";
    if (subtype == MFVideoFormat_ARGB32)
        return "ARGB32";
    std::string name;
    for (int i = 0; i < 4; ++i) {
        const char c = char(subtype.Data1 >> (8 * i));
        if (c < 32 || c > 126)
            break;
        name += c;
    }
    while (!name.empty() && name.back() == ' ')
        name.pop_back();
    return name.empty() ? "?" : name;
}

} // namespace

int choose_camera_mode(const std::vector<CameraMode> &modes, const CameraSettings &settings, bool &found)
{
    found = true;
    if (settings.custom && settings.width && settings.height) {
        /* The size as asked; the format too, if it comes in it; then the rate. */
        int best = -1;
        for (const bool strict : {true, false}) {
            for (int i = 0; i < int(modes.size()); ++i) {
                const CameraMode &mode = modes[std::size_t(i)];
                if (mode.width != settings.width || mode.height != settings.height ||
                    (strict && !settings.format.empty() && mode.format != settings.format))
                    continue;
                if (best < 0) {
                    best = i;
                    continue;
                }
                const double now = modes[std::size_t(best)].fps;
                if (settings.fps > 0 ? std::abs(mode.fps - settings.fps) < std::abs(now - settings.fps) - 0.001
                                     : mode.fps > now + 0.001)
                    best = i;
            }
            if (best >= 0) {
                const CameraMode &mode = modes[std::size_t(best)];
                found = (settings.format.empty() || mode.format == settings.format) &&
                        (settings.fps <= 0 || std::abs(mode.fps - settings.fps) < 0.5);
                return best;
            }
        }
        found = false; /* another device, or it changed its modes with its input */
    }
    /* Smooth motion (24 fps or more) first, then the largest size up to
     * 3840x2160, then the highest rate. A 15 fps mode at a larger size judders
     * on any canvas. */
    int best = -1;
    std::uint64_t bestScore = 0;
    for (int i = 0; i < int(modes.size()); ++i) {
        const CameraMode &mode = modes[std::size_t(i)];
        if (std::uint64_t(mode.width) * mode.height > 3840u * 2160u || mode.width == 0)
            continue;
        const std::uint64_t fps100 = std::uint64_t(mode.fps * 100.0 + 0.001);
        const std::uint64_t score = ((fps100 >= 2397 ? 1ull : 0ull) << 62) +
                                    std::uint64_t(mode.width) * mode.height * 100000 +
                                    std::min<std::uint64_t>(fps100, 99999);
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

/* Latency of every open camera, for sharedLatency(). */
namespace {
/* The sample's NV12 picture, packed at the frame's width (Y rows, then
 * interleaved CbCr rows), into out. */
bool copy_nv12(IMFSample *sample, std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> &out)
{
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
        return false;
    ComPtr<IMF2DBuffer> buffer2d;
    BYTE *scanline = nullptr;
    LONG pitch = 0;
    const bool locked2d = SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&scanline, &pitch));
    if (!locked2d) {
        BYTE *data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length)))
            return false;
        if (length < DWORD(width) * height * 3 / 2) {
            buffer->Unlock();
            return false;
        }
        scanline = data;
        pitch = LONG(width);
    }
    bool ok = pitch >= LONG(width); /* bottom-up buffers do not occur for NV12 */
    if (ok) {
        out.resize(std::size_t(width) * height * 3 / 2);
        std::uint8_t *dst = out.data();
        const BYTE *src = scanline;
        for (std::uint32_t row = 0; row < height + height / 2; ++row) {
            std::memcpy(dst, src, width);
            dst += width;
            src += pitch;
        }
    }
    if (locked2d)
        buffer2d->Unlock2D();
    else
        buffer->Unlock();
    return ok;
}

std::mutex g_latencyMutex;
std::map<const void *, double> g_latencies;
} // namespace

namespace {

/* The container (the physical device) of a device interface, "{...}". */
std::string container_of(const std::string &symbolicLink)
{
    const std::wstring link = widen(symbolicLink);
    DEVPROPTYPE type = 0;
    WCHAR instance[512] = {};
    ULONG size = sizeof(instance);
    if (CM_Get_Device_Interface_PropertyW(link.c_str(), &DEVPKEY_Device_InstanceId, &type,
                                          reinterpret_cast<PBYTE>(instance), &size, 0) != CR_SUCCESS)
        return {};
    DEVINST node = 0;
    if (CM_Locate_DevNodeW(&node, instance, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return {};
    GUID container{};
    size = sizeof(container);
    if (CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_ContainerId, &type, reinterpret_cast<PBYTE>(&container),
                                 &size, 0) != CR_SUCCESS)
        return {};
    WCHAR text[64] = {};
    StringFromGUID2(container, text, 64);
    return narrow(text);
}

} // namespace

/* The sound of an "auto" camera: none until the reader thread has found
 * the recording device of the same physical device, then that one. */
class CameraSource::LateAudio final : public media::AudioInput {
public:
    LateAudio() { setHasSound(false); }
    bool found() const
    {
        std::lock_guard lock(m_mutex);
        return m_input != nullptr;
    }
    void set(std::shared_ptr<media::AudioInput> input)
    {
        std::lock_guard lock(m_mutex);
        m_input = std::move(input);
    }
    void read(double start, std::uint32_t frames, float *out) override
    {
        std::shared_ptr<media::AudioInput> input;
        {
            std::lock_guard lock(m_mutex);
            input = m_input;
        }
        if (input)
            input->read(start, frames, out);
        else
            std::fill(out, out + std::size_t(frames) * media::kAudioChannels, 0.0f);
    }
    std::string status() const override
    {
        std::lock_guard lock(m_mutex);
        return m_input ? m_input->status() : std::string("No sound found for the camera");
    }
    bool monoSound() const override
    {
        std::lock_guard lock(m_mutex);
        return m_input && m_input->monoSound();
    }
    /* Not in the mixer while the camera has no sound of its own. */
    bool hasSound() const override
    {
        std::lock_guard lock(m_mutex);
        return m_input && m_input->hasSound();
    }
    media::AudioInputStats stats() const override
    {
        std::lock_guard lock(m_mutex);
        return m_input ? m_input->stats() : media::AudioInputStats{};
    }

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<media::AudioInput> m_input;
};

/* Frames Media Foundation gives on the GPU (a texture of the bridge's
 * device), copied there into shared NV12 textures the engine shows. A slot
 * is free when nothing but this ring holds it; it is written again only
 * after the engine's last read of it, on the GPU. */
struct CameraSource::GpuShare {
    explicit GpuShare(D3D12Context &context) : bridge(context, true), fence(bridge.createSharedFence())
    {
        bridge.context()->QueryInterface(IID_PPV_ARGS(&multithread));
    }

    /* The sample's picture on the GPU, or null: it is in system memory, no
     * slot is free, or the copy failed. */
    std::shared_ptr<GpuSlot> copy(IMFSample *sample, std::uint32_t width, std::uint32_t height)
    {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> dxgi;
        ComPtr<ID3D11Texture2D> texture;
        UINT index = 0;
        if (FAILED(sample->GetBufferByIndex(0, &buffer)) || FAILED(buffer.As(&dxgi)) ||
            FAILED(dxgi->GetResource(IID_PPV_ARGS(&texture))) || FAILED(dxgi->GetSubresourceIndex(&index)))
            return nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_NV12 || desc.Width < width || desc.Height < height)
            return nullptr;
        if (width != slotWidth || height != slotHeight) {
            slots.clear(); /* those in use live on in the engine's ring */
            slotWidth = width;
            slotHeight = height;
        }
        std::shared_ptr<GpuSlot> slot;
        for (const auto &candidate : slots)
            if (candidate.use_count() == 1) {
                slot = candidate;
                break;
            }
        if (!slot) {
            /* Room for the engine's ring (at most about 400 MB, see
             * addToGraph) and the frames on their way to it. */
            const std::size_t frameBytes = std::size_t(width) * height * 3 / 2;
            const std::size_t limit = std::max<std::size_t>(12, (400u << 20) / std::max<std::size_t>(frameBytes, 1) + 10);
            if (slots.size() >= limit)
                return nullptr;
            D3D11Bridge::SharedTexture shared = bridge.createSharedTexture(
                width, height, DXGI_FORMAT_NV12, L"Flux Broadcaster camera frame", D3D11_BIND_SHADER_RESOURCE);
            slot = std::make_shared<GpuSlot>();
            slot->d3d11 = shared.d3d11;
            slot->texture = shared.d3d12;
            slot->width = width;
            slot->height = height;
            slot->ready = fence.d3d12;
            slots.push_back(slot);
        }

        ID3D11DeviceContext4 *context = bridge.context();
        if (multithread)
            multithread->Enter();
        bridge.waitForEngine(slot->readUntil.load());
        const D3D11_BOX box{0, 0, 0, width, height, 1};
        context->CopySubresourceRegion(slot->d3d11.Get(), 0, 0, 0, 0, texture.Get(), index, &box);
        slot->readyValue = ++value;
        context->Signal(fence.d3d11.Get(), slot->readyValue);
        context->Flush();
        if (multithread)
            multithread->Leave();
        return slot;
    }

    D3D11Bridge bridge;
    D3D11Bridge::SharedFence fence;
    ComPtr<ID3D11Multithread> multithread;
    std::uint64_t value = 0;
    std::vector<std::shared_ptr<GpuSlot>> slots;
    std::uint32_t slotWidth = 0, slotHeight = 0;
};

CameraSource::CameraSource(D3D12Context &context, CameraSettings settings)
    : m_context(context), m_settings(std::move(settings)), m_id(m_settings.id)
{
    const std::string &id = m_settings.id, &audio = m_settings.audio;
    apply(m_settings);
    /* The camera's own sound, held back by the same delay as its pictures.
     * "auto" is found by the reader thread once it knows the device. */
    if (audio != "none") {
        std::shared_ptr<media::AudioInput> input;
        if (audio == "auto" || audio.empty()) {
            m_lateAudio = std::make_shared<LateAudio>();
            input = m_lateAudio;
        } else {
            input = std::make_shared<media::WasapiInput>(media::AudioInputKind::InputCapture, audio);
        }
        m_audio = std::make_shared<media::DelayedInput>(std::move(input),
                                                        [timing = m_timing] { return timing->delay(); });
    }

    /* Development timing log: one CSV per camera with every captured frame
     * ("c") and every frame the engine picked up ("p"), all times in QPC
     * seconds, for measuring cadence and sync between devices. */
    char *dir = nullptr;
    std::size_t dirLength = 0;
    if (_dupenv_s(&dir, &dirLength, "FLUX_BROADCASTER_CAMERA_LOG") == 0 && dir && *dir) {
        static std::atomic<int> counter{0};
        const std::string path = std::string(dir) + "/camera-" + std::to_string(++counter) + ".csv";
        if (fopen_s(&m_log, path.c_str(), "w") != 0)
            m_log = nullptr;
        if (m_log)
            std::fprintf(m_log, "# %s\nkind,serial,arrival,device,sample,tick\n", id.c_str());
    }
    std::free(dir);
    m_thread = std::thread([this] { run(); });
}

CameraSource::~CameraSource()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
    {
        std::lock_guard lock(g_latencyMutex);
        g_latencies.erase(this);
    }
    if (m_log)
        std::fclose(m_log);
}

void CameraSource::setStatus(std::string status)
{
    std::lock_guard lock(m_mutex);
    m_status = std::move(status);
}

namespace {
std::atomic<double> g_canvasRate{0.0};
} // namespace

void CameraSource::setCanvasRate(double fps)
{
    g_canvasRate = fps;
}

void CameraSource::apply(const CameraSettings &settings)
{
    m_yuv = settings.yuv;
    m_closeWhenInactive = settings.closeWhenInactive;
    m_timing->onItsOwn = settings.onItsOwn;
    if (settings.onItsOwn) { /* the others do not wait for it either */
        std::lock_guard lock(g_latencyMutex);
        g_latencies.erase(this);
    }
}

std::vector<CameraMode> CameraSource::modes() const
{
    std::lock_guard lock(m_mutex);
    return m_modes;
}

CameraMode CameraSource::mode() const
{
    std::lock_guard lock(m_mutex);
    return m_mode;
}

bool CameraSource::idle() const
{
    return m_closeWhenInactive && !m_inUse && media::now_seconds() > m_openUntil;
}

void CameraSource::prepare()
{
    if (m_closeWhenInactive)
        m_openUntil = media::now_seconds() + 10.0;
}

bool CameraSource::loading() const
{
    /* Coming back from being closed: a moment, or it has no signal. */
    const double since = m_opening;
    return m_closeWhenInactive && (m_closed || (since > 0 && media::now_seconds() - since < 4.0));
}

void CameraSource::run()
{
    MediaFoundationScope scope;

    /* A camera that would not open or start (no HDMI signal on a capture
     * card, held by another program, unplugged), or that stopped, is tried
     * again every two seconds: it comes up by itself once the cause is gone. */
    while (!m_stop) {
        if (idle()) {
            {
                /* Its last picture is not shown when it comes back. */
                std::lock_guard lock(m_mutex);
                m_goneSerial = m_frameSerial;
                m_status = "Closed while inactive";
            }
            {
                std::lock_guard lock(g_latencyMutex);
                g_latencies.erase(this);
            }
            m_closed = true;
            while (!m_stop && idle())
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            m_opening = media::now_seconds();
            m_closed = false;
            if (m_stop)
                break;
            setStatus("Opening");
        }
        capture();
        for (int i = 0; i < 20 && !m_stop && !idle(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

namespace {

/* What the reader hands over, one picture at a time. Reading in the calling
 * thread waits for a picture for as long as it takes: for ever from a device
 * that has none to give (a virtual camera nothing sends to), which could then
 * never be closed, nor any camera closed after it. */
class CameraReply final : public IMFSourceReaderCallback {
public:
    struct Read {
        HRESULT result = S_OK;
        DWORD flags = 0;
        LONGLONG time = 0;
        double arrival = 0;
        ComPtr<IMFSample> sample;
    };

    /* The answer to the last ReadSample; false: none yet, after `seconds`. */
    bool wait(double seconds, Read &read)
    {
        std::unique_lock lock(m_mutex);
        if (!m_wake.wait_for(lock, std::chrono::duration<double>(seconds), [&] { return m_there; }))
            return false;
        m_there = false;
        read = std::move(m_read);
        m_read = {};
        return true;
    }

    STDMETHODIMP OnReadSample(HRESULT result, DWORD, DWORD flags, LONGLONG time, IMFSample *sample) override
    {
        const double arrival = media::now_seconds();
        {
            std::lock_guard lock(m_mutex);
            m_read = {result, flags, time, arrival, sample};
            m_there = true;
        }
        m_wake.notify_all();
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent *) override { return S_OK; }

    STDMETHODIMP QueryInterface(REFIID id, void **object) override
    {
        if (id != __uuidof(IUnknown) && id != __uuidof(IMFSourceReaderCallback)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<IMFSourceReaderCallback *>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++m_references; }
    STDMETHODIMP_(ULONG) Release() override
    {
        const ULONG left = --m_references;
        if (left == 0)
            delete this;
        return left;
    }

private:
    ~CameraReply() = default;
    std::atomic<ULONG> m_references{1};
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_there = false;
    Read m_read;
};

} // namespace

void CameraSource::capture()
{
    /* The setting holds the device's symbolic link; when that device is gone
     * (moved to another USB port gives it a new link) or the setting holds a
     * name, the first device with that name opens instead. */
    std::string id = m_id;
    std::string label = "Camera";
    {
        const auto cameras = list_cameras();
        const auto byId = std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.id == id; });
        if (byId != cameras.end())
            label = byId->name;
        if (byId == cameras.end()) {
            const auto byName = std::find_if(cameras.begin(), cameras.end(),
                                             [&](const auto &c) { return c.name == id || c.deviceName == id; });
            if (byName != cameras.end()) {
                id = byName->id;
                label = byName->name;
            }
            else if (id.empty() && !cameras.empty())
                id = cameras.front().id;
            else if (cameras.empty() || id.empty()) {
                setStatus("No camera found");
                return;
            }
        }
    }

    /* Development switch: FLUX_BROADCASTER_CAMERA_DSHOW=1 reads a Cam Link 4K
     * through DirectShow, for comparing the two. */
    if (DirectShowCamera::supported(id)) {
        char *value = nullptr;
        std::size_t length = 0;
        const bool on =
            _dupenv_s(&value, &length, "FLUX_BROADCASTER_CAMERA_DSHOW") == 0 && value && *value && *value != '0';
        std::free(value);
        if (on && captureDirectShow(id, label))
            return;
    }

    ComPtr<IMFAttributes> sourceAttributes;
    MFCreateAttributes(&sourceAttributes, 2);
    sourceAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    sourceAttributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, widen(id).c_str());
    ComPtr<IMFMediaSource> source;
    if (FAILED(MFCreateDeviceSource(sourceAttributes.Get(), &source))) {
        setStatus("Camera unavailable (in use or disconnected)");
        return;
    }
    findSound(id);

    /* The D3D11 device for Media Foundation, made once: MJPEG decoding (in
     * hardware where the GPU has a decoder) and the conversion to NV12 then
     * run on the GPU, and the frames stay there. */
    if (!m_share && !m_shareFailed) {
        try {
            m_share = std::make_unique<GpuShare>(m_context);
        } catch (const std::exception &e) {
            m_shareFailed = true;
            std::fprintf(stderr, "Flux Broadcaster: camera frames on the GPU are not available: %s\n", e.what());
        }
    }
    ComPtr<IMFDXGIDeviceManager> manager;
    if (m_share) {
        UINT token = 0;
        if (FAILED(MFCreateDXGIDeviceManager(&token, &manager)) ||
            FAILED(manager->ResetDevice(m_share->bridge.device(), token)))
            manager.Reset();
    }

    /* With the GPU first; a reader that will not take the device opens
     * without it, frames then come through system memory as before. */
    ComPtr<CameraReply> reply;
    reply.Attach(new CameraReply);
    const auto openReader = [&](bool gpu) {
        ComPtr<IMFAttributes> readerAttributes;
        MFCreateAttributes(&readerAttributes, 6);
        readerAttributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, reply.Get());
        readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        readerAttributes->SetUINT32(MF_LOW_LATENCY, TRUE);
        /* A reader that fails must not shut the device down with it. */
        readerAttributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE);
        if (gpu) {
            readerAttributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get());
            readerAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        }
        ComPtr<IMFSourceReader> created;
        if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), readerAttributes.Get(), &created)))
            return ComPtr<IMFSourceReader>();
        return created;
    };
    /* Native format, read from the device before any reader opens. */
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    ComPtr<IMFMediaType> best;
    CameraMode chosenMode;
    bool asAsked = true;
    {
        std::vector<CameraMode> modes;
        std::vector<ComPtr<IMFMediaType>> types;
        ComPtr<IMFPresentationDescriptor> presentation;
        DWORD streams = 0;
        if (SUCCEEDED(source->CreatePresentationDescriptor(&presentation)))
            presentation->GetStreamDescriptorCount(&streams);
        for (DWORD s = 0; s < streams && types.empty(); ++s) {
            BOOL selected = FALSE;
            ComPtr<IMFStreamDescriptor> descriptor;
            ComPtr<IMFMediaTypeHandler> handler;
            GUID major{};
            if (FAILED(presentation->GetStreamDescriptorByIndex(s, &selected, &descriptor)) ||
                FAILED(descriptor->GetMediaTypeHandler(&handler)) || FAILED(handler->GetMajorType(&major)) ||
                major != MFMediaType_Video)
                continue;
            DWORD count = 0;
            handler->GetMediaTypeCount(&count);
            for (DWORD index = 0; index < count; ++index) {
                ComPtr<IMFMediaType> type;
                if (FAILED(handler->GetMediaTypeByIndex(index, &type)))
                    continue;
                UINT32 width = 0, height = 0, num = 0, den = 1;
                MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
                MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den);
                if (width == 0 || height == 0)
                    continue;
                GUID subtype{};
                type->GetGUID(MF_MT_SUBTYPE, &subtype);
                modes.push_back({width, height, den ? double(num) / double(den) : 0.0, format_name(subtype)});
                types.push_back(type);
                if (m_log)
                    std::fprintf(m_log, "# mode %u: %ux%u %.2f fps, %s\n", unsigned(index), width, height,
                                 modes.back().fps, modes.back().format.c_str());
            }
        }
        CameraSettings wanted = m_settings;
        if (wanted.fps < 0)
            wanted.fps = g_canvasRate;
        const int index = choose_camera_mode(modes, wanted, asAsked);
        if (index >= 0) {
            best = types[std::size_t(index)];
            chosenMode = modes[std::size_t(index)];
            /* Following the canvas, the nearest rate is what was asked for. */
            if (m_settings.fps < 0 && chosenMode.width == wanted.width && chosenMode.height == wanted.height &&
                (wanted.format.empty() || chosenMode.format == wanted.format))
                asAsked = true;
        }
        std::lock_guard lock(m_mutex);
        m_modes = std::move(modes);
        m_mode = chosenMode;
    }

    bool onGpu = manager != nullptr;
    ComPtr<IMFSourceReader> reader = onGpu ? openReader(true) : ComPtr<IMFSourceReader>();
    if (!reader) {
        onGpu = false;
        reader = openReader(false);
    }
    if (!reader) {
        setStatus("Camera could not be opened");
        source->Shutdown();
        return;
    }
    if (best)
        reader->SetCurrentMediaType(stream, nullptr, best.Get());

    ComPtr<IMFMediaType> current;
    reader->GetCurrentMediaType(stream, &current);
    UINT32 width = 0, height = 0, num = 0, den = 1;
    MFGetAttributeSize(current.Get(), MF_MT_FRAME_SIZE, &width, &height);
    MFGetAttributeRatio(current.Get(), MF_MT_FRAME_RATE, &num, &den);
    width &= ~1u;
    height &= ~1u;
    if (m_log)
        std::fprintf(m_log, "# chosen: %ux%u %.2f fps\n", width, height, den ? double(num) / double(den) : 0.0);

    ComPtr<IMFMediaType> output;
    MFCreateMediaType(&output);
    output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, width, height);
    /* The chosen mode's rate, or the reader may go back to another one. */
    if (num && den)
        MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, num, den);
    HRESULT set = reader->SetCurrentMediaType(stream, nullptr, output.Get());
    if (FAILED(set)) {
        output->DeleteItem(MF_MT_FRAME_RATE);
        set = reader->SetCurrentMediaType(stream, nullptr, output.Get());
    }
    if (FAILED(set) && onGpu) {
        /* No conversion to NV12 on this GPU's video processor: the CPU way. */
        onGpu = false;
        reader.Reset(); /* one reader on the source at a time */
        reader = openReader(false);
        if (reader) {
            if (best)
                reader->SetCurrentMediaType(stream, nullptr, best.Get());
            set = reader->SetCurrentMediaType(stream, nullptr, output.Get());
        }
    }
    if (!reader || FAILED(set)) {
        setStatus("Camera format not supported");
        source->Shutdown();
        return;
    }
    if (m_log)
        std::fprintf(m_log, "# frames %s\n", onGpu ? "on the GPU" : "through system memory");
    std::fprintf(stderr, "[camera] %.3f s: %s opened, frames %s\n", media::now_seconds(), label.c_str(),
                 onGpu ? "on the GPU" : "through system memory");
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(stream, TRUE);

    opened(label, width, height, den ? double(num) / double(den) : 0.0);
    if (!asAsked) {
        std::lock_guard lock(m_mutex);
        m_status += " · The mode chosen is not available";
    }

    bool started = false;
    while (!m_stop && !idle()) {
        CameraReply::Read read;
        read.result = reader->ReadSample(stream, 0, nullptr, nullptr, nullptr, nullptr);
        if (SUCCEEDED(read.result)) {
            bool there = false;
            while (!m_stop && !idle() && !(there = reply->wait(0.05, read)))
                ;
            if (!there)
                break; /* asked to close, with no picture to wait for */
        }
        const HRESULT hr = read.result;
        const DWORD flags = read.flags;
        const LONGLONG sampleTime = read.time;
        const double arrival = read.arrival;
        ComPtr<IMFSample> sample = std::move(read.sample);
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            /* MF_E_HW_MFT_FAILED_START_STREAMING: the device opened but would
             * not stream: a capture card without an HDMI signal, or a device
             * another program holds. */
            if (!started && hr == MF_E_HW_MFT_FAILED_START_STREAMING) {
                setStatus("Camera did not start (no signal, or in use by another program)");
            } else {
                /* The code tells a lost signal from a USB fault or a driver
                 * error when a camera keeps dropping out. */
                char reason[64];
                std::snprintf(reason, sizeof reason, "Camera stopped (0x%08lX)", static_cast<unsigned long>(hr));
                setStatus(reason);
            }
            break;
        }
        if (!sample)
            continue;
        started = true;

        /* The capture time the driver stamped: absolute QPC in 100 ns units,
         * turned into media-clock seconds like every other time here. */
        UINT64 deviceTimestamp = 0;
        const double device =
            SUCCEEDED(sample->GetUINT64(MFSampleExtension_DeviceTimestamp, &deviceTimestamp))
                ? media::seconds_from_qpc(std::int64_t(double(deviceTimestamp) * double(media::qpc_frequency()) / 1e7))
                : 0.0;

        /* Copy the picture out and let the sample go at once: the driver has
         * only a few buffers and stops streaming when they are all held. */
        std::shared_ptr<GpuSlot> gpu = onGpu ? m_share->copy(sample.Get(), width, height) : nullptr;
        std::vector<std::uint8_t> data;
        if (!gpu) {
            data = takeSpare();
            if (!copy_nv12(sample.Get(), width, height, data))
                continue;
        }
        sample.Reset();
        deliver(width, height, std::move(data), std::move(gpu), arrival, device, double(sampleTime) / 1e7);
    }
    closed();
    reader.Reset();
    source->Shutdown();
}

/* "auto" sound: the recording device in the same physical device (a capture
 * card's HDMI audio), once found. */
void CameraSource::findSound(const std::string &id)
{
    if (!m_lateAudio || m_lateAudio->found())
        return;
    const std::string endpoint = media::audio_capture_for_container(container_of(id));
    if (!endpoint.empty())
        m_lateAudio->set(std::make_shared<media::WasapiInput>(media::AudioInputKind::InputCapture, endpoint));
}

bool CameraSource::captureDirectShow(const std::string &id, const std::string &label)
{
    DirectShowCamera camera;
    switch (camera.open(id)) {
    case DirectShowCamera::Result::Opened:
        break;
    case DirectShowCamera::Result::Unsupported:
        std::fprintf(stderr, "[camera] %.3f s: %s cannot be read through DirectShow; using Media Foundation\n",
                     media::now_seconds(), label.c_str());
        return false;
    case DirectShowCamera::Result::Unavailable:
        setStatus("Camera unavailable (in use or disconnected)");
        return true;
    }
    findSound(id);

    const std::uint32_t width = camera.width(), height = camera.height();
    const double transfer = camera.transferTime();
    if (m_log)
        std::fprintf(m_log, "# chosen: %ux%u %.2f fps\n# frames through DirectShow\n", width, height, camera.fps());
    opened(label, width, height, camera.fps());

    std::atomic<double> last{media::now_seconds()};
    bool started = false;
    const bool running = camera.start([&](const DirectShowCamera::Frame &frame) {
        const double arrival = media::now_seconds();
        std::vector<std::uint8_t> data = takeSpare();
        data.resize(std::size_t(width) * height * 3 / 2);
        for (std::uint32_t row = 0; row < height + height / 2; ++row)
            std::memcpy(data.data() + std::size_t(row) * width, frame.data + std::size_t(row) * frame.pitch, width);
        deliver(width, height, std::move(data), nullptr, arrival, arrival - transfer, 0);
        last = arrival;
    });
    if (!running) {
        setStatus("Camera did not start (no signal, or in use by another program)");
    } else {
        std::fprintf(stderr, "[camera] %.3f s: %s opened through DirectShow\n", media::now_seconds(), label.c_str());
        const double begin = last;
        while (!m_stop && !idle()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            started = started || last > begin;
            if (camera.lost()) {
                setStatus("Camera stopped");
                break;
            }
            /* DirectShow does not always say so: no pictures, open it again. */
            if (media::now_seconds() - last > 5.0) {
                setStatus(started ? "Camera stopped" : "Camera did not start (no signal, or in use by another program)");
                break;
            }
        }
        if (!m_stop)
            std::fprintf(stderr, "[camera] %.3f s: %s stopped; opening it again\n", media::now_seconds(), label.c_str());
    }
    camera.stop();
    closed();
    return true;
}

void CameraSource::opened(const std::string &label, std::uint32_t width, std::uint32_t height, double fps)
{
    {
        std::lock_guard lock(m_mutex);
        m_fps = fps;
        m_status = std::to_string(width) + "×" + std::to_string(height) + " · " + std::to_string(int(fps + 0.5)) + " fps";
    }
    setSize(width, height);
    m_health.reset();
    m_health.configure(label, fps, "the USB port, cable or signal");
    m_cadence.reset();
}

void CameraSource::closed()
{
    {
        std::lock_guard lock(m_mutex);
        m_pending.clear();
        m_spare.clear();
    }
    m_health.reset();
}

std::vector<std::uint8_t> CameraSource::takeSpare()
{
    std::lock_guard lock(m_mutex);
    if (m_spare.empty())
        return {};
    std::vector<std::uint8_t> data = std::move(m_spare.back());
    m_spare.pop_back();
    return data;
}

void CameraSource::deliver(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> data,
                           std::shared_ptr<GpuSlot> gpu, double arrival, double device, double sampleTime)
{
    m_health.frame(arrival);

    /* The driver's stamps jitter by a millisecond or two (more on USB
     * capture cards); the grid they average to is what the source runs
     * at, and the engine picks pictures by it. */
    const double capture = m_cadence.regularize(device > 0 ? device : arrival);
    double latency = 0;
    {
        std::lock_guard lock(m_mutex);
        /* The maximum, decaying by 0.05 ms a frame (about 1 ms/s): one late
         * frame raises the delay at once, a calmer driver lowers it slowly
         * enough that the chosen frame never flips back and forth. The sound
         * follows it without a break (media::DelayedInput). */
        const double observed = std::clamp(arrival - capture, 0.0, 0.5);
        m_latency = std::max(observed, m_latency - 0.00005);
        latency = m_latency;
        m_timing->latency = latency;
        m_frameWidth = width;
        m_frameHeight = height;
        ++m_frameSerial;
        m_pending.push_back({std::move(data), std::move(gpu), m_frameSerial, capture, arrival, device});
        /* The engine takes them every tick; if it stalls (or the source is
         * not drawn), keep the newest. */
        while (m_pending.size() > 8) {
            if (!m_pending.front().gpu)
                m_spare.push_back(std::move(m_pending.front().data));
            m_pending.pop_front();
        }
        if (m_log)
            std::fprintf(m_log, "c,%llu,%.6f,%.6f,%.6f,\n", (unsigned long long)m_frameSerial, arrival, device,
                         sampleTime);
    }
    m_opening = 0;
    publishLatency(latency);
}

void CameraSource::publishLatency(double latency)
{
    if (m_timing->onItsOwn)
        return;
    std::lock_guard lock(g_latencyMutex);
    g_latencies[this] = latency;
}

double CameraSource::sharedLatency()
{
    std::lock_guard lock(g_latencyMutex);
    double latency = 0;
    for (const auto &[camera, value] : g_latencies)
        latency = std::max(latency, value);
    return latency;
}

bool CameraSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    /* Seconds at the end of each step; said when the whole took long. */
    struct Steps {
        double start = media::now_seconds(), released = 0, locked = 0, queued = 0;
        std::size_t releasedCount = 0;
        ~Steps()
        {
            const double end = media::now_seconds();
            if (end - start < 0.03)
                return;
            char note[200];
            std::snprintf(note, sizeof note,
                          "camera steps ms: release %zu textures %.1f, lock %.1f, queue %.1f, rest %.1f",
                          releasedCount, (released - start) * 1000.0, (locked - released) * 1000.0,
                          (queued - locked) * 1000.0, (end - queued) * 1000.0);
            t_slowSourceNote = note;
        }
    } steps;
    steps.releasedCount = std::erase_if(
        m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });
    steps.released = steps.locked = steps.queued = media::now_seconds();

    std::deque<Pending> arrived;
    std::uint32_t width = 0, height = 0;
    double fps = 0;
    std::uint64_t gone = 0;
    {
        std::lock_guard lock(m_mutex);
        gone = m_goneSerial;
        arrived.swap(m_pending);
        width = m_frameWidth;
        height = m_frameHeight;
        fps = m_fps;
    }
    steps.locked = steps.queued = media::now_seconds();
    if (width == 0 || height == 0)
        return false;

    /* Delay from capture to program: the slowest camera's latency, a margin
     * for its jitter, and the user's offset. */
    const double interval = fps > 1 ? 1.0 / fps : 1.0 / 30.0;
    const double delay = m_timing->delay();

    ID3D12Device *device = frame.context.device();
    if (m_textureWidth != width || m_textureHeight != height) {
        for (auto &slot : m_ring)
            if (slot.texture)
                m_retired.emplace_back(slot.texture, frame.frameFenceValue);
        m_ring.clear();
        for (auto &slot : m_gpuRing)
            m_retired.emplace_back(slot.gpu->texture, frame.frameFenceValue);
        m_gpuRing.clear();
        m_textureWidth = width;
        m_textureHeight = height;
    }
    /* Enough frames to reach back by the delay, plus the frame being shown
     * and one arriving; at most about 400 MB of textures. */
    const std::size_t frameBytes = std::size_t(width) * height * 3 / 2;
    const std::size_t cap = std::max<std::size_t>(3, (400u << 20) / std::max<std::size_t>(frameBytes, 1));
    const std::size_t wanted = std::min(cap, std::size_t(std::ceil((delay + 2 * interval) / interval)) + 1);

    /* Frames on the GPU already: the queue waits there for the newest copy,
     * once; the oldest beyond what the delay needs go back to the reader. */
    std::uint64_t readyValue = 0;
    ID3D12Fence *ready = nullptr;
    for (auto &pending : arrived) {
        if (!pending.gpu || pending.gpu->width != width || pending.gpu->height != height)
            continue;
        readyValue = std::max(readyValue, pending.gpu->readyValue);
        ready = pending.gpu->ready.Get();
        Slot slot;
        slot.gpu = std::move(pending.gpu);
        slot.serial = pending.serial;
        slot.capture = pending.capture;
        slot.arrival = pending.arrival;
        slot.device = pending.device;
        m_gpuRing.push_back(std::move(slot));
    }
    std::erase_if(arrived, [](const Pending &pending) { return pending.data.empty(); });
    if (ready)
        frame.context.waitOnQueue(ready, readyValue, "the copy of a camera frame: " + m_id);
    while (m_gpuRing.size() > wanted) {
        m_retired.emplace_back(m_gpuRing.front().gpu->texture, frame.frameFenceValue);
        m_gpuRing.pop_front();
    }
    steps.queued = media::now_seconds();
    /* Frames on the GPU have taken over: the upload ring is not needed. */
    if (!m_gpuRing.empty() && arrived.empty() && !m_ring.empty() &&
        std::all_of(m_ring.begin(), m_ring.end(),
                    [&](const Slot &slot) { return slot.serial < m_gpuRing.front().serial; })) {
        for (auto &slot : m_ring)
            m_retired.emplace_back(slot.texture, frame.frameFenceValue);
        m_ring.clear();
    }

    /* Two new textures a frame at most: a 4K ring made at once takes the
     * render thread longer than a frame. Until it is complete, the newest
     * frames fill the slots there are. */
    for (int made = 0; !arrived.empty() && m_ring.size() < wanted && made < 2; ++made) {
        Slot slot;
        slot.texture = create_texture_2d(device, width, height, DXGI_FORMAT_NV12, D3D12_RESOURCE_FLAG_NONE,
                                         D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                         L"Flux Broadcaster camera frame");
        m_ring.push_back(std::move(slot));
    }

    /* Every arrived frame goes into the slot holding the oldest one. More
     * than the ring holds can only happen after a stall: keep the newest. */
    while (arrived.size() > m_ring.size())
        arrived.pop_front();
    for (const auto &pending : arrived) {
        auto oldest = std::min_element(m_ring.begin(), m_ring.end(),
                                       [](const Slot &a, const Slot &b) { return a.serial < b.serial; });
        upload(frame, *oldest, pending, width, height);
    }
    {
        std::lock_guard lock(m_mutex);
        for (auto &pending : arrived)
            if (m_spare.size() < 4)
                m_spare.push_back(std::move(pending.data));
    }

    /* The newest frame captured at least the delay before this tick (a
     * little more while frames fall due right at the ticks, see FramePicker);
     * before one exists (just opened), the oldest there is. */
    const double due = frame.timeSeconds - delay;
    const double latest = due - m_picker.leastAge(interval);
    const Slot *chosen = nullptr;
    const Slot *oldest = nullptr;
    const auto consider = [&](const Slot &slot) {
        if (slot.serial <= gone)
            return;
        if (!oldest || slot.serial < oldest->serial)
            oldest = &slot;
        if (slot.capture <= latest && (!chosen || slot.serial > chosen->serial))
            chosen = &slot;
    };
    for (const auto &slot : m_ring)
        consider(slot);
    for (const auto &slot : m_gpuRing)
        consider(slot);
    if (chosen)
        m_picker.shown(due - chosen->capture, interval);
    else
        chosen = oldest;
    if (!chosen)
        return false;
    if (m_log && chosen->serial != m_shownSerial)
        std::fprintf(m_log, "p,%llu,%.6f,%.6f,,%.6f\n", (unsigned long long)chosen->serial, chosen->arrival,
                     chosen->device, frame.timeSeconds);
    m_shownSerial = chosen->serial;

    if (chosen->gpu) {
        chosen->gpu->readUntil = frame.frameFenceValue;
        /* Shared textures decay to COMMON between uses on different devices. */
        picture.texture = frame.graph.importTexture(chosen->gpu->texture.Get(), {width, height, DXGI_FORMAT_NV12},
                                                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                    "Camera (GPU)");
        picture.layout = PixelLayout::Nv12;
        picture.yuv = m_yuv;
        picture.format = DXGI_FORMAT_NV12;
        picture.width = width;
        picture.height = height;
        return true;
    }

    picture.texture = frame.graph.importTexture(chosen->texture.Get(), {width, height, DXGI_FORMAT_NV12},
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Camera");
    picture.layout = PixelLayout::Nv12;
    picture.yuv = m_yuv;
    picture.format = DXGI_FORMAT_NV12;
    picture.width = width;
    picture.height = height;
    return true;
}

bool CameraSource::upload(SourceFrameContext &frame, Slot &slot, const Pending &pending, std::uint32_t width,
                          std::uint32_t height)
{
    ID3D12Device *device = frame.context.device();
    D3D12_RESOURCE_DESC desc = slot.texture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2];
    UINT rows[2];
    UINT64 rowSizes[2];
    UINT64 total = 0;
    device->GetCopyableFootprints(&desc, 0, 2, 0, layouts, rows, rowSizes, &total);

    /* Y rows, then interleaved CbCr rows, packed at the frame's width. */
    if (pending.data.size() < std::size_t(width) * height * 3 / 2)
        return false;
    const LONG pitch = LONG(width);

    auto staging = frame.context.allocateUpload(total);
    const std::uint8_t *src = pending.data.data();
    for (int plane = 0; plane < 2; ++plane) {
        for (UINT row = 0; row < rows[plane]; ++row) {
            std::memcpy(static_cast<std::uint8_t *>(staging.cpu) + layouts[plane].Offset +
                            std::size_t(row) * layouts[plane].Footprint.RowPitch,
                        src, width);
            src += pitch;
        }
    }

    ID3D12GraphicsCommandList *list = frame.list;
    auto barrier = transition_barrier(slot.texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                      D3D12_RESOURCE_STATE_COPY_DEST);
    list->ResourceBarrier(1, &barrier);
    for (UINT plane = 0; plane < 2; ++plane) {
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = slot.texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = plane;
        D3D12_TEXTURE_COPY_LOCATION srcLocation{};
        srcLocation.pResource = staging.buffer;
        srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLocation.PlacedFootprint = layouts[plane];
        srcLocation.PlacedFootprint.Offset += staging.offset;
        list->CopyTextureRegion(&dst, 0, 0, 0, &srcLocation, nullptr);
    }
    barrier = transition_barrier(slot.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &barrier);

    slot.serial = pending.serial;
    slot.capture = pending.capture;
    slot.arrival = pending.arrival;
    slot.device = pending.device;
    return true;
}

std::string CameraSource::status() const
{
    std::lock_guard lock(m_mutex);
    if (m_frameSerial == m_goneSerial)
        return m_status;
    /* What the picture waits for: the shared delay plus this camera's offset. */
    const double delay = m_timing->delay();
    return m_status + " · " + std::to_string(int(std::lround(delay * 1000))) + " ms";
}

} // namespace flux::broadcaster::engine
