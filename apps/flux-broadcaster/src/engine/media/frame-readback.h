#pragma once

/* Textures the render thread draws frames into, and their pictures back in
 * memory for an encoder that cannot read them where they are (the processor,
 * or another GPU). The copies run on a copy queue of their own, so neither
 * the engine's queue nor the interface's waits for them. */

#include "../d3d12/d3d12-context.h"

#include <cstdint>
#include <vector>

namespace flux::broadcaster::media {

class FrameReadback {
public:
    /* A picture in memory: NV12 or P010, both planes of `pitch` bytes a row. */
    struct Planes {
        const std::uint8_t *y = nullptr;
        const std::uint8_t *uv = nullptr;
        int pitch = 0;
    };

    FrameReadback(engine::D3D12Context &context, std::uint32_t width, std::uint32_t height, bool tenBit, int slots);
    ~FrameReadback();
    FrameReadback(const FrameReadback &) = delete;
    FrameReadback &operator=(const FrameReadback &) = delete;

    ID3D12Resource *texture(int slot) const { return m_slots[std::size_t(slot)].texture.Get(); }
    /* Copies the slot's texture once `fence` reaches value, and waits for it.
     * The planes stay valid until the slot's next read. One thread. */
    Planes read(int slot, ID3D12Fence *fence, std::uint64_t value);

private:
    struct Slot {
        engine::ComPtr<ID3D12Resource> texture, buffer;
        engine::ComPtr<ID3D12CommandAllocator> allocator;
        engine::ComPtr<ID3D12GraphicsCommandList> list;
        std::uint8_t *mapped = nullptr;
    };

    engine::ComPtr<ID3D12CommandQueue> m_queue;
    engine::ComPtr<ID3D12Fence> m_fence;
    std::uint64_t m_value = 0;
    HANDLE m_event = nullptr;
    std::vector<Slot> m_slots;
    std::uint64_t m_uvOffset = 0;
    int m_pitch = 0;
};

} // namespace flux::broadcaster::media
