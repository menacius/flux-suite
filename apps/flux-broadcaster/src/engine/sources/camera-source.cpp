#include "camera-source.h"

#include "../media/media-clock.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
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

CameraSource::CameraSource(D3D12Context &context, const std::string &id) : m_context(context), m_id(id)
{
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

    /* The setting holds the device's symbolic link; when that device is gone
     * (moved to another USB port gives it a new link) or the setting holds a
     * name, the first device with that name opens instead. */
    std::string id = m_id;
    {
        const auto cameras = list_cameras();
        const auto byId = std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.id == id; });
        if (byId == cameras.end()) {
            const auto byName =
                std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.name == id; });
            if (byName != cameras.end())
                id = byName->id;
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

    while (!m_stop) {
        DWORD flags = 0;
        LONGLONG sampleTime = 0;
        ComPtr<IMFSample> sample;
        const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, &sampleTime, &sample);
        const double arrival = media::now_seconds();
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            setStatus("Camera stopped");
            break;
        }
        if (!sample)
            continue;

        /* The capture time the driver stamped: absolute QPC in 100 ns units,
         * turned into media-clock seconds like every other time here. */
        UINT64 deviceTimestamp = 0;
        const double device =
            SUCCEEDED(sample->GetUINT64(MFSampleExtension_DeviceTimestamp, &deviceTimestamp))
                ? media::seconds_from_qpc(std::int64_t(double(deviceTimestamp) * double(media::qpc_frequency()) / 1e7))
                : 0.0;

        /* The engine copies straight out of the sample's buffer: one copy per
         * frame instead of two, which matters at 4K (12 MB a frame). */
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
            continue;

        std::lock_guard lock(m_mutex);
        m_buffer = std::move(buffer);
        m_frameWidth = width;
        m_frameHeight = height;
        ++m_frameSerial;
        m_frameArrival = arrival;
        m_frameDevice = device;
        if (m_log)
            std::fprintf(m_log, "c,%llu,%.6f,%.6f,%.6f,\n", (unsigned long long)m_frameSerial, arrival, device,
                         double(sampleTime) / 1e7);
    }
    {
        std::lock_guard lock(m_mutex);
        m_buffer.Reset();
    }
    reader.Reset();
    source->Shutdown();
}

bool CameraSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });

    std::unique_lock lock(m_mutex);
    if (m_frameSerial == 0 || (!m_buffer && m_uploadedSerial != m_frameSerial))
        return false;
    const std::uint32_t width = m_frameWidth;
    const std::uint32_t height = m_frameHeight;

    ID3D12Device *device = frame.context.device();
    D3D12_RESOURCE_STATES current = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (!m_texture || m_textureWidth != width || m_textureHeight != height) {
        if (m_texture)
            m_retired.emplace_back(m_texture, frame.frameFenceValue);
        m_texture = create_texture_2d(device, width, height, DXGI_FORMAT_NV12, D3D12_RESOURCE_FLAG_NONE,
                                      D3D12_RESOURCE_STATE_COPY_DEST, L"Flux Broadcaster camera frame");
        m_textureWidth = width;
        m_textureHeight = height;
        m_uploadedSerial = 0;
        current = D3D12_RESOURCE_STATE_COPY_DEST;
    }

    if (m_uploadedSerial != m_frameSerial) {
        D3D12_RESOURCE_DESC desc = m_texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2];
        UINT rows[2];
        UINT64 rowSizes[2];
        UINT64 total = 0;
        device->GetCopyableFootprints(&desc, 0, 2, 0, layouts, rows, rowSizes, &total);

        ComPtr<IMFMediaBuffer> buffer = m_buffer;
        const std::uint64_t serial = m_frameSerial;
        if (m_log)
            std::fprintf(m_log, "p,%llu,%.6f,%.6f,,%.6f\n", (unsigned long long)serial, m_frameArrival,
                         m_frameDevice, frame.timeSeconds);
        lock.unlock();

        /* Y rows, then interleaved CbCr rows, at the buffer's own pitch. */
        ComPtr<IMF2DBuffer> buffer2d;
        BYTE *scanline = nullptr;
        LONG pitch = 0;
        const bool locked2d = SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&scanline, &pitch));
        if (!locked2d) {
            BYTE *data = nullptr;
            DWORD length = 0;
            if (FAILED(buffer->Lock(&data, nullptr, &length)) || length < DWORD(width) * height * 3 / 2) {
                if (data)
                    buffer->Unlock();
                return m_uploadedSerial != 0 && importPicture(frame, picture, width, height, current);
            }
            scanline = data;
            pitch = LONG(width);
        }
        if (pitch <= 0) {
            /* Bottom-up buffers do not occur for NV12. */
            if (locked2d)
                buffer2d->Unlock2D();
            else
                buffer->Unlock();
            return m_uploadedSerial != 0 && importPicture(frame, picture, width, height, current);
        }

        auto upload = frame.context.allocateUpload(total);
        const std::uint8_t *src = scanline;
        for (int plane = 0; plane < 2; ++plane) {
            for (UINT row = 0; row < rows[plane]; ++row) {
                std::memcpy(static_cast<std::uint8_t *>(upload.cpu) + layouts[plane].Offset +
                                std::size_t(row) * layouts[plane].Footprint.RowPitch,
                            src, width);
                src += pitch;
            }
        }
        if (locked2d)
            buffer2d->Unlock2D();
        else
            buffer->Unlock();
        m_uploadedSerial = serial;

        ID3D12GraphicsCommandList *list = frame.list;
        if (current != D3D12_RESOURCE_STATE_COPY_DEST) {
            const auto barrier = transition_barrier(m_texture.Get(), current, D3D12_RESOURCE_STATE_COPY_DEST);
            list->ResourceBarrier(1, &barrier);
            current = D3D12_RESOURCE_STATE_COPY_DEST;
        }
        for (UINT plane = 0; plane < 2; ++plane) {
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = m_texture.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = plane;
            D3D12_TEXTURE_COPY_LOCATION srcLocation{};
            srcLocation.pResource = upload.buffer;
            srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLocation.PlacedFootprint = layouts[plane];
            srcLocation.PlacedFootprint.Offset += upload.offset;
            list->CopyTextureRegion(&dst, 0, 0, 0, &srcLocation, nullptr);
        }
    } else {
        lock.unlock();
    }
    return importPicture(frame, picture, width, height, current);
}

bool CameraSource::importPicture(SourceFrameContext &frame, SourcePicture &picture, std::uint32_t width,
                                 std::uint32_t height, D3D12_RESOURCE_STATES current)
{
    picture.texture = frame.graph.importTexture(m_texture.Get(), {width, height, DXGI_FORMAT_NV12}, current,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Camera");
    picture.layout = PixelLayout::Nv12;
    picture.format = DXGI_FORMAT_NV12;
    picture.width = width;
    picture.height = height;
    return true;
}

std::string CameraSource::status() const
{
    std::lock_guard lock(m_mutex);
    return m_status;
}

} // namespace flux::broadcaster::engine
