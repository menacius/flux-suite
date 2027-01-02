#pragma once

/* A source of pictures: display or window capture, camera, image, generator.
 *
 * Sources are shared between scenes. Capture runs on the source's own
 * thread or callbacks; the engine thread calls addToGraph() once per frame to
 * get the source's current picture into the frame's render graph. */

#include "../compositor-pipelines.h"
#include "../media/audio-input.h"
#include "../render-graph.h"
#include "../scene.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace flux::broadcaster::engine {

enum class SourceKind {
    TestPattern, Color, Display, Window, Camera, Image, Title, AudioInput, AudioOutput,
    AudioApplication, /* what one application plays */
    Media,            /* a media file or network stream (FFmpeg) */
    Ndi,              /* an NDI source */
    Browser,          /* a web page (Edge WebView2) */
    WhipInput,        /* a WebRTC publisher, by WHIP (this program is the server) */
    Plugin,           /* made by a plugin (sdk/include/flux-broadcaster-plugin.h) */
    Scene,            /* another scene, drawn as one picture (the compositor draws it) */
    Slideshow,        /* images shown one after the other */
    VirtualSet,       /* a 3D studio, ray traced by Flux Render */
    GameCapture,      /* a game's frames, by a hook inside it (game-capture-source.h) */
};

/* Sources that only make sound (no picture). */
inline bool is_audio_only(SourceKind kind)
{
    return kind == SourceKind::AudioInput || kind == SourceKind::AudioOutput || kind == SourceKind::AudioApplication;
}

const char *source_kind_id(SourceKind kind);   /* stable, for saved files */
bool source_kind_from_id(const std::string &id, SourceKind &kind);

/* How the compositor must sample the picture. */
enum class PixelLayout {
    Rgba, /* straight alpha */
    RgbaPremultiplied,
    Rgbx, /* alpha ignored */
    Nv12, /* two planes of one texture (NV12, or P010 as `format`), BT.709 limited unless SourcePicture::yuv */
    ScRgb, /* linear FP16, Rec.709 primaries (HDR capture); alpha ignored */
    Linear, /* canvas units with straight alpha (a filtered picture) */
};

/* How the values of an Nv12 picture are read: flags, none of them BT.709 in
 * limited range the right way up. Chosen for a camera that says it wrong. */
enum : std::uint32_t { kYuvFullRange = 1, kYuvBt601 = 2, kYuvFlipped = 4, kYuvBt2020 = 8, kYuvPq = 16, kYuvHlg = 32 };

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
    std::uint32_t yuv = 0; /* Nv12: kYuv flags */
    bool flipped = false;  /* RGB pictures whose first row is the bottom one (OpenGL) */
    /* A filtered picture with what its effects draw outside it (a shadow):
     * larger than the picture by these parts of its size on each side. Only
     * a layer draws it; everything else takes `texture`. */
    RGHandle spread{};
    float spreadX = 0.0f, spreadY = 0.0f;
};

/* Render thread: a source that took long says where the time went, for the
 * log line of a late frame. */
inline thread_local std::string t_slowSourceNote;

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
    /* Run after every pass is added, just before the graph executes: work
     * that waits (for another process's frame) waits once the rest of the
     * frame is built. They may rebind imported textures and change the
     * values in afterSubmit. */
    std::vector<std::function<void()>> beforeExecute = {};
};

/* Settings are plain strings so they round-trip through the saved scene
 * collection unchanged. */
using SourceSettings = std::map<std::string, std::string>;

/* Where a source is as to the program, on any canvas: not in it; coming in
 * with a transition that still runs, before or past its transition point; or
 * in it (also while it leaves). */
enum class OnAir { Off, Entering, PastPoint, On };

/* How well a live source delivers: ok, or something to look at (a rate below
 * what its mode claims, lost pictures), or a fault. The message is short and
 * says what to check. */
enum class HealthLevel { Ok, Warn, Bad };
struct SourceHealth {
    HealthLevel level = HealthLevel::Ok;
    std::string message;
};

/* While the program starts, its window not yet open: sources load and stand
 * ready, but none plays, is heard or counts as on air. Set by the program
 * before the first source is made; clearing it starts them. */
inline std::atomic<bool> g_sourcesHeld{false};
inline bool sources_held() { return g_sourcesHeld.load(std::memory_order_relaxed); }

class Source {
public:
    virtual ~Source() = default;

    virtual SourceKind kind() const = 0;

    /* Engine thread. Returns false when there is nothing to show yet. */
    virtual bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) = 0;

    /* A picture of a scene, for a source that shows scenes inside its own
     * picture (a virtual set's places, a transition between two scenes):
     * straight alpha, canvas units, the canvas's size. */
    struct SceneInput {
        SceneId scene = 0;
        RGHandle texture; /* invalid: nothing to show */
        RGTextureDesc desc;
    };
    /* Any thread: the scenes it shows. The compositor draws them first and
     * hands them over with setInputs, in this order, before addToGraph. */
    virtual std::vector<SceneId> inputScenes() const { return {}; }
    virtual void setInputs(std::vector<SceneInput> /*inputs*/) {}

    /* Any thread: a short human-readable state ("1920×1080 · 60 fps",
     * "Waiting for the camera"). */
    virtual std::string status() const = 0;

    /* Any thread: how the source is delivering, judged over the last few
     * seconds. Sources that cannot tell are always ok. */
    virtual SourceHealth health() const { return {}; }

    /* Any thread: has no picture yet and will have one soon. A scene with
     * such a source is not switched to until it has. */
    virtual bool loading() const { return false; }

    /* Any thread: not yet at its best after being made (still decoding into
     * memory, its graphics still late): the app opens its windows when no
     * source is. */
    virtual bool starting() const { return loading(); }

    /* Any thread: it is about to be shown; what it let go of while it was not
     * may be opened again (loading() until then). */
    virtual void prepare() {}

    /* Any thread: extra delay before the source's pictures show, seconds,
     * to line it up with other sources. Only live sources use it. */
    virtual void setSyncOffset(double /*seconds*/) {}

    /* Engine thread, every frame, before it is drawn: its place in the
     * program at the frame's time. Media files start with it. */
    virtual void setOnAir(OnAir /*state*/, double /*timeSeconds*/) {}
    /* Engine thread, every frame: whether it is in the program, leaving it,
     * or in the preview. */
    virtual void setInUse(bool /*inUse*/) {}

    /* The source's sound, if it has any (a camera's own audio device, a
     * window's application, a title, an audio device); null otherwise. */
    virtual std::shared_ptr<media::AudioInput> audio() const { return nullptr; }

    /* In the program and preview, set by the engine every frame; the mixer
     * reads it for the sound. */
    const std::shared_ptr<media::AudioPresence> &presence() const { return m_presence; }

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
    std::shared_ptr<media::AudioPresence> m_presence = std::make_shared<media::AudioPresence>();
    std::atomic<std::uint32_t> m_width{0};
    std::atomic<std::uint32_t> m_height{0};
};

} // namespace flux::broadcaster::engine
