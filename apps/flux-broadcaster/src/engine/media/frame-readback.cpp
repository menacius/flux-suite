#include "frame-readback.h"

#include <stdexcept>

namespace flux::broadcaster::media {

using engine::throw_if_failed;

FrameReadback::FrameReadback(engine::D3D12Context &context, std::uint32_t width, std::uint32_t height, bool tenBit,
                             int slots)
{
    ID3D12Device *device = context.device();
    D3D12_COMMAND_QUEUE_DESC queue{};
    queue.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    throw_if_failed(device->CreateCommandQueue(&queue, IID_PPV_ARGS(&m_queue)), "CreateCommandQueue (readback)");
    m_queue->SetName(L"Flux Broadcaster encoder readback");
    throw_if_failed(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)), "CreateFence (readback)");

    m_slots.resize(std::size_t(slots));
    for (Slot &slot : m_slots) {
        slot.texture = engine::create_texture_2d(device, width, height, tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12,
                                                 D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON,
                                                 L"Flux Broadcaster encoder input");
        const D3D12_RESOURCE_DESC desc = slot.texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT planes[2]{};
        UINT64 size = 0;
        device->GetCopyableFootprints(&desc, 0, 2, 0, planes, nullptr, nullptr, &size);
        /* Luma and chroma rows are as long: one pitch for both. */
        if (planes[0].Footprint.RowPitch != planes[1].Footprint.RowPitch)
            throw std::runtime_error("The picture's planes have different row lengths.");
        m_pitch = int(planes[0].Footprint.RowPitch);
        m_uvOffset = planes[1].Offset;

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = size;
        buffer.Height = 1;
        buffer.DepthOrArraySize = 1;
        buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        throw_if_failed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                        IID_PPV_ARGS(&slot.buffer)),
                        "CreateCommittedResource (readback)");
        void *mapped = nullptr;
        throw_if_failed(slot.buffer->Map(0, nullptr, &mapped), "Map (readback)");
        slot.mapped = static_cast<std::uint8_t *>(mapped);

        /* Recorded once: the same copy every time. The texture comes in the
         * common state, from which the copy queue promotes it and to which it
         * decays. */
        throw_if_failed(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&slot.allocator)),
                        "CreateCommandAllocator (readback)");
        throw_if_failed(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, slot.allocator.Get(), nullptr,
                                                  IID_PPV_ARGS(&slot.list)),
                        "CreateCommandList (readback)");
        for (UINT plane = 0; plane < 2; ++plane) {
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.pResource = slot.texture.Get();
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = plane;
            to.pResource = slot.buffer.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint = planes[plane];
            slot.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        throw_if_failed(slot.list->Close(), "Close (readback)");
    }
    m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

FrameReadback::~FrameReadback()
{
    if (m_event)
        CloseHandle(m_event);
}

FrameReadback::Planes FrameReadback::read(int index, ID3D12Fence *fence, std::uint64_t value)
{
    Slot &slot = m_slots[std::size_t(index)];
    throw_if_failed(m_queue->Wait(fence, value), "Wait (readback)");
    ID3D12CommandList *lists[] = {slot.list.Get()};
    m_queue->ExecuteCommandLists(1, lists);
    throw_if_failed(m_queue->Signal(m_fence.Get(), ++m_value), "Signal (readback)");
    if (m_fence->GetCompletedValue() < m_value) {
        throw_if_failed(m_fence->SetEventOnCompletion(m_value, m_event), "SetEventOnCompletion (readback)");
        if (WaitForSingleObject(m_event, 2000) != WAIT_OBJECT_0)
            throw std::runtime_error("The GPU did not hand over a frame for the encoder.");
    }
    return {slot.mapped, slot.mapped + m_uvOffset, m_pitch};
}

} // namespace flux::broadcaster::media
