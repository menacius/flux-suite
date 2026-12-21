#include "camera-source.h"

#include "../media/media-clock.h"
#include "frame-cadence.h"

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
        cameras.push_back({attribute_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK),
                           std::move(name)});
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    return cameras;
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

CameraSource::CameraSource(D3D12Context &context, const std::string &id, const std::string &audio)
    : m_context(context), m_id(id)
{
    /* The camera's own sound, held back by the same delay as its pictures. */
    std::string endpoint = audio == "auto" || audio.empty() ? std::string() : audio;
    if (audio == "auto" || audio.empty()) {
        std::string link = id;
        const auto cameras = list_cameras();
        const auto byId = std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.id == id; });
        if (byId == cameras.end()) {
            const auto byName =
                std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.name == id; });
            link = byName != cameras.end() ? byName->id : !cameras.empty() && id.empty() ? cameras.front().id : id;
        }
        endpoint = media::audio_capture_for_container(container_of(link));
    }
    if (audio != "none" && !endpoint.empty()) {
        auto offset = m_syncOffset;
        m_audio = std::make_shared<media::DelayedInput>(
            std::make_shared<media::WasapiInput>(media::AudioInputKind::InputCapture, endpoint),
            [offset] { return std::max(0.0, sharedLatency() + 0.004 + offset->load()); });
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

void CameraSource::run()
{
    MediaFoundationScope scope;

    /* A camera that would not open or start (no HDMI signal on a capture
     * card, held by another program, unplugged), or that stopped, is tried
     * again every two seconds: it comes up by itself once the cause is gone. */
    while (!m_stop) {
        capture();
        for (int i = 0; i < 20 && !m_stop; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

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
            const auto byName =
                std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.name == id; });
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

    ComPtr<IMFAttributes> sourceAttributes;
    MFCreateAttributes(&sourceAttributes, 2);
    sourceAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    sourceAttributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, widen(id).c_str());
    ComPtr<IMFMediaSource> source;
    if (FAILED(MFCreateDeviceSource(sourceAttributes.Get(), &source))) {
        setStatus("Camera unavailable (in use or disconnected)");
        return;
    }

    ComPtr<IMFAttributes> readerAttributes;
    MFCreateAttributes(&readerAttributes, 2);
    readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    readerAttributes->SetUINT32(MF_LOW_LATENCY, TRUE);
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), readerAttributes.Get(), &reader))) {
        setStatus("Camera could not be opened");
        source->Shutdown();
        return;
    }

    /* Native format: smooth motion (24 fps or more) first, then the largest
       size up to 3840×2160, then the highest rate. A 15 fps mode at a larger
       size judders on any canvas. */
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    ComPtr<IMFMediaType> best;
    UINT64 bestScore = 0;
    for (DWORD index = 0;; ++index) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(stream, index, &type)))
            break;
        UINT32 width = 0, height = 0, num = 0, den = 1;
        MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
        MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den);
        if (width * height > 3840u * 2160u || width == 0)
            continue;
        const UINT64 fps100 = den ? UINT64(num) * 100 / den : 0;
        if (m_log) {
            GUID subtype{};
            type->GetGUID(MF_MT_SUBTYPE, &subtype);
            std::fprintf(m_log, "# mode %u: %ux%u %.2f fps, subtype %08lX\n", unsigned(index), width, height,
                         double(fps100) / 100.0, static_cast<unsigned long>(subtype.Data1));
        }
        const UINT64 smooth = fps100 >= 2397 ? 1 : 0;
        const UINT64 score = (smooth << 62) + UINT64(width) * height * 100000 + std::min<UINT64>(fps100, 99999);
        if (score > bestScore) {
            bestScore = score;
            best = type;
        }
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
    if (FAILED(reader->SetCurrentMediaType(stream, nullptr, output.Get()))) {
        setStatus("Camera format not supported");
        source->Shutdown();
        return;
    }
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(stream, TRUE);

    {
        std::lock_guard lock(m_mutex);
        m_fps = den ? double(num) / double(den) : 0.0;
        m_status = std::to_string(width) + "×" + std::to_string(height) + " · " +
                   std::to_string(int(m_fps + 0.5)) + " fps";
    }
    setSize(width, height);
    m_health.reset();
    m_health.configure(label, m_fps, "the USB port, cable or signal");

    bool started = false;
    FrameCadence cadence;
    while (!m_stop) {
        DWORD flags = 0;
        LONGLONG sampleTime = 0;
        ComPtr<IMFSample> sample;
        const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, &sampleTime, &sample);
        const double arrival = media::now_seconds();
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
        m_health.frame(arrival);

        /* The capture time the driver stamped: absolute QPC in 100 ns units,
         * turned into media-clock seconds like every other time here. */
        UINT64 deviceTimestamp = 0;
        const double device =
            SUCCEEDED(sample->GetUINT64(MFSampleExtension_DeviceTimestamp, &deviceTimestamp))
                ? media::seconds_from_qpc(std::int64_t(double(deviceTimestamp) * double(media::qpc_frequency()) / 1e7))
                : 0.0;

        /* Copy the picture out and let the sample go at once: the driver has
         * only a few buffers and stops streaming when they are all held. */
        std::vector<std::uint8_t> data;
        {
            std::lock_guard lock(m_mutex);
            if (!m_spare.empty()) {
                data = std::move(m_spare.back());
                m_spare.pop_back();
            }
        }
        if (!copy_nv12(sample.Get(), width, height, data))
            continue;
        sample.Reset();

        /* The driver's stamps jitter by a millisecond or two (more on USB
         * capture cards); the grid they average to is what the source runs
         * at, and the engine picks pictures by it. */
        const double capture = cadence.regularize(device > 0 ? device : arrival);
        double latency = 0;
        {
            std::lock_guard lock(m_mutex);
            /* The maximum, decaying by 0.05 ms a frame (about 1 ms/s): one late
             * frame raises the delay at once, a calmer driver lowers it slowly
             * enough that the chosen frame never flips back and forth. */
            const double observed = std::clamp(arrival - capture, 0.0, 0.5);
            m_latency = std::max(observed, m_latency - 0.00005);
            latency = m_latency;
            m_frameWidth = width;
            m_frameHeight = height;
            ++m_frameSerial;
            m_pending.push_back({std::move(data), m_frameSerial, capture, arrival, device});
            /* The engine takes them every tick; if it stalls (or the source is
             * not drawn), keep the newest. */
            while (m_pending.size() > 8) {
                m_spare.push_back(std::move(m_pending.front().data));
                m_pending.pop_front();
            }
            if (m_log)
                std::fprintf(m_log, "c,%llu,%.6f,%.6f,%.6f,\n", (unsigned long long)m_frameSerial, arrival, device,
                             double(sampleTime) / 1e7);
        }
        publishLatency(latency);
    }
    {
        std::lock_guard lock(m_mutex);
        m_pending.clear();
        m_spare.clear();
    }
    m_health.reset();
    reader.Reset();
    source->Shutdown();
}

void CameraSource::publishLatency(double latency)
{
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
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });

    std::deque<Pending> arrived;
    std::uint32_t width = 0, height = 0;
    double fps = 0;
    {
        std::lock_guard lock(m_mutex);
        arrived.swap(m_pending);
        width = m_frameWidth;
        height = m_frameHeight;
        fps = m_fps;
    }
    if (width == 0 || height == 0)
        return false;

    /* Delay from capture to program: the slowest camera's latency, a margin
     * for its jitter, and the user's offset. */
    const double interval = fps > 1 ? 1.0 / fps : 1.0 / 30.0;
    const double delay = std::max(0.0, sharedLatency() + 0.004 + m_syncOffset->load());

    ID3D12Device *device = frame.context.device();
    if (m_textureWidth != width || m_textureHeight != height) {
        for (auto &slot : m_ring)
            if (slot.texture)
                m_retired.emplace_back(slot.texture, frame.frameFenceValue);
        m_ring.clear();
        m_textureWidth = width;
        m_textureHeight = height;
    }
    /* Enough frames to reach back by the delay, plus the frame being shown
     * and one arriving; at most about 400 MB of textures. */
    const std::size_t frameBytes = std::size_t(width) * height * 3 / 2;
    const std::size_t cap = std::max<std::size_t>(3, (400u << 20) / std::max<std::size_t>(frameBytes, 1));
    const std::size_t wanted = std::min(cap, std::size_t(std::ceil((delay + 2 * interval) / interval)) + 1);
    while (m_ring.size() < wanted) {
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

    /* The newest frame captured at least the delay before this tick; before
     * one exists (just opened), the oldest there is. */
    const Slot *chosen = nullptr;
    const Slot *oldest = nullptr;
    for (const auto &slot : m_ring) {
        if (slot.serial == 0)
            continue;
        if (!oldest || slot.serial < oldest->serial)
            oldest = &slot;
        if (slot.capture + delay <= frame.timeSeconds && (!chosen || slot.serial > chosen->serial))
            chosen = &slot;
    }
    if (!chosen)
        chosen = oldest;
    if (!chosen)
        return false;
    if (m_log && chosen->serial != m_shownSerial)
        std::fprintf(m_log, "p,%llu,%.6f,%.6f,,%.6f\n", (unsigned long long)chosen->serial, chosen->arrival,
                     chosen->device, frame.timeSeconds);
    m_shownSerial = chosen->serial;

    picture.texture = frame.graph.importTexture(chosen->texture.Get(), {width, height, DXGI_FORMAT_NV12},
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Camera");
    picture.layout = PixelLayout::Nv12;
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
    if (m_frameSerial == 0)
        return m_status;
    /* What the picture waits for: the shared delay plus this camera's offset. */
    const double delay = sharedLatency() + 0.004 + m_syncOffset->load();
    return m_status + " · " + std::to_string(int(std::lround(delay * 1000))) + " ms";
}

} // namespace flux::broadcaster::engine
