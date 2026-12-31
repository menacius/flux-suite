#include "generator-sources.h"

#include <cstdio>
#include <cstdlib>

namespace flux::broadcaster::engine {

const char *source_kind_id(SourceKind kind)
{
    switch (kind) {
    case SourceKind::TestPattern: return "test_pattern";
    case SourceKind::Color: return "color";
    case SourceKind::Display: return "display";
    case SourceKind::Window: return "window";
    case SourceKind::Camera: return "camera";
    case SourceKind::Image: return "image";
    case SourceKind::Title: return "title";
    case SourceKind::AudioInput: return "audio_input";
    case SourceKind::AudioOutput: return "audio_output";
    case SourceKind::AudioApplication: return "audio_app";
    case SourceKind::Media: return "media";
    case SourceKind::Ndi: return "ndi";
    case SourceKind::Browser: return "browser";
    case SourceKind::WhipInput: return "whip";
    case SourceKind::Plugin: return "plugin";
    case SourceKind::Scene: return "scene";
    case SourceKind::Slideshow: return "slideshow";
    case SourceKind::VirtualSet: return "virtual_set";
    case SourceKind::GameCapture: return "game_capture";
    }
    return "unknown";
}

bool source_kind_from_id(const std::string &id, SourceKind &kind)
{
    for (SourceKind candidate : {SourceKind::TestPattern, SourceKind::Color, SourceKind::Display,
                                 SourceKind::Window, SourceKind::Camera, SourceKind::Image, SourceKind::Title,
                                 SourceKind::AudioInput, SourceKind::AudioOutput, SourceKind::AudioApplication,
                                 SourceKind::Media, SourceKind::Ndi, SourceKind::Browser, SourceKind::WhipInput, SourceKind::Plugin,
                                 SourceKind::Scene, SourceKind::Slideshow, SourceKind::VirtualSet,
                                 SourceKind::GameCapture}) {
        if (id == source_kind_id(candidate)) {
            kind = candidate;
            return true;
        }
    }
    return false;
}

namespace {

/* Full-target draw: unit quad to NDC with v down. */
DrawConstants full_target(float time, float aspect)
{
    DrawConstants c{};
    c.row0[0] = 2.0f; c.row0[1] = 0.0f; c.row0[2] = -1.0f;
    c.row1[0] = 0.0f; c.row1[1] = -2.0f; c.row1[2] = 1.0f;
    c.uvRect[2] = 1.0f; c.uvRect[3] = 1.0f;
    c.params[0] = 1.0f; c.params[1] = time; c.params[3] = aspect;
    return c;
}

void set_viewport(ID3D12GraphicsCommandList *list, const RGTextureDesc &desc)
{
    D3D12_VIEWPORT viewport{0, 0, float(desc.width), float(desc.height), 0, 1};
    D3D12_RECT scissor{0, 0, LONG(desc.width), LONG(desc.height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
}

} // namespace

TestPatternSource::TestPatternSource(std::uint32_t width, std::uint32_t height)
{
    setSize(width, height);
}

bool TestPatternSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    const RGTextureDesc desc{width(), height(), DXGI_FORMAT_R8G8B8A8_UNORM};
    const RGHandle target = frame.graph.createTexture(desc, "Test pattern");
    const CompositorPipelines &pipelines = frame.pipelines;
    const double time = frame.timeSeconds;
    frame.graph.addPass("Test pattern", [target, &pipelines, time](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        const RGTextureDesc &d = pass.desc(target);
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(target);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        set_viewport(list, d);
        list->SetGraphicsRootSignature(pipelines.rootSignature());
        list->SetPipelineState(pipelines.get(Pipeline::TestPattern));
        const DrawConstants constants = full_target(float(time), float(d.width) / float(d.height));
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(constants) / 4,
                                            &constants, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4, 1, 0, 0);
    }).write(target);

    picture.texture = target;
    picture.layout = PixelLayout::Rgbx;
    picture.format = desc.format;
    picture.width = desc.width;
    picture.height = desc.height;
    return true;
}

std::string TestPatternSource::status() const
{
    return std::to_string(width()) + "×" + std::to_string(height()) + " · generated";
}

ColorSource::ColorSource(const std::string &color, std::uint32_t width, std::uint32_t height) : m_name(color)
{
    setSize(width, height);
    std::string hex = color;
    if (!hex.empty() && hex[0] == '#')
        hex.erase(0, 1);
    const unsigned long value = std::strtoul(hex.c_str(), nullptr, 16);
    const bool hasAlpha = hex.size() == 8;
    m_color[0] = float((value >> 16) & 0xFF) / 255.0f;
    m_color[1] = float((value >> 8) & 0xFF) / 255.0f;
    m_color[2] = float(value & 0xFF) / 255.0f;
    m_color[3] = hasAlpha ? float((value >> 24) & 0xFF) / 255.0f : 1.0f;
}

bool ColorSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    /* A small target is enough: the layer stretches it. */
    const RGTextureDesc desc{16, 16, DXGI_FORMAT_R8G8B8A8_UNORM, m_color};
    const RGHandle target = frame.graph.createTexture(desc, "Colour");
    frame.graph.addPass("Colour", [](PassContext &) {}).write(target, true, m_color);
    picture.texture = target;
    picture.layout = PixelLayout::Rgba;
    picture.format = desc.format;
    picture.width = width();
    picture.height = height();
    return true;
}

std::string ColorSource::status() const
{
    return m_name;
}

} // namespace flux::broadcaster::engine
