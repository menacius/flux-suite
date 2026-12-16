#pragma once

/* A source of pictures: display or window capture, camera, image, generator.
 *
 * Sources are shared between scenes. Capture runs on the source's own
 * thread or callbacks; the engine thread calls addToGraph() once per frame to
 * get the source's current picture into the frame's render graph. */

#include "../compositor-pipelines.h"
#include "../render-graph.h"
#include "../scene.h"

#include <atomic>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

enum class SourceKind { TestPattern, Color, Display, Window, Camera, Image, Title };

const char *source_kind_id(SourceKind kind);   /* stable, for saved files */
bool source_kind_from_id(const std::string &id, SourceKind &kind);

/* How the compositor must sample the picture. */
enum class PixelLayout {
    Rgba, /* straight alpha */
    RgbaPremultiplied,
    Rgbx, /* alpha ignored */
    Nv12, /* two planes of one texture, BT.709 limited */
    ScRgb, /* linear FP16, Rec.709 primaries (HDR capture); alpha ignored */
};

struct SourcePicture {
    RGHandle texture;
    PixelLayout layout = PixelLayout::Rgba;
    DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM; /* SRV format, single-plane */
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /* ScRgb: multiplier to canvas units (1.0 = SDR white), and the brightest
     * the source shows, in canvas units (tone mapping into SDR). */
    float scale = 1.0f;
    float peak = 1.0f;
};

struct SourceFrameContext {
    D3D12Context &context;
    ID3D12GraphicsCommandList *list;
    RenderGraph &graph;
    const CompositorPipelines &pipelines;
    /* The frame fence value this frame will signal when complete. */
    std::uint64_t frameFenceValue;
    double timeSeconds;
    /* Fences to signal on the queue once the frame is submitted, with the
     * value; the GPU sets them when the frame's work is done. */
    std::vector<std::pair<ComPtr<ID3D12Fence>, std::uint64_t>> afterSubmit = {};
};

/* Settings are plain strings so they round-trip through the saved scene
 * collection unchanged. */
using SourceSettings = std::map<std::string, std::string>;

class Source {
public:
    virtual ~Source() = default;

    virtual SourceKind kind() const = 0;

    /* Engine thread. Returns false when there is nothing to show yet. */
    virtual bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) = 0;

    /* Any thread: a short human-readable state ("1920×1080 · 60 fps",
     * "Waiting for the camera"). */
    virtual std::string status() const = 0;

    /* Any thread: extra delay before the source's pictures show, seconds,
     * to line it up with other sources. Only live sources use it. */
    virtual void setSyncOffset(double /*seconds*/) {}

    /* Size of the picture, 0×0 until known. */
    std::uint32_t width() const { return m_width.load(); }
    std::uint32_t height() const { return m_height.load(); }

protected:
    void setSize(std::uint32_t width, std::uint32_t height)
    {
        m_width.store(width);
        m_height.store(height);
    }

private:
    std::atomic<std::uint32_t> m_width{0};
    std::atomic<std::uint32_t> m_height{0};
};

} // namespace flux::broadcaster::engine
