#include "frame-source.h"

using namespace flux::broadcaster::engine;

namespace flux::vision {

bool FrameSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::erase_if(m_old, [&](const auto &old) { return old.first <= frame.context.completedFrameValue(); });
    if (!has())
        return false;
    const VideoFrame &from = *m_frame;
    const bool planes = from.format == DXGI_FORMAT_NV12 || from.format == DXGI_FORMAT_P010;
    ID3D12Device *device = frame.context.device();
    bool fresh = false;
    if (m_texture) {
        const D3D12_RESOURCE_DESC now = m_texture->GetDesc();
        if (now.Width != from.width || now.Height != from.height || now.Format != from.format) {
            m_old.emplace_back(frame.frameFenceValue, std::move(m_texture));
            m_texture.Reset();
        }
    }
    if (!m_texture) {
        m_texture = create_texture_2d(device, from.width, from.height, from.format, D3D12_RESOURCE_FLAG_NONE,
                                      D3D12_RESOURCE_STATE_COPY_DEST, L"Vision frame");
        fresh = true;
    }
    if (fresh || m_shown != from.serial) {
        m_shown = from.serial;
        const UINT count = planes ? 2 : 1;
        const D3D12_RESOURCE_DESC desc = m_texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2];
        UINT rows[2];
        UINT64 rowBytes[2], total = 0;
        device->GetCopyableFootprints(&desc, 0, count, 0, layouts, rows, rowBytes, &total);
        const auto staging = frame.context.allocateUpload(total);
        const std::uint8_t *source = from.data.data();
        for (UINT plane = 0; plane < count; ++plane)
            for (UINT row = 0; row < rows[plane]; ++row, source += rowBytes[plane])
                std::memcpy(static_cast<std::uint8_t *>(staging.cpu) + layouts[plane].Offset +
                                std::size_t(row) * layouts[plane].Footprint.RowPitch,
                            source, std::size_t(rowBytes[plane]));
        if (!fresh) {
            const auto barrier = transition_barrier(m_texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                    D3D12_RESOURCE_STATE_COPY_DEST);
            frame.list->ResourceBarrier(1, &barrier);
        }
        for (UINT plane = 0; plane < count; ++plane) {
            D3D12_TEXTURE_COPY_LOCATION to{m_texture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            to.SubresourceIndex = plane;
            D3D12_TEXTURE_COPY_LOCATION at{staging.buffer, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            at.PlacedFootprint = layouts[plane];
            at.PlacedFootprint.Offset += staging.offset;
            frame.list->CopyTextureRegion(&to, 0, 0, 0, &at, nullptr);
        }
        const auto barrier = transition_barrier(m_texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        frame.list->ResourceBarrier(1, &barrier);
    }
    picture.texture = frame.graph.importTexture(m_texture.Get(), {from.width, from.height, from.format},
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Frame");
    picture.layout = planes               ? PixelLayout::Nv12
                     : from.opaque        ? PixelLayout::Rgbx
                     : from.premultiplied ? PixelLayout::RgbaPremultiplied
                                          : PixelLayout::Rgba;
    picture.format = from.format;
    picture.width = from.width;
    picture.height = from.height;
    picture.yuv = from.yuv;
    setSize(from.width, from.height);
    return true;
}

} // namespace flux::vision
