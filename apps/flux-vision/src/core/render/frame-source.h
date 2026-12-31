#pragma once

/* A picture made elsewhere (a decoded frame, a graphic) as a source of the
 * compositor: given each time with show(), sent to the GPU when it is another
 * one. */

#include "../media/frame-reader.h"

#include "engine/sources/source.h"

namespace flux::vision {

class FrameSource final : public broadcaster::engine::Source {
public:
    void show(FramePtr frame) { m_frame = std::move(frame); }
    bool has() const { return m_frame && !m_frame->data.empty(); }
    double frameWidth() const { return has() ? m_frame->width : 0; }
    double frameHeight() const { return has() ? m_frame->height : 0; }

    broadcaster::engine::SourceKind kind() const override { return broadcaster::engine::SourceKind::Media; }
    std::string status() const override { return {}; }
    bool addToGraph(broadcaster::engine::SourceFrameContext &frame,
                    broadcaster::engine::SourcePicture &picture) override;

private:
    FramePtr m_frame;
    broadcaster::engine::ComPtr<ID3D12Resource> m_texture;
    /* Textures of another size, until the GPU is done with them. */
    std::vector<std::pair<std::uint64_t, broadcaster::engine::ComPtr<ID3D12Resource>>> m_old;
    std::uint64_t m_shown = 0;
};

} // namespace flux::vision
