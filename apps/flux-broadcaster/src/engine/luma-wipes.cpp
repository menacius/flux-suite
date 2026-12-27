#include "luma-wipes.h"

#include "wipe-patterns.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace flux::broadcaster::engine {

namespace {

using Microsoft::WRL::ComPtr;

/* An 8-bit grey PNG from memory, as grey bytes. */
bool decode(const EmbeddedLumaWipe &file, LumaWipeImage &out)
{
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE *>(file.data), DWORD(file.size))) &&
            SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                       &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat8bppGray, WICBitmapDitherTypeNone,
                                            nullptr, 0.0, WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(converter->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
            out.luma.resize(std::size_t(w) * h);
            if (SUCCEEDED(converter->CopyPixels(nullptr, w, UINT(out.luma.size()), out.luma.data()))) {
                out.width = w;
                out.height = h;
                ok = true;
            }
        }
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return ok;
}

} // namespace

float LumaWipeImage::sample(float u, float v) const
{
    if (luma.empty())
        return 0.0f;
    /* Texel centres at (i + 0.5) / size, as a linear sampler. */
    const float x = std::clamp(u * float(width) - 0.5f, 0.0f, float(width - 1));
    const float y = std::clamp(v * float(height) - 0.5f, 0.0f, float(height - 1));
    const std::uint32_t x0 = std::uint32_t(x), y0 = std::uint32_t(y);
    const std::uint32_t x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const auto at = [this](std::uint32_t px, std::uint32_t py) { return float(luma[std::size_t(py) * width + px]); };
    const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
    const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
    return (top + (bottom - top) * fy) / 255.0f;
}

const LumaWipeImage *luma_wipe_image(int pattern)
{
    const char *name = wipe_pattern_image(pattern);
    if (!name)
        return nullptr;
    static std::mutex mutex;
    static std::map<int, std::unique_ptr<LumaWipeImage>> images; /* null: could not be read */
    std::lock_guard lock(mutex);
    if (const auto found = images.find(pattern); found != images.end())
        return found->second.get();
    std::unique_ptr<LumaWipeImage> image;
    for (std::size_t i = 0; i < kEmbeddedLumaWipeCount; ++i)
        if (std::strcmp(kEmbeddedLumaWipes[i].name, name) == 0) {
            image = std::make_unique<LumaWipeImage>();
            if (!decode(kEmbeddedLumaWipes[i], *image))
                image.reset();
            break;
        }
    return (images[pattern] = std::move(image)).get();
}

} // namespace flux::broadcaster::engine
