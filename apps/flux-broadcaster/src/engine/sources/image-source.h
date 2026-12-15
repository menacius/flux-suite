#pragma once

/* A still image (PNG, JPEG, BMP, TIFF, GIF, WebP, ...) decoded by WIC and
 * uploaded to the GPU once. */

#include "source.h"

#include <mutex>
#include <vector>

namespace flux::broadcaster::engine {

class ImageSource final : public Source {
public:
    /* Decodes on construction; status() reports a failure. */
    explicit ImageSource(const std::string &path);

    SourceKind kind() const override { return SourceKind::Image; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;

private:
    std::string m_path;
    std::string m_status;
    std::vector<std::uint8_t> m_pixels; /* BGRA, straight alpha; freed after upload */
    ComPtr<ID3D12Resource> m_texture;
    bool m_uploaded = false;
};

} // namespace flux::broadcaster::engine
