#include "camera-source.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <cstring>
#include <cwchar>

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
    for (UINT32 i = 0; i < count; ++i) {
        cameras.push_back({attribute_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK),
                           attribute_string(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME)});
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    return cameras;
}

CameraSource::CameraSource(D3D12Context &context, const std::string &id) : m_context(context), m_id(id)
{
    m_thread = std::thread([this] { run(); });
}

CameraSource::~CameraSource()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

void CameraSource::setStatus(std::string status)
{
    std::lock_guard lock(m_mutex);
    m_status = std::move(status);
}

void CameraSource::run()
{
    MediaFoundationScope scope;

    std::string id = m_id;
    if (id.empty()) {
        const auto cameras = list_cameras();
        if (cameras.empty()) {
            setStatus("No camera found");
            return;
        }
        id = cameras.front().id;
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

    /* Native format: smooth motion (29.97 fps or more) first, then the largest
       size up to 1920×1080, then the highest rate. A 20 fps mode at a larger
       size judders on a 60 fps canvas. */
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
        if (width * height > 1920u * 1080u || width == 0)
            continue;
        const UINT64 fps100 = den ? UINT64(num) * 100 / den : 0;
        const UINT64 smooth = fps100 >= 2997 ? 1 : 0;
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

    std::vector<std::uint8_t> staging(std::size_t(width) * height * 3 / 2);
    while (!m_stop) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            setStatus("Camera stopped");
            break;
        }
        if (!sample)
            continue;

        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
            continue;

        /* Pack Y and CbCr rows tightly, whatever pitch the buffer has. */
        ComPtr<IMF2DBuffer> buffer2d;
        BYTE *scanline = nullptr;
        LONG pitch = 0;
        BYTE *data = nullptr;
        DWORD length = 0;
        bool locked2d = SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&scanline, &pitch));
        if (!locked2d) {
            if (FAILED(buffer->Lock(&data, nullptr, &length)))
                continue;
            scanline = data;
            pitch = LONG(width);
        }
        if (pitch > 0) {
            const std::size_t rows = std::size_t(height) * 3 / 2;
            for (std::size_t row = 0; row < rows; ++row)
                std::memcpy(staging.data() + row * width, scanline + row * std::size_t(pitch), width);
        }
        if (locked2d)
            buffer2d->Unlock2D();
        else
            buffer->Unlock();

        std::lock_guard lock(m_mutex);
        m_frame.swap(staging);
        if (staging.size() != m_frame.size())
            staging.resize(m_frame.size());
        m_frameWidth = width;
        m_frameHeight = height;
        ++m_frameSerial;
    }
    reader.Reset();
    source->Shutdown();
}

bool CameraSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });

    std::unique_lock lock(m_mutex);
    if (m_frameSerial == 0)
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

        auto upload = frame.context.allocateUpload(total);
        const std::uint8_t *src = m_frame.data();
        for (int plane = 0; plane < 2; ++plane) {
            /* Plane 1 rows hold interleaved CbCr: `width` bytes each. */
            for (UINT row = 0; row < rows[plane]; ++row) {
                std::memcpy(static_cast<std::uint8_t *>(upload.cpu) + layouts[plane].Offset +
                                std::size_t(row) * layouts[plane].Footprint.RowPitch,
                            src, width);
                src += width;
            }
        }
        m_uploadedSerial = m_frameSerial;
        lock.unlock();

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
