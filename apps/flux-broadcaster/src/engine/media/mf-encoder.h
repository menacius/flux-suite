#pragma once

/* A graphics card's encoder through Windows (a Media Foundation hardware
 * transform): AMD's and Intel's, and NVIDIA's too, on any GPU of the
 * computer. Frames are read back from the rendering GPU and handed to the
 * card as Direct3D 11 textures of its own. No B-frames, one packet for each
 * picture. */

#include "readback-encoder.h"

#include <array>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct IMFTransform;
struct IMFMediaEventGenerator;
struct IMFDXGIDeviceManager;
struct ICodecAPI;

namespace flux::broadcaster::media {

class MfEncoder final : public ReadbackEncoder {
public:
    MfEncoder(engine::D3D12Context &context, const VideoEncoderSettings &settings, PacketCallback onPacket,
              std::string name);
    ~MfEncoder() override;

    std::string name() const override { return m_name; }

    /* The codecs (h264, hevc, av1) the GPU with this LUID has a hardware
     * encoder for. */
    static std::vector<std::string> codecs(std::uint64_t gpu);

private:
    void open() override;
    void encode(const Frame &frame) override;
    void close() override;

    void setOutputType();
    void configure();
    /* Takes what the transform has to say; waits for it to ask for a
     * picture when `untilInput`. */
    void pump(bool untilInput);
    void takeOutput();
    void submit(const Frame &frame);

    std::string m_name;
    std::uint64_t m_gpu = 0;
    bool m_com = false, m_mf = false;

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context11;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> m_manager;
    Microsoft::WRL::ComPtr<IMFTransform> m_transform;
    Microsoft::WRL::ComPtr<IMFMediaEventGenerator> m_events;
    Microsoft::WRL::ComPtr<ICodecAPI> m_codec;
    static constexpr int kTextures = 8;
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, kTextures> m_textures;
    int m_texture = 0;
    unsigned long m_inputStream = 0, m_outputStream = 0;
    bool m_providesSamples = false;
    unsigned long m_outputBytes = 0;
    int m_wanted = 0; /* pictures the transform has asked for */
    /* The warm-up picture's packet is not delivered. */
    bool m_warming = false;
    bool m_warmed = false;
};

} // namespace flux::broadcaster::media
