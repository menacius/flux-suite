#pragma once

/* H.264 on the processor (x264, libx264-164.dll), from frames read back from
 * the GPU: 8-bit SDR, one packet for each picture (no B-frames), as the
 * hardware encoders here. */

#include "readback-encoder.h"

namespace flux::broadcaster::media {

class X264Encoder final : public ReadbackEncoder {
public:
    X264Encoder(engine::D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket);
    ~X264Encoder() override;

    std::string name() const override { return "x264"; }

private:
    void open() override;
    void encode(const Frame &frame) override;
    void close() override;

    void *m_encoder = nullptr; /* x264_t */
};

} // namespace flux::broadcaster::media
