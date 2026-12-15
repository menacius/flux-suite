#include "image-source.h"

#include <wincodec.h>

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

} // namespace

ImageSource::ImageSource(const std::string &path) : m_path(path)
{
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(widen(path).c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr,
                                     0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0 || width > 16384 ||
        height > 16384) {
        m_status = "Could not read the image";
    } else {
        m_pixels.resize(std::size_t(width) * height * 4);
        if (FAILED(converter->CopyPixels(nullptr, width * 4, UINT(m_pixels.size()), m_pixels.data()))) {
            m_pixels.clear();
            m_status = "Could not decode the image";
        } else {
            setSize(width, height);
            m_status = std::to_string(width) + "×" + std::to_string(height);
        }
    }
    converter.Reset();
    frame.Reset();
    decoder.Reset();
    factory.Reset();
    if (com)
        CoUninitialize();
}

bool ImageSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    const std::uint32_t w = width(), h = height();
    if (w == 0)
        return false;

    D3D12_RESOURCE_STATES current = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (!m_uploaded) {
        ID3D12Device *device = frame.context.device();
        m_texture = create_texture_2d(device, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D12_RESOURCE_FLAG_NONE,
                                      D3D12_RESOURCE_STATE_COPY_DEST, L"Flux Broadcaster image");
        D3D12_RESOURCE_DESC desc = m_texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
        UINT rows = 0;
        UINT64 rowSize = 0, total = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, &rows, &rowSize, &total);
        auto upload = frame.context.allocateUpload(total);
        for (UINT row = 0; row < rows; ++row)
            std::memcpy(static_cast<std::uint8_t *>(upload.cpu) + std::size_t(row) * layout.Footprint.RowPitch,
                        m_pixels.data() + std::size_t(row) * w * 4, std::size_t(w) * 4);

        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = m_texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = upload.buffer;
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = layout;
        src.PlacedFootprint.Offset += upload.offset;
        frame.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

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
