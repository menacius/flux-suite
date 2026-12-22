#include "image-source.h"

#include <wincodec.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>

namespace flux::broadcaster::engine {

namespace {

std::wstring widen(const std::string &text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size);
    return result;
}

/* OpenEXR (WIC cannot read it): FFmpeg decodes it to linear floats, which
 * become 8 bit sRGB with straight alpha (what is brighter than white is cut). */
bool decode_exr_file(const std::string &path, std::vector<std::uint8_t> &pixels, std::uint32_t &width,
                     std::uint32_t &height, std::string &error)
{
    AVFormatContext *format = nullptr;
    AVCodecContext *codec = nullptr;
    AVFrame *frame = av_frame_alloc();
    AVPacket *packet = av_packet_alloc();
    SwsContext *sws = nullptr;
    AVFrame *planar = nullptr;
    bool ok = false;
    do {
        if (avformat_open_input(&format, path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0) {
            error = "Could not read the image";
            break;
        }
        const int stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        const AVCodec *decoder = stream >= 0 ? avcodec_find_decoder(format->streams[stream]->codecpar->codec_id) : nullptr;
        codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
        if (!codec || avcodec_parameters_to_context(codec, format->streams[stream]->codecpar) < 0 ||
            avcodec_open2(codec, decoder, nullptr) < 0) {
            error = "Could not decode the image";
            break;
        }
        bool got = false;
        while (!got && av_read_frame(format, packet) >= 0) {
            if (packet->stream_index == stream && avcodec_send_packet(codec, packet) >= 0)
                got = avcodec_receive_frame(codec, frame) >= 0;
            av_packet_unref(packet);
        }
        if (!got) {
            avcodec_send_packet(codec, nullptr);
            got = avcodec_receive_frame(codec, frame) >= 0;
        }
        const int w = frame->width, h = frame->height;
        if (!got || w <= 0 || h <= 0 || w > 16384 || h > 16384) {
            error = "Could not decode the image";
            break;
        }
        planar = av_frame_alloc();
        planar->format = AV_PIX_FMT_GBRAPF32LE;
        planar->width = w;
        planar->height = h;
        sws = sws_getContext(w, h, AVPixelFormat(frame->format), w, h, AV_PIX_FMT_GBRAPF32LE, SWS_BILINEAR, nullptr,
                             nullptr, nullptr);
        if (!sws || av_frame_get_buffer(planar, 0) < 0 ||
            sws_scale(sws, frame->data, frame->linesize, 0, h, planar->data, planar->linesize) != h) {
            error = "Could not convert the image";
            break;
        }
        const auto encode = [](float v) {
            v = std::clamp(v, 0.0f, 1.0f);
            return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
        };
        pixels.resize(std::size_t(w) * std::size_t(h) * 4);
        for (int y = 0; y < h; ++y) {
            const float *g = reinterpret_cast<const float *>(planar->data[0] + std::size_t(y) * planar->linesize[0]);
            const float *b = reinterpret_cast<const float *>(planar->data[1] + std::size_t(y) * planar->linesize[1]);
            const float *r = reinterpret_cast<const float *>(planar->data[2] + std::size_t(y) * planar->linesize[2]);
            const float *a = reinterpret_cast<const float *>(planar->data[3] + std::size_t(y) * planar->linesize[3]);
            std::uint8_t *out = pixels.data() + std::size_t(y) * std::size_t(w) * 4;
            for (int x = 0; x < w; ++x) {
                const float alpha = std::clamp(a[x], 0.0f, 1.0f);
                /* EXR colour is premultiplied: straight alpha for the canvas. */
                const float unpremultiply = alpha > 0.0f ? 1.0f / alpha : 0.0f;
                out[x * 4 + 0] = std::uint8_t(std::lround(encode(b[x] * unpremultiply) * 255.0f));
                out[x * 4 + 1] = std::uint8_t(std::lround(encode(g[x] * unpremultiply) * 255.0f));
                out[x * 4 + 2] = std::uint8_t(std::lround(encode(r[x] * unpremultiply) * 255.0f));
                out[x * 4 + 3] = std::uint8_t(std::lround(alpha * 255.0f));
            }
        }
        width = std::uint32_t(w);
        height = std::uint32_t(h);
        ok = true;
    } while (false);
    sws_freeContext(sws);
    av_frame_free(&planar);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
    return ok;
}

bool is_exr(const std::string &path)
{
    return path.size() > 4 && _stricmp(path.c_str() + path.size() - 4, ".exr") == 0;
}

} // namespace

bool decode_image_file(const std::string &path, std::vector<std::uint8_t> &pixels, std::uint32_t &width,
                       std::uint32_t &height, std::string &error)
{
    if (is_exr(path))
        return decode_exr_file(path, pixels, width, height, error);
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(widen(path).c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr,
                                     0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0 || w > 16384 || h > 16384) {
        error = "Could not read the image";
    } else {
        pixels.resize(std::size_t(w) * h * 4);
        if (FAILED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()))) {
            pixels.clear();
            error = "Could not decode the image";
        } else {
            width = w;
            height = h;
            ok = true;
        }
    }
    converter.Reset();
    frame.Reset();
    decoder.Reset();
    factory.Reset();
    if (com)
        CoUninitialize();
    return ok;
}

ComPtr<ID3D12Resource> upload_bgra_image(SourceFrameContext &frame, const std::uint8_t *pixels, std::uint32_t w,
                                         std::uint32_t h)
{
    ID3D12Device *device = frame.context.device();
    ComPtr<ID3D12Resource> texture = create_texture_2d(device, w, h, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                       D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                                                       L"Flux Broadcaster image");
    D3D12_RESOURCE_DESC desc = texture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
    UINT rows = 0;
    UINT64 rowSize = 0, total = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, &rows, &rowSize, &total);
    auto upload = frame.context.allocateUpload(total);
    for (UINT row = 0; row < rows; ++row)
        std::memcpy(static_cast<std::uint8_t *>(upload.cpu) + std::size_t(row) * layout.Footprint.RowPitch,
                    pixels + std::size_t(row) * w * 4, std::size_t(w) * 4);

    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = texture.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = upload.buffer;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = layout;
    src.PlacedFootprint.Offset += upload.offset;
    frame.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    return texture;
}

ImageSource::ImageSource(const std::string &path) : m_path(path)
{
    std::uint32_t width = 0, height = 0;
    if (decode_image_file(path, m_pixels, width, height, m_status)) {
        setSize(width, height);
        m_status = std::to_string(width) + "×" + std::to_string(height);
    }
}

bool ImageSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    const std::uint32_t w = width(), h = height();
    if (w == 0)
        return false;

    D3D12_RESOURCE_STATES current = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (!m_uploaded) {
        m_texture = upload_bgra_image(frame, m_pixels.data(), w, h);
        m_pixels.clear();
        m_pixels.shrink_to_fit();
        m_uploaded = true;
        current = D3D12_RESOURCE_STATE_COPY_DEST;
    }

    picture.texture = frame.graph.importTexture(m_texture.Get(), {w, h, DXGI_FORMAT_B8G8R8A8_UNORM}, current,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Image");
    picture.layout = PixelLayout::Rgba;
    picture.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    picture.width = w;
    picture.height = h;
    return true;
}

std::string ImageSource::status() const
{
    return m_status;
}

} // namespace flux::broadcaster::engine
