#pragma once

/* Sources drawn by the GPU each frame: colour bars and a solid colour. */

#include "source.h"

namespace flux::broadcaster::engine {

class TestPatternSource final : public Source {
public:
    TestPatternSource(std::uint32_t width, std::uint32_t height);
    SourceKind kind() const override { return SourceKind::TestPattern; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
};

class ColorSource final : public Source {
public:
    /* color: "#rrggbb" or "#aarrggbb". */
    ColorSource(const std::string &color, std::uint32_t width, std::uint32_t height);
    SourceKind kind() const override { return SourceKind::Color; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;

private:
    std::array<float, 4> m_color{0, 0, 0, 1};
    std::string m_name;
};

} // namespace flux::broadcaster::engine
