#pragma once

/* A still image (PNG, JPEG, BMP, TIFF, GIF, WebP, ...) decoded by WIC and
 * uploaded to the GPU once. */

#include "source.h"

#include <mutex>
#include <vector>

namespace flux::broadcaster::engine {

/* Decodes an image file to BGRA with straight alpha. Any thread. */
bool decode_image_file(const std::string &path, std::vector<std::uint8_t> &pixels, std::uint32_t &width,
                       std::uint32_t &height, std::string &error);
/* A texture of those pixels, copied on the frame's list (it starts in the
 * copy-destination state). Engine thread. */
ComPtr<ID3D12Resource> upload_bgra_image(SourceFrameContext &frame, const std::uint8_t *pixels, std::uint32_t width,
                                         std::uint32_t height);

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
