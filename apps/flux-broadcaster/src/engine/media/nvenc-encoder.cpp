#include "nvenc-encoder.h"

#include "media-clock.h"

#include <ffnvcodec/nvEncodeAPI.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace flux::broadcaster::media {

struct NvencEncoder::Api {
    NV_ENCODE_API_FUNCTION_LIST fn{};
};

struct NvencEncoder::Slot {
    ComPtr<ID3D12Resource> input;
    NV_ENC_REGISTERED_PTR inputRegistered = nullptr;
    ComPtr<ID3D12Resource> bitstream;
    NV_ENC_REGISTERED_PTR outputRegistered = nullptr;
    NV_ENC_INPUT_PTR outputMapped = nullptr;
    /* Direct3D 11: the shared texture's other side, and what NVENC reads. */
    ComPtr<ID3D11Texture2D> shared, copy;
    NV_ENC_OUTPUT_PTR buffer = nullptr;
    /* NVENC keeps pointers to these between encode and unlock. */
    NV_ENC_INPUT_RESOURCE_D3D12 inputResource{};
    NV_ENC_OUTPUT_RESOURCE_D3D12 outputResource{};
    std::atomic<bool> busy{false};
};

namespace {

using CreateInstance = NVENCSTATUS(NVENCAPI *)(NV_ENCODE_API_FUNCTION_LIST *);
using GetMaxVersion = NVENCSTATUS(NVENCAPI *)(uint32_t *);

const char *status_text(NVENCSTATUS status)
{
    switch (status) {
    case NV_ENC_SUCCESS: return "success";
    case NV_ENC_ERR_NO_ENCODE_DEVICE: return "no encode device";
    case NV_ENC_ERR_UNSUPPORTED_DEVICE: return "unsupported device";
    case NV_ENC_ERR_INVALID_ENCODERDEVICE: return "invalid encoder device";
    case NV_ENC_ERR_INVALID_DEVICE: return "invalid device";
    case NV_ENC_ERR_DEVICE_NOT_EXIST: return "device does not exist";
    case NV_ENC_ERR_INVALID_PTR: return "invalid pointer";
    case NV_ENC_ERR_INVALID_EVENT: return "invalid event";
    case NV_ENC_ERR_INVALID_PARAM: return "invalid parameter";
    case NV_ENC_ERR_INVALID_CALL: return "invalid call";
    case NV_ENC_ERR_OUT_OF_MEMORY: return "out of memory";
    case NV_ENC_ERR_ENCODER_NOT_INITIALIZED: return "encoder not initialized";
    case NV_ENC_ERR_UNSUPPORTED_PARAM: return "unsupported parameter";
    case NV_ENC_ERR_LOCK_BUSY: return "lock busy";
    case NV_ENC_ERR_NOT_ENOUGH_BUFFER: return "not enough buffer";
    case NV_ENC_ERR_INVALID_VERSION: return "invalid version (driver too old)";
    case NV_ENC_ERR_MAP_FAILED: return "map failed";
    case NV_ENC_ERR_NEED_MORE_INPUT: return "need more input";
    case NV_ENC_ERR_ENCODER_BUSY: return "encoder busy (too many sessions?)";
    case NV_ENC_ERR_GENERIC: return "generic error";
    default: return "error";
    }
}

void check(NVENCSTATUS status, const char *what)
{
    if (status != NV_ENC_SUCCESS) {
        char text[256];
        std::snprintf(text, sizeof(text), "NVENC %s failed: %s (%d)", what, status_text(status), int(status));
        throw std::runtime_error(text);
    }
}

HMODULE load_library(std::string *reason)
{
    HMODULE module = LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module && reason)
        *reason = "NVENC is not installed (needs an NVIDIA GPU and driver).";
    return module;
}

bool driver_supports_api(HMODULE module, std::string *reason)
{
    auto getMax = reinterpret_cast<GetMaxVersion>(GetProcAddress(module, "NvEncodeAPIGetMaxSupportedVersion"));
    std::uint32_t max = 0;
    if (!getMax || getMax(&max) != NV_ENC_SUCCESS)
        return false;
    const std::uint32_t needed = (NVENCAPI_MAJOR_VERSION << 4) | NVENCAPI_MINOR_VERSION;
    if (max < needed) {
        if (reason)
            *reason = "The NVIDIA driver is too old for NVENC API 13 (update the driver).";
        return false;
    }
    return true;
}

GUID codec_guid(const std::string &codec)
{
    if (codec == "hevc")
        return NV_ENC_CODEC_HEVC_GUID;
    if (codec == "av1")
        return NV_ENC_CODEC_AV1_GUID;
    return NV_ENC_CODEC_H264_GUID;
}

GUID preset_guid(int preset)
{
    switch (std::clamp(preset, 1, 7)) {
    case 1: return NV_ENC_PRESET_P1_GUID;
    case 2: return NV_ENC_PRESET_P2_GUID;
    case 3: return NV_ENC_PRESET_P3_GUID;
    case 4: return NV_ENC_PRESET_P4_GUID;
    case 5: return NV_ENC_PRESET_P5_GUID;
    case 6: return NV_ENC_PRESET_P6_GUID;
    default: return NV_ENC_PRESET_P7_GUID;
    }
}

struct ColorTags {
    NV_ENC_VUI_COLOR_PRIMARIES primaries;
    NV_ENC_VUI_TRANSFER_CHARACTERISTIC transfer;
    NV_ENC_VUI_MATRIX_COEFFS matrix;
};

/* What the luma/chroma shaders write, always limited range. */
ColorTags color_tags(VideoColor color)
{
    switch (color) {
    case VideoColor::Pq:
        return {NV_ENC_VUI_COLOR_PRIMARIES_BT2020, NV_ENC_VUI_TRANSFER_CHARACTERISTIC_SMPTE2084,
                NV_ENC_VUI_MATRIX_COEFFS_BT2020_NCL};
    case VideoColor::Hlg:
        return {NV_ENC_VUI_COLOR_PRIMARIES_BT2020, NV_ENC_VUI_TRANSFER_CHARACTERISTIC_ARIB_STD_B67,
                NV_ENC_VUI_MATRIX_COEFFS_BT2020_NCL};
    default:
        return {NV_ENC_VUI_COLOR_PRIMARIES_BT709, NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709,
                NV_ENC_VUI_MATRIX_COEFFS_BT709};
    }
}

template <typename Vui> void set_vui(Vui &vui, VideoColor color)
{
    const ColorTags tags = color_tags(color);
    vui.videoSignalTypePresentFlag = 1;
    vui.videoFormat = NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED;
    vui.videoFullRangeFlag = 0;
    vui.colourDescriptionPresentFlag = 1;
    vui.colourPrimaries = tags.primaries;
    vui.transferCharacteristics = tags.transfer;
    vui.colourMatrix = tags.matrix;
}

/* A D3D11 device on the adapter with this LUID. */
void create_device(std::uint64_t gpu, ComPtr<ID3D11Device> &device, ComPtr<ID3D11DeviceContext> &context)
{
    LUID luid;
    luid.LowPart = DWORD(gpu & 0xffffffffu);
    luid.HighPart = LONG(gpu >> 32);
    ComPtr<IDXGIFactory4> factory;
    engine::throw_if_failed(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    ComPtr<IDXGIAdapter1> adapter;
    engine::throw_if_failed(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)), "EnumAdapterByLuid");
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    engine::throw_if_failed(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 2,
                                              D3D11_SDK_VERSION, &device, nullptr, &context),
                            "D3D11CreateDevice (encoder)");
}

} // namespace

std::vector<std::string> NvencEncoder::codecs(std::uint64_t gpu)
{
    std::vector<std::string> result;
    HMODULE module = load_library(nullptr);
    if (!module)
        return result;
    try {
        auto create = reinterpret_cast<CreateInstance>(GetProcAddress(module, "NvEncodeAPICreateInstance"));
        NV_ENCODE_API_FUNCTION_LIST fn{};
        fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        if (create && driver_supports_api(module, nullptr) && create(&fn) == NV_ENC_SUCCESS) {
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> context;
            create_device(gpu, device, context);
            NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open{};
            open.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
            open.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
            open.device = device.Get();
            open.apiVersion = NVENCAPI_VERSION;
            void *session = nullptr;
            const NVENCSTATUS opened = fn.nvEncOpenEncodeSessionEx(&open, &session);
            if (opened == NV_ENC_SUCCESS) {
                std::uint32_t count = 0;
                if (fn.nvEncGetEncodeGUIDCount(session, &count) == NV_ENC_SUCCESS && count > 0) {
                    std::vector<GUID> guids(count);
                    const NVENCSTATUS listed = fn.nvEncGetEncodeGUIDs(session, guids.data(), count, &count);
                    if (listed == NV_ENC_SUCCESS)
                        for (const char *codec : {"h264", "hevc", "av1"}) {
                            const GUID wanted = codec_guid(codec);
                            for (std::uint32_t i = 0; i < count && i < guids.size(); ++i)
                                if (IsEqualGUID(guids[i], wanted)) {
                                    result.emplace_back(codec);
                                    break;
                                }
                        }
                }
            }
            if (session)
                fn.nvEncDestroyEncoder(session);
        }
    } catch (const std::exception &) {
        result.clear();
    }
    FreeLibrary(module);
    return result;
}

bool NvencEncoder::available(std::string *reason)
{
    HMODULE module = load_library(reason);
    if (!module)
        return false;
    const bool ok = driver_supports_api(module, reason);
    FreeLibrary(module);
    return ok;
}

NvencEncoder::NvencEncoder(D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket)
    : m_context(context), m_settings(settings), m_onPacket(std::move(onPacket)), m_api(std::make_unique<Api>())
{
    std::string reason;
    HMODULE module = load_library(&reason);
    if (!module)
        throw std::runtime_error(reason);
    m_library = module;
    if (!driver_supports_api(module, &reason))
        throw std::runtime_error(reason.empty() ? "NVENC is not usable with this driver." : reason);

    auto create = reinterpret_cast<CreateInstance>(GetProcAddress(module, "NvEncodeAPICreateInstance"));
    if (!create)
        throw std::runtime_error("nvEncodeAPI64.dll has no NvEncodeAPICreateInstance");
    m_api->fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
    check(create(&m_api->fn), "NvEncodeAPICreateInstance");
    auto &fn = m_api->fn;

    const bool tenBit = is_10bit(settings.color);
    if (tenBit && settings.codec != "hevc" && settings.codec != "av1")
        throw std::runtime_error("10-bit and HDR outputs need HEVC or AV1.");
    const NV_ENC_BUFFER_FORMAT bufferFormat = tenBit ? NV_ENC_BUFFER_FORMAT_YUV420_10BIT : NV_ENC_BUFFER_FORMAT_NV12;
    const NV_ENC_BIT_DEPTH bitDepth = tenBit ? NV_ENC_BIT_DEPTH_10 : NV_ENC_BIT_DEPTH_8;
    m_bufferFormat = bufferFormat;

    try {
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open{};
        open.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        open.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
        open.device = context.device();
        if (settings.gpu != 0) {
            m_readback = std::make_unique<FrameReadback>(context, settings.width, settings.height, tenBit, kSlots);
            create_device(settings.gpu, m_device11, m_context11);
            open.device = m_device11.Get();
        } else if (settings.codec == "av1") {
            m_d3d11 = std::make_unique<engine::D3D11Bridge>(context);
            m_device11 = m_d3d11->device();
            m_context11 = m_d3d11->context();
            open.device = m_device11.Get();
        }
        open.apiVersion = NVENCAPI_VERSION;
        check(fn.nvEncOpenEncodeSessionEx(&open, &m_session), "open session");

        const GUID codec = codec_guid(settings.codec);
        const GUID preset = preset_guid(settings.preset);
        const NV_ENC_TUNING_INFO tuning = NV_ENC_TUNING_INFO_HIGH_QUALITY;

        NV_ENC_PRESET_CONFIG presetConfig{};
        presetConfig.version = NV_ENC_PRESET_CONFIG_VER;
        presetConfig.presetCfg.version = NV_ENC_CONFIG_VER;
        check(fn.nvEncGetEncodePresetConfigEx(m_session, codec, preset, tuning, &presetConfig), "preset config");

        NV_ENC_CONFIG config = presetConfig.presetCfg;
        config.version = NV_ENC_CONFIG_VER;
        const std::uint32_t fps = std::max<std::uint32_t>(1, settings.fpsNum / std::max<std::uint32_t>(1, settings.fpsDen));
        const std::uint32_t gop = std::max<std::uint32_t>(1, std::uint32_t(std::lround(settings.keyframeSeconds * fps)));
        config.gopLength = gop;
        /* No B-frames: packets come out in presentation order, one per
         * picture, which keeps latency and muxing simple. */
        config.frameIntervalP = 1;

        NV_ENC_RC_PARAMS &rc = config.rcParams;
        const std::uint32_t bitrate = settings.bitrateKbps * 1000u;
        if (settings.rateControl == "cqp") {
            rc.rateControlMode = NV_ENC_PARAMS_RC_VBR;
            rc.averageBitRate = 0;
            rc.maxBitRate = 0;
            rc.targetQuality = std::uint8_t(std::clamp<std::uint32_t>(settings.cq, 1, 51));
        } else if (settings.rateControl == "vbr") {
            rc.rateControlMode = NV_ENC_PARAMS_RC_VBR;
            rc.averageBitRate = bitrate;
            rc.maxBitRate = bitrate + bitrate / 2;
            rc.vbvBufferSize = rc.maxBitRate;
        } else {
            rc.rateControlMode = NV_ENC_PARAMS_RC_CBR;
            rc.averageBitRate = bitrate;
            rc.maxBitRate = bitrate;
            rc.vbvBufferSize = bitrate; /* one second */
            rc.vbvInitialDelay = bitrate;
        }
        rc.multiPass = NV_ENC_TWO_PASS_QUARTER_RESOLUTION;
        /* One packet per picture: the slowest presets turn on lookahead,
         * which holds pictures back ("need more input"). */
        rc.enableLookahead = 0;
        rc.lookaheadDepth = 0;

        if (settings.codec == "hevc") {
            auto &hevc = config.encodeCodecConfig.hevcConfig;
            hevc.idrPeriod = gop;
            hevc.repeatSPSPPS = 1;
            hevc.inputBitDepth = bitDepth;
            hevc.outputBitDepth = bitDepth;
            if (tenBit)
                config.profileGUID = NV_ENC_HEVC_PROFILE_MAIN10_GUID;
            set_vui(hevc.hevcVUIParameters, settings.color);
        } else if (settings.codec == "av1") {
            auto &av1 = config.encodeCodecConfig.av1Config;
            av1.idrPeriod = gop;
            av1.repeatSeqHdr = 1;
            av1.chromaFormatIDC = 1;
            av1.inputBitDepth = bitDepth;
            av1.outputBitDepth = bitDepth;
            const ColorTags tags = color_tags(settings.color);
            av1.colorPrimaries = tags.primaries;
            av1.transferCharacteristics = tags.transfer;
            av1.matrixCoefficients = tags.matrix;
            av1.colorRange = 0;
        } else {
            auto &h264 = config.encodeCodecConfig.h264Config;
            h264.idrPeriod = gop;
            h264.repeatSPSPPS = 1;
            set_vui(h264.h264VUIParameters, settings.color);
        }

        NV_ENC_INITIALIZE_PARAMS init{};
        init.version = NV_ENC_INITIALIZE_PARAMS_VER;
        init.encodeGUID = codec;
        init.presetGUID = preset;
        init.encodeWidth = settings.width;
        init.encodeHeight = settings.height;
        init.darWidth = settings.width;
        init.darHeight = settings.height;
        init.frameRateNum = settings.fpsNum;
        init.frameRateDen = settings.fpsDen;
        init.enablePTD = 1;
        init.encodeConfig = &config;
        init.maxEncodeWidth = settings.width;
        init.maxEncodeHeight = settings.height;
        init.tuningInfo = tuning;
        if (!m_device11) /* D3D12 only */
            init.bufferFormat = bufferFormat;
        check(fn.nvEncInitializeEncoder(m_session, &init), "initialize");

        /* Codec configuration for the containers. */
        std::vector<std::uint8_t> header(1024);
        std::uint32_t headerSize = 0;
        NV_ENC_SEQUENCE_PARAM_PAYLOAD payload{};
        payload.version = NV_ENC_SEQUENCE_PARAM_PAYLOAD_VER;
        payload.inBufferSize = std::uint32_t(header.size());
        payload.spsppsBuffer = header.data();
        payload.outSPSPPSPayloadSize = &headerSize;
        check(fn.nvEncGetSequenceParams(m_session, &payload), "sequence parameters");
        header.resize(headerSize);

        m_info.type = MediaType::Video;
        m_info.codec = settings.codec == "hevc" || settings.codec == "av1" ? settings.codec : "h264";
        m_info.width = settings.width;
        m_info.height = settings.height;
        m_info.fpsNum = settings.fpsNum;
        m_info.fpsDen = settings.fpsDen;
        m_info.timeBaseNum = int(settings.fpsDen);
        m_info.timeBaseDen = int(settings.fpsNum);
        m_info.bitrate = settings.rateControl == "cqp" ? 0 : std::int64_t(bitrate);
        m_info.extradata = std::move(header);
        m_info.color = settings.color;

        /* Inputs: NV12 or P010 textures the render thread draws into. Outputs:
         * readback buffers large enough for any picture. */
        ID3D12Device *device = context.device();
        const std::uint64_t bitstreamSize = std::uint64_t(settings.width) * settings.height * 2 + 1024 * 1024;
        for (int i = 0; i < kSlots; ++i) {
            auto slot = std::make_unique<Slot>();
            if (m_device11) {
                const DXGI_FORMAT format = tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
                if (m_readback) {
                    slot->input = m_readback->texture(i);
                } else {
                    const auto texture = m_d3d11->createSharedTexture(settings.width, settings.height, format,
                                                                      L"Flux Broadcaster encoder input (shared)");
                    slot->input = texture.d3d12;
                    slot->shared = texture.d3d11;
                }
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width = settings.width;
                desc.Height = settings.height;
                desc.MipLevels = 1;
                desc.ArraySize = 1;
                desc.Format = format;
                desc.SampleDesc.Count = 1;
                desc.BindFlags = D3D11_BIND_RENDER_TARGET;
                engine::throw_if_failed(m_device11->CreateTexture2D(&desc, nullptr, &slot->copy),
                                        "CreateTexture2D (encoder input)");
                NV_ENC_REGISTER_RESOURCE reg{};
                reg.version = NV_ENC_REGISTER_RESOURCE_VER;
                reg.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
                reg.width = settings.width;
                reg.height = settings.height;
                reg.resourceToRegister = slot->copy.Get();
                reg.bufferFormat = bufferFormat;
                reg.bufferUsage = NV_ENC_INPUT_IMAGE;
                check(fn.nvEncRegisterResource(m_session, &reg), "register input");
                slot->inputRegistered = reg.registeredResource;
                NV_ENC_CREATE_BITSTREAM_BUFFER create11{};
                create11.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
                const NVENCSTATUS made = fn.nvEncCreateBitstreamBuffer(m_session, &create11);
                slot->buffer = create11.bitstreamBuffer;
                m_slots[i] = std::move(slot); /* destroySession() frees it */
                check(made, "create bitstream buffer");
                continue;
            }
            slot->input = engine::create_texture_2d(device, settings.width, settings.height,
                                                    tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12,
                                                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                                    D3D12_RESOURCE_STATE_COMMON, L"Flux Broadcaster encoder input");

            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width = bitstreamSize;
            buffer.Height = 1;
            buffer.DepthOrArraySize = 1;
            buffer.MipLevels = 1;
            buffer.SampleDesc.Count = 1;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            engine::throw_if_failed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                    IID_PPV_ARGS(&slot->bitstream)),
                                    "CreateCommittedResource (bitstream)");

            NV_ENC_REGISTER_RESOURCE reg{};
            reg.version = NV_ENC_REGISTER_RESOURCE_VER;
            reg.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
            reg.width = settings.width;
            reg.height = settings.height;
            reg.resourceToRegister = slot->input.Get();
            reg.bufferFormat = bufferFormat;
            reg.bufferUsage = NV_ENC_INPUT_IMAGE;
            check(fn.nvEncRegisterResource(m_session, &reg), "register input");
            slot->inputRegistered = reg.registeredResource;

            NV_ENC_REGISTER_RESOURCE out{};
            out.version = NV_ENC_REGISTER_RESOURCE_VER;
            out.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
            out.width = std::uint32_t(bitstreamSize);
            out.height = 1;
            out.resourceToRegister = slot->bitstream.Get();
            out.bufferFormat = NV_ENC_BUFFER_FORMAT_U8;
            out.bufferUsage = NV_ENC_OUTPUT_BITSTREAM;
            check(fn.nvEncRegisterResource(m_session, &out), "register bitstream");
            slot->outputRegistered = out.registeredResource;

            NV_ENC_MAP_INPUT_RESOURCE map{};
            map.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
            map.registeredResource = slot->outputRegistered;
            check(fn.nvEncMapInputResource(m_session, &map), "map bitstream");
            slot->outputMapped = map.mappedResource;
            m_slots[i] = std::move(slot);
        }

        engine::throw_if_failed(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_outputFence)),
                                "CreateFence (encoder)");
        m_outputEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        warmUp();
    } catch (...) {
        destroySession();
        throw;
    }

    m_thread = std::thread([this] { run(); });
}

NvencEncoder::~NvencEncoder()
{
    {
        std::lock_guard lock(m_mutex);
        m_stopping = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    destroySession();
}

void NvencEncoder::destroySession()
{
    auto &fn = m_api->fn;
    if (m_session) {
        /* End of stream: flushes nothing (no B-frames) but is required. */
        NV_ENC_PIC_PARAMS eos{};
        eos.version = NV_ENC_PIC_PARAMS_VER;
        eos.encodePicFlags = NV_ENC_PIC_FLAG_EOS;
        fn.nvEncEncodePicture(m_session, &eos);
        for (auto &slot : m_slots) {
            if (!slot)
                continue;
            if (slot->outputMapped)
                fn.nvEncUnmapInputResource(m_session, slot->outputMapped);
            if (slot->outputRegistered)
                fn.nvEncUnregisterResource(m_session, slot->outputRegistered);
            if (slot->inputRegistered)
                fn.nvEncUnregisterResource(m_session, slot->inputRegistered);
            if (slot->buffer)
                fn.nvEncDestroyBitstreamBuffer(m_session, slot->buffer);
        }
        fn.nvEncDestroyEncoder(m_session);
        m_session = nullptr;
    }
    /* The engine may still be writing an input texture; wait for the last
     * frame it handed over before the textures go. The engine stops calling
     * the sink before destroying it. */
    if (m_lastFence && m_lastFence->GetCompletedValue() < m_lastFenceValue && m_outputEvent) {
        m_lastFence->SetEventOnCompletion(m_lastFenceValue, m_outputEvent);
        WaitForSingleObject(m_outputEvent, 2000);
    }
    for (auto &slot : m_slots)
        slot.reset();
    m_context11.Reset();
    m_device11.Reset();
    m_d3d11.reset();
    m_readback.reset();
    if (m_outputEvent) {
        CloseHandle(m_outputEvent);
        m_outputEvent = nullptr;
    }
    if (m_library) {
        FreeLibrary(static_cast<HMODULE>(m_library));
        m_library = nullptr;
    }
}

void NvencEncoder::warmUp()
{
    /* The driver finishes setting up on the first picture, which can take
     * hundreds of milliseconds; meanwhile the engine would find no free
     * slot and skip frames. Encode one throwaway picture now, and make the
     * first real one a keyframe. */
    ComPtr<ID3D12Fence> ready;
    engine::throw_if_failed(m_context.device()->CreateFence(1, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&ready)),
                            "CreateFence (warm-up)");
    encode({0, ready.Get(), 1, 0, 0}, false);
    m_forceKeyframe = true;
}

VideoEncoderStats NvencEncoder::stats() const
{
    std::lock_guard lock(m_statsMutex);
    return m_stats;
}

ID3D12Resource *NvencEncoder::beginFrame(double time)
{
    /* A frame that failed before endFrame() gives its slot back. */
    if (m_recordingSlot >= 0) {
        m_slots[m_recordingSlot]->busy = false;
        m_recordingSlot = -1;
    }
    if (!m_started) {
        m_started = true;
        m_startTime = time;
    }
    /* Ticks are on the canvas cadence; the timestamp counts frames since the
     * first one, so a skipped tick leaves a gap instead of shifting time. */
    const double frames = (time - m_startTime) * double(m_settings.fpsNum) / double(m_settings.fpsDen);
    const std::int64_t pts = std::llround(frames);
    if (pts <= m_lastPts)
        return nullptr;

    for (int i = 0; i < kSlots; ++i) {
        bool expected = false;
        if (m_slots[i]->busy.compare_exchange_strong(expected, true)) {
            m_recordingSlot = i;
            m_recordingPts = pts;
            m_recordingTime = time;
            m_lastPts = pts;
            return m_slots[i]->input.Get();
        }
    }
    std::lock_guard lock(m_statsMutex);
    ++m_stats.skipped;
    return nullptr;
}

void NvencEncoder::endFrame(ID3D12Fence *fence, std::uint64_t value)
{
    if (m_recordingSlot < 0)
        return;
    if (!fence) { /* the engine did not draw the frame */
        m_slots[m_recordingSlot]->busy = false;
        m_recordingSlot = -1;
        return;
    }
    m_lastFence = fence;
    m_lastFenceValue = value;
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back({m_recordingSlot, fence, value, m_recordingPts, m_recordingTime});
    }
    m_recordingSlot = -1;
    m_wake.notify_one();
}

void NvencEncoder::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster NVENC");
    /* The last picture, its slot still taken. */
    Pending previous;
    const double frameSeconds = double(m_settings.fpsDen) / double(m_settings.fpsNum);
    /* Longer pauses than this (the computer slept) stay gaps. */
    const std::int64_t longest = std::int64_t(10.0 / frameSeconds);
    for (;;) {
        Pending pending;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_queue.empty())
                return; /* stopping */
            pending = m_queue.front();
            m_queue.pop_front();
        }
        const std::int64_t gap = previous.slot < 0 ? 0 : pending.pts - previous.pts - 1;
        if (gap > 0) {
            {
                std::lock_guard lock(m_statsMutex);
                m_stats.repeated += std::uint64_t(gap);
            }
            for (std::int64_t i = 1; i <= std::min(gap, longest); ++i) {
                Pending again = previous;
                again.pts += i;
                again.time += double(i) * frameSeconds;
                try {
                    encode(again);
                } catch (const std::exception &e) {
                    std::fprintf(stderr, "[encoder] %s\n", e.what());
                    break;
                }
            }
        }
        try {
            encode(pending);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "[encoder] %s\n", e.what());
        }
        if (previous.slot >= 0)
            m_slots[previous.slot]->busy = false;
        previous = pending;
    }
}

void NvencEncoder::encode(const Pending &pending, bool deliver)
{
    auto &fn = m_api->fn;
    Slot &slot = *m_slots[pending.slot];
    const std::int64_t start = qpc_now();

    if (m_readback) {
        const FrameReadback::Planes planes = m_readback->read(pending.slot, pending.fence, pending.fenceValue);
        /* A planar texture takes both planes at once, chroma after luma. */
        m_context11->UpdateSubresource(slot.copy.Get(), 0, nullptr, planes.y, UINT(planes.pitch), 0);
        m_context11->Flush();
    } else if (m_d3d11) {
        ID3D11DeviceContext4 *context = m_d3d11->context();
        /* The warm-up picture's fence is its own, and complete. */
        if (pending.fence == m_context.frameFence())
            context->Wait(m_d3d11->engineFrameFence(), pending.fenceValue);
        context->CopyResource(slot.copy.Get(), slot.shared.Get());
        context->Flush();
    }

    NV_ENC_MAP_INPUT_RESOURCE map{};
    map.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    map.registeredResource = slot.inputRegistered;
    check(fn.nvEncMapInputResource(m_session, &map), "map input");

    slot.inputResource = {};
    slot.inputResource.version = NV_ENC_INPUT_RESOURCE_D3D12_VER;
    slot.inputResource.pInputBuffer = map.mappedResource;
    slot.inputResource.inputFencePoint.version = NV_ENC_FENCE_POINT_D3D12_VER;
    slot.inputResource.inputFencePoint.pFence = pending.fence;
    slot.inputResource.inputFencePoint.waitValue = pending.fenceValue;
    slot.inputResource.inputFencePoint.bWait = 1;

    const bool dx11 = m_device11 != nullptr;
    const std::uint64_t signal = dx11 ? 0 : ++m_outputFenceValue;
    slot.outputResource = {};
    slot.outputResource.version = NV_ENC_OUTPUT_RESOURCE_D3D12_VER;
    slot.outputResource.pOutputBuffer = slot.outputMapped;
    slot.outputResource.outputFencePoint.version = NV_ENC_FENCE_POINT_D3D12_VER;
    slot.outputResource.outputFencePoint.pFence = m_outputFence.Get();
    slot.outputResource.outputFencePoint.signalValue = signal;
    slot.outputResource.outputFencePoint.bSignal = 1;

    NV_ENC_PIC_PARAMS pic{};
    pic.version = NV_ENC_PIC_PARAMS_VER;
    pic.inputWidth = m_settings.width;
    pic.inputHeight = m_settings.height;
    pic.inputPitch = m_settings.width;
    pic.inputBuffer = dx11 ? map.mappedResource : static_cast<void *>(&slot.inputResource);
    pic.outputBitstream = dx11 ? slot.buffer : static_cast<void *>(&slot.outputResource);
    pic.bufferFmt = NV_ENC_BUFFER_FORMAT(m_bufferFormat);
    pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
    pic.inputTimeStamp = std::uint64_t(pending.pts);
    if (m_forceKeyframe.exchange(false))
        pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;

    const NVENCSTATUS status = fn.nvEncEncodePicture(m_session, &pic);
    if (status != NV_ENC_SUCCESS) {
        fn.nvEncUnmapInputResource(m_session, map.mappedResource);
        check(status, "encode picture");
    }

    if (m_outputFence->GetCompletedValue() < signal) {
        m_outputFence->SetEventOnCompletion(signal, m_outputEvent);
        WaitForSingleObject(m_outputEvent, 2000);
    }

    NV_ENC_LOCK_BITSTREAM lockParams{};
    lockParams.version = NV_ENC_LOCK_BITSTREAM_VER;
    lockParams.outputBitstream = pic.outputBitstream;
    lockParams.doNotWait = 0;
    const NVENCSTATUS lockStatus = fn.nvEncLockBitstream(m_session, &lockParams);
    if (lockStatus != NV_ENC_SUCCESS) {
        fn.nvEncUnmapInputResource(m_session, map.mappedResource);
        check(lockStatus, "lock bitstream");
    }

    auto packet = std::make_shared<EncodedPacket>();
    packet->type = MediaType::Video;
    const auto *bytes = static_cast<const std::uint8_t *>(lockParams.bitstreamBufferPtr);
    packet->data.assign(bytes, bytes + lockParams.bitstreamSizeInBytes);
    packet->pts = std::int64_t(lockParams.outputTimeStamp);
    packet->dts = packet->pts;
    packet->duration = 1;
    packet->keyframe = lockParams.pictureType == NV_ENC_PIC_TYPE_IDR || lockParams.pictureType == NV_ENC_PIC_TYPE_I;
    packet->time = pending.time;

    fn.nvEncUnlockBitstream(m_session, pic.outputBitstream);
    fn.nvEncUnmapInputResource(m_session, map.mappedResource);

    if (!deliver)
        return;
    const double ms = double(qpc_now() - start) * 1000.0 / double(qpc_frequency());
    {
        std::lock_guard lock(m_statsMutex);
        ++m_stats.encoded;
        m_stats.bytes += std::int64_t(packet->data.size());
        m_stats.encodeMs = m_stats.encoded == 1 ? ms : m_stats.encodeMs * 0.95 + ms * 0.05;
    }
    if (m_onPacket && !packet->data.empty())
        m_onPacket(packet);
}

} // namespace flux::broadcaster::media
