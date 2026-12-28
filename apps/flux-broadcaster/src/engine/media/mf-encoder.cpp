#include "mf-encoder.h"

#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <codecapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace flux::broadcaster::media {

using engine::throw_if_failed;

namespace {

GUID subtype_of(const std::string &codec)
{
    if (codec == "hevc")
        return MFVideoFormat_HEVC;
    if (codec == "av1")
        return MFVideoFormat_AV1;
    return MFVideoFormat_H264;
}

LUID luid_of(std::uint64_t value)
{
    LUID luid;
    luid.LowPart = DWORD(value & 0xffffffffu);
    luid.HighPart = LONG(value >> 32);
    return luid;
}

/* The GPU's hardware encoders of a codec, best first. */
std::vector<ComPtr<IMFActivate>> encoders_of(std::uint64_t gpu, const std::string &codec)
{
    std::vector<ComPtr<IMFActivate>> found;
    ComPtr<IMFAttributes> attributes;
    if (FAILED(MFCreateAttributes(&attributes, 1)))
        return found;
    const LUID luid = luid_of(gpu);
    attributes->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8 *>(&luid), sizeof(luid));
    const MFT_REGISTER_TYPE_INFO input{MFMediaType_Video, MFVideoFormat_NV12};
    const MFT_REGISTER_TYPE_INFO output{MFMediaType_Video, subtype_of(codec)};
    IMFActivate **activates = nullptr;
    UINT32 count = 0;
    if (FAILED(MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &input,
                        &output, attributes.Get(), &activates, &count)))
        return found;
    for (UINT32 i = 0; i < count; ++i) {
        found.emplace_back();
        found.back().Attach(activates[i]);
    }
    CoTaskMemFree(activates);
    return found;
}

ComPtr<IDXGIAdapter1> adapter_of(std::uint64_t gpu)
{
    ComPtr<IDXGIFactory4> factory;
    throw_if_failed(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    ComPtr<IDXGIAdapter1> adapter;
    throw_if_failed(factory->EnumAdapterByLuid(luid_of(gpu), IID_PPV_ARGS(&adapter)), "EnumAdapterByLuid");
    return adapter;
}

/* The stream headers at the front of an Annex B keyframe (H.264 SPS and
 * PPS, HEVC VPS, SPS and PPS), or AV1's sequence header OBU. */
std::vector<std::uint8_t> headers_of(const std::vector<std::uint8_t> &data, const std::string &codec)
{
    std::vector<std::uint8_t> headers;
    if (codec == "av1") {
        std::size_t at = 0;
        while (at < data.size()) {
            const std::uint8_t first = data[at];
            const int type = (first >> 3) & 15;
            std::size_t p = at + 1 + ((first & 4) ? 1 : 0);
            std::uint64_t size = 0;
            if (!(first & 2))
                break;
            for (int shift = 0; p < data.size() && shift < 56; shift += 7) {
                const std::uint8_t byte = data[p++];
                size |= std::uint64_t(byte & 127) << shift;
                if (!(byte & 128))
                    break;
            }
            if (size > data.size() - std::min(p, data.size()))
                break;
            if (type == 1) {
                headers.assign(data.begin() + std::ptrdiff_t(at), data.begin() + std::ptrdiff_t(p + size));
                break;
            }
            at = p + std::size_t(size);
        }
        return headers;
    }
    std::vector<std::size_t> starts; /* of each NAL's start code */
    std::vector<std::size_t> payloads;
    for (std::size_t i = 0; i + 3 <= data.size(); ++i)
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            starts.push_back(i > 0 && data[i - 1] == 0 ? i - 1 : i);
            payloads.push_back(i + 3);
            i += 2;
        }
    for (std::size_t n = 0; n < payloads.size(); ++n) {
        if (payloads[n] >= data.size())
            break;
        const int type = codec == "hevc" ? (data[payloads[n]] >> 1) & 63 : data[payloads[n]] & 31;
        const bool header = codec == "hevc" ? type >= 32 && type <= 34 : type == 7 || type == 8;
        if (!header)
            continue;
        const std::size_t end = n + 1 < starts.size() ? starts[n + 1] : data.size();
        headers.insert(headers.end(), data.begin() + std::ptrdiff_t(starts[n]), data.begin() + std::ptrdiff_t(end));
    }
    return headers;
}

void set_value(ICodecAPI *codec, const GUID &what, std::uint32_t value)
{
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_UI4;
    v.ulVal = value;
    codec->SetValue(&what, &v); /* what a card lacks it keeps its own way */
}

void set_flag(ICodecAPI *codec, const GUID &what, bool value)
{
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    codec->SetValue(&what, &v);
}

/* A D3D11 device on the GPU, for a transform to encode with. */
void create_device(std::uint64_t gpu, ComPtr<ID3D11Device> &device, ComPtr<ID3D11DeviceContext> &context,
                   ComPtr<IMFDXGIDeviceManager> &manager)
{
    const ComPtr<IDXGIAdapter1> adapter = adapter_of(gpu);
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    throw_if_failed(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                      D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                      D3D11_SDK_VERSION, &device, nullptr, &context),
                    "D3D11CreateDevice (encoder)");
    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(context.As(&multithread)))
        multithread->SetMultithreadProtected(TRUE);
    UINT token = 0;
    throw_if_failed(MFCreateDXGIDeviceManager(&token, &manager), "MFCreateDXGIDeviceManager");
    throw_if_failed(manager->ResetDevice(device.Get(), token), "ResetDevice (encoder)");
}

/* Whether the GPU's transform takes the codec: Windows lists encoders a
 * card does not have (AV1 on one without it), so it is asked. */
bool accepts(std::uint64_t gpu, const std::string &codec, IMFActivate *activate)
{
    bool ok = false;
    try {
        ComPtr<IMFTransform> transform;
        throw_if_failed(activate->ActivateObject(IID_PPV_ARGS(&transform)), "ActivateObject");
        ComPtr<IMFAttributes> attributes;
        throw_if_failed(transform->GetAttributes(&attributes), "attributes");
        attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<IMFDXGIDeviceManager> manager;
        create_device(gpu, device, context, manager);
        throw_if_failed(transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, ULONG_PTR(manager.Get())), "device");
        DWORD in = 0, out = 0;
        if (transform->GetStreamIDs(1, &in, 1, &out) != S_OK)
            out = 0;
        ComPtr<IMFMediaType> type;
        throw_if_failed(MFCreateMediaType(&type), "MFCreateMediaType");
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, subtype_of(codec));
        type->SetUINT32(MF_MT_AVG_BITRATE, 6000000);
        type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, 1280, 720);
        MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, 30, 1);
        ok = SUCCEEDED(transform->SetOutputType(out, type.Get(), 0));
    } catch (const std::exception &) {
    }
    activate->ShutdownObject();
    return ok;
}

} // namespace

std::vector<std::string> MfEncoder::codecs(std::uint64_t gpu)
{
    std::vector<std::string> result;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        for (const char *codec : {"h264", "hevc", "av1"}) {
            const auto found = encoders_of(gpu, codec);
            if (!found.empty() && accepts(gpu, codec, found.front().Get()))
                result.emplace_back(codec);
        }
        MFShutdown();
    }
    if (com)
        CoUninitialize();
    return result;
}

MfEncoder::MfEncoder(engine::D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket,
                     std::string name)
    : ReadbackEncoder(context, settings, std::move(onPacket)), m_name(std::move(name)), m_gpu(settings.gpu)
{
    if (is_10bit(settings.color) && settings.codec == "h264")
        throw std::runtime_error("10-bit and HDR outputs need HEVC or AV1.");
    start();
}

MfEncoder::~MfEncoder()
{
    stop();
}

void MfEncoder::open()
{
    m_com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    throw_if_failed(MFStartup(MF_VERSION, MFSTARTUP_LITE), "MFStartup");
    m_mf = true;
    const auto activates = encoders_of(m_gpu, m_settings.codec);
    if (activates.empty())
        throw std::runtime_error("This graphics card has no hardware encoder for the codec.");
    throw_if_failed(activates.front()->ActivateObject(IID_PPV_ARGS(&m_transform)), "the encoder (ActivateObject)");

    ComPtr<IMFAttributes> attributes;
    throw_if_failed(m_transform->GetAttributes(&attributes), "the encoder's attributes");
    UINT32 async = 0;
    if (FAILED(attributes->GetUINT32(MF_TRANSFORM_ASYNC, &async)) || !async)
        throw std::runtime_error("The card's encoder is not an asynchronous transform.");
    throw_if_failed(attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE), "unlock the encoder");
    attributes->SetUINT32(MF_LOW_LATENCY, TRUE);

    create_device(m_gpu, m_device, m_context11, m_manager);
    throw_if_failed(m_transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, ULONG_PTR(m_manager.Get())),
                    "the encoder's Direct3D device");

    DWORD in = 0, out = 0;
    if (m_transform->GetStreamIDs(1, &in, 1, &out) == S_OK) {
        m_inputStream = in;
        m_outputStream = out;
    }
    if (SUCCEEDED(m_transform.As(&m_codec)))
        configure();
    setOutputType();

    const bool tenBit = is_10bit(m_settings.color);
    ComPtr<IMFMediaType> input;
    throw_if_failed(MFCreateMediaType(&input), "MFCreateMediaType");
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, tenBit ? MFVideoFormat_P010 : MFVideoFormat_NV12);
    input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(input.Get(), MF_MT_FRAME_SIZE, m_settings.width, m_settings.height);
    MFSetAttributeRatio(input.Get(), MF_MT_FRAME_RATE, m_settings.fpsNum, m_settings.fpsDen);
    MFSetAttributeRatio(input.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    throw_if_failed(m_transform->SetInputType(m_inputStream, input.Get(), 0),
                    "the card's encoder refused the picture format (SetInputType)");

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = m_settings.width;
    desc.Height = m_settings.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    for (auto &texture : m_textures)
        throw_if_failed(m_device->CreateTexture2D(&desc, nullptr, &texture), "CreateTexture2D (encoder input)");

    MFT_OUTPUT_STREAM_INFO streamInfo{};
    throw_if_failed(m_transform->GetOutputStreamInfo(m_outputStream, &streamInfo), "GetOutputStreamInfo");
    m_providesSamples = (streamInfo.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES
                                               | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    m_outputBytes = std::max<DWORD>(streamInfo.cbSize, m_settings.width * m_settings.height * 2);

    throw_if_failed(m_transform.As(&m_events), "the encoder's events");
    throw_if_failed(m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0), "begin streaming");
    throw_if_failed(m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0), "start of stream");

    m_info.type = MediaType::Video;
    m_info.codec = m_settings.codec == "hevc" || m_settings.codec == "av1" ? m_settings.codec : "h264";
    m_info.width = m_settings.width;
    m_info.height = m_settings.height;
    m_info.fpsNum = m_settings.fpsNum;
    m_info.fpsDen = m_settings.fpsDen;
    m_info.timeBaseNum = int(m_settings.fpsDen);
    m_info.timeBaseDen = int(m_settings.fpsNum);
    m_info.bitrate = m_settings.rateControl == "cqp" ? 0 : std::int64_t(m_settings.bitrateKbps) * 1000;
    m_info.color = m_settings.color;

    /* The muxers need the stream headers before the first frame: encode one
     * black picture now and take them from it (the transform may not have
     * them in its type). */
    const int pitch = int(m_settings.width) * (tenBit ? 2 : 1);
    const std::vector<std::uint8_t> black(std::size_t(pitch) * m_settings.height * 3 / 2, tenBit ? 0x40 : 0x10);
    std::vector<std::uint8_t> picture = black;
    /* Neutral chroma. */
    if (tenBit) {
        for (std::size_t i = std::size_t(pitch) * m_settings.height; i + 1 < picture.size(); i += 2) {
            picture[i] = 0;
            picture[i + 1] = 0x80;
        }
    } else {
        std::fill(picture.begin() + std::ptrdiff_t(pitch) * m_settings.height, picture.end(), std::uint8_t(128));
    }
    Frame warm;
    warm.planes = {picture.data(), picture.data() + std::size_t(pitch) * m_settings.height, pitch};
    warm.pts = -1;
    m_warming = true;
    submit(warm);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!m_warmed && std::chrono::steady_clock::now() < deadline) {
        pump(false);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    m_warming = false;
    if (!m_warmed || m_info.extradata.empty())
        throw std::runtime_error("The card's encoder gave no picture to start with.");
    requestKeyframe();
}

void MfEncoder::setOutputType()
{
    const bool tenBit = is_10bit(m_settings.color);
    ComPtr<IMFMediaType> type;
    throw_if_failed(MFCreateMediaType(&type), "MFCreateMediaType");
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, subtype_of(m_settings.codec));
    type->SetUINT32(MF_MT_AVG_BITRATE, m_settings.bitrateKbps * 1000u);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, m_settings.width, m_settings.height);
    MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, m_settings.fpsNum, m_settings.fpsDen);
    MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (m_settings.codec == "h264")
        type->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    else if (m_settings.codec == "hevc")
        type->SetUINT32(MF_MT_MPEG2_PROFILE, tenBit ? eAVEncH265VProfile_Main_420_10 : eAVEncH265VProfile_Main_420_8);
    const bool hdr = m_settings.color == VideoColor::Pq || m_settings.color == VideoColor::Hlg;
    type->SetUINT32(MF_MT_VIDEO_PRIMARIES, hdr ? MFVideoPrimaries_BT2020 : MFVideoPrimaries_BT709);
    type->SetUINT32(MF_MT_TRANSFER_FUNCTION, m_settings.color == VideoColor::Pq    ? MFVideoTransFunc_2084
                                             : m_settings.color == VideoColor::Hlg ? MFVideoTransFunc_HLG
                                                                                   : MFVideoTransFunc_709);
    type->SetUINT32(MF_MT_YUV_MATRIX, hdr ? MFVideoTransferMatrix_BT2020_10 : MFVideoTransferMatrix_BT709);
    type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    throw_if_failed(m_transform->SetOutputType(m_outputStream, type.Get(), 0),
                    "the card's encoder refused the settings (SetOutputType)");
}

void MfEncoder::configure()
{
    ICodecAPI *codec = m_codec.Get();
    const double fps = double(m_settings.fpsNum) / double(std::max<std::uint32_t>(1, m_settings.fpsDen));
    const std::uint32_t gop = std::uint32_t(std::max(1L, std::lround(m_settings.keyframeSeconds * fps)));
    const std::uint32_t bitrate = m_settings.bitrateKbps * 1000u;
    if (m_settings.rateControl == "cqp") {
        set_value(codec, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality);
        /* Its quality runs 1 to 100, higher better; ours 1 to 51, lower. */
        set_value(codec, CODECAPI_AVEncCommonQuality,
                  std::uint32_t(std::clamp(100 - int(m_settings.cq) * 100 / 51, 1, 100)));
    } else if (m_settings.rateControl == "vbr") {
        set_value(codec, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_PeakConstrainedVBR);
        set_value(codec, CODECAPI_AVEncCommonMeanBitRate, bitrate);
        set_value(codec, CODECAPI_AVEncCommonMaxBitRate, bitrate + bitrate / 2);
        set_value(codec, CODECAPI_AVEncCommonBufferSize, bitrate + bitrate / 2);
    } else {
        set_value(codec, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
        set_value(codec, CODECAPI_AVEncCommonMeanBitRate, bitrate);
        set_value(codec, CODECAPI_AVEncCommonBufferSize, bitrate);
    }
    set_value(codec, CODECAPI_AVEncMPVGOPSize, gop);
    set_value(codec, CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    set_value(codec, CODECAPI_AVEncCommonQualityVsSpeed,
              std::uint32_t((std::clamp(m_settings.preset, 1, 7) - 1) * 100 / 6));
    set_flag(codec, CODECAPI_AVLowLatencyMode, true);
}

void MfEncoder::encode(const Frame &frame)
{
    pump(true);
    submit(frame);
    /* Its packet, when it comes at once; else with the next picture. */
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
    const int asked = m_wanted;
    while (m_wanted == asked && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        pump(false);
    }
}

void MfEncoder::submit(const Frame &frame)
{
    if (m_wanted <= 0)
        pump(true);
    ID3D11Texture2D *texture = m_textures[std::size_t(m_texture)].Get();
    m_texture = (m_texture + 1) % kTextures;
    /* A planar texture takes both planes at once, chroma after luma. */
    const std::size_t pitch = std::size_t(frame.planes.pitch);
    if (frame.planes.uv == frame.planes.y + pitch * m_settings.height) {
        m_context11->UpdateSubresource(texture, 0, nullptr, frame.planes.y, UINT(pitch), 0);
    } else {
        static thread_local std::vector<std::uint8_t> joined;
        joined.resize(pitch * m_settings.height * 3 / 2);
        std::copy_n(frame.planes.y, pitch * m_settings.height, joined.data());
        std::copy_n(frame.planes.uv, pitch * (m_settings.height / 2), joined.data() + pitch * m_settings.height);
        m_context11->UpdateSubresource(texture, 0, nullptr, joined.data(), UINT(pitch), 0);
    }

    ComPtr<IMFMediaBuffer> buffer;
    throw_if_failed(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), texture, 0, FALSE, &buffer),
                    "MFCreateDXGISurfaceBuffer");
    ComPtr<IMF2DBuffer> flat;
    DWORD length = 0;
    if (SUCCEEDED(buffer.As(&flat)) && SUCCEEDED(flat->GetContiguousLength(&length)))
        buffer->SetCurrentLength(length);
    ComPtr<IMFSample> sample;
    throw_if_failed(MFCreateSample(&sample), "MFCreateSample");
    sample->AddBuffer(buffer.Get());
    const double second = 1e7 * double(m_settings.fpsDen) / double(m_settings.fpsNum);
    sample->SetSampleTime(std::llround(double(frame.pts + 1) * second)); /* the warm-up is at 0 */
    sample->SetSampleDuration(std::llround(second));
    if (frame.keyframe && m_codec)
        set_value(m_codec.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
    throw_if_failed(m_transform->ProcessInput(m_inputStream, sample.Get(), 0), "ProcessInput");
    --m_wanted;
}

void MfEncoder::pump(bool untilInput)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
        ComPtr<IMFMediaEvent> event;
        const HRESULT hr = m_events->GetEvent(MF_EVENT_FLAG_NO_WAIT, &event);
        if (hr == MF_E_NO_EVENTS_AVAILABLE) {
            if (!untilInput || m_wanted > 0)
                return;
            if (std::chrono::steady_clock::now() > deadline)
                throw std::runtime_error("The card's encoder stopped taking pictures.");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        throw_if_failed(hr, "the encoder's event");
        MediaEventType type = MEUnknown;
        throw_if_failed(event->GetType(&type), "the encoder's event type");
        if (type == METransformNeedInput)
            ++m_wanted;
        else if (type == METransformHaveOutput)
            takeOutput();
    }
}

void MfEncoder::takeOutput()
{
    MFT_OUTPUT_DATA_BUFFER output{};
    output.dwStreamID = m_outputStream;
    ComPtr<IMFSample> own;
    if (!m_providesSamples) {
        ComPtr<IMFMediaBuffer> buffer;
        throw_if_failed(MFCreateMemoryBuffer(m_outputBytes, &buffer), "MFCreateMemoryBuffer");
        throw_if_failed(MFCreateSample(&own), "MFCreateSample");
        own->AddBuffer(buffer.Get());
        output.pSample = own.Get();
    }
    DWORD status = 0;
    const HRESULT hr = m_transform->ProcessOutput(0, 1, &output, &status);
    if (output.pEvents)
        output.pEvents->Release();
    ComPtr<IMFSample> sample;
    if (m_providesSamples)
        sample.Attach(output.pSample);
    else
        sample = own;
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        setOutputType();
        return;
    }
    throw_if_failed(hr, "ProcessOutput");
    if (!sample)
        return;

    ComPtr<IMFMediaBuffer> buffer;
    throw_if_failed(sample->ConvertToContiguousBuffer(&buffer), "the encoder's packet");
    BYTE *bytes = nullptr;
    DWORD length = 0;
    throw_if_failed(buffer->Lock(&bytes, nullptr, &length), "Lock (packet)");
    auto packet = std::make_shared<EncodedPacket>();
    packet->type = MediaType::Video;
    packet->data.assign(bytes, bytes + length);
    buffer->Unlock();

    LONGLONG time = 0;
    sample->GetSampleTime(&time);
    const double second = 1e7 * double(m_settings.fpsDen) / double(m_settings.fpsNum);
    packet->pts = std::llround(double(time) / second) - 1;
    packet->dts = packet->pts;
    packet->duration = 1;
    UINT32 clean = 0;
    packet->keyframe = SUCCEEDED(sample->GetUINT32(MFSampleExtension_CleanPoint, &clean)) && clean;

    if (m_info.extradata.empty()) {
        ComPtr<IMFMediaType> type;
        UINT32 size = 0;
        if (SUCCEEDED(m_transform->GetOutputCurrentType(m_outputStream, &type))
            && SUCCEEDED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size)) && size > 0) {
            m_info.extradata.resize(size);
            type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, m_info.extradata.data(), size, nullptr);
        } else {
            m_info.extradata = headers_of(packet->data, m_info.codec);
        }
    }
    if (m_warming) {
        m_warmed = true;
        return;
    }
    if (packet->pts < 0)
        return;
    /* A keyframe carries the headers, for those who join at it. */
    if (packet->keyframe && m_info.codec != "av1" && headers_of(packet->data, m_info.codec).empty())
        packet->data.insert(packet->data.begin(), m_info.extradata.begin(), m_info.extradata.end());
    deliver(std::move(packet));
}

void MfEncoder::close()
{
    if (m_transform) {
        m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        m_transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        ComPtr<IMFShutdown> shutdown;
        if (SUCCEEDED(m_transform.As(&shutdown)))
            shutdown->Shutdown();
    }
    m_codec.Reset();
    m_events.Reset();
    m_transform.Reset();
    m_manager.Reset();
    for (auto &texture : m_textures)
        texture.Reset();
    m_context11.Reset();
    m_device.Reset();
    if (m_mf)
        MFShutdown();
    if (m_com)
        CoUninitialize();
    m_mf = m_com = false;
}

} // namespace flux::broadcaster::media
