#pragma once

/* A virtual set, ray traced by Flux Render (packages/flux-render) on the
 * engine's own device. Its camera presets change with an eased move; a still
 * shot converges and then costs nothing.
 *
 * The set itself is on the GPU once, however many sources show it: each has
 * only its own camera, at its own point of its own move, and the pictures that
 * camera needs. Those are let go of when it has not been shown for a while.
 *
 * Presenters and the wall screen are scenes of the collection (a camera with
 * its chroma key, say): each is a 16:9 picture standing at a place of the set.
 * The compositor draws those scenes first and hands them over (setInputs). */

#include "camera-play.h"
#include "source.h"

#include "flux-render/renderer.h"
#include "flux-render/sets.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <vector>

namespace flux::broadcaster::engine {

class VirtualSetSource final : public Source {
public:
    /* Loads the set on a worker thread. Throws std::runtime_error when the
     * card cannot ray trace or there is no such set. */
    VirtualSetSource(D3D12Context &context, const SourceSettings &settings);
    ~VirtualSetSource() override;

    SourceKind kind() const override { return SourceKind::VirtualSet; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    SourceHealth health() const override;
    bool loading() const override;
    void prepare() override;
    void setInUse(bool inUse) override;

    /* Any thread: the camera preset (moved to) and, for each place of the
     * set, the settings "<place>" (a scene), "<place>Size" (percent) and
     * "<place>X", "<place>Y" (metres), "<place>Brightness" (percent) and
     * "<place>Warmth" (-100..100); and for the presenters "lightWrap",
     * "contactShadow" and "colorMatch" (percent). Its cameras' own settings
     * are camera-play.h's; clock: where the chosen one is in its move. */
    void configure(const SourceSettings &settings, const render::CameraClock &clock = {});

    /* Any thread, for every set: DLSS Ray Reconstruction where it runs (the
     * app's setting; flux-render's Settings::rayReconstruction). */
    static void setRayReconstruction(bool on);
    /* Likewise: DLSS or FSR (Settings::upscaler). */
    static void setUpscaling(render::Upscaler upscaler, render::UpscaleQuality quality);

    /* Engine thread, once a frame: draws one of the cameras that no source
     * shows yet, until each is ready to be opened without a wait. */
    static void warmViews(SourceFrameContext &frame);

    /* Any thread: the scenes shown in the set, in the order of setInputs. */
    std::vector<SceneId> inputScenes() const;

    /* A scene's picture for this frame: straight alpha, canvas units. */
    struct Input {
        SceneId scene = 0;
        RGHandle texture; /* invalid: nothing to show */
        RGTextureDesc desc;
    };
    /* Engine thread, before addToGraph. */
    void setInputs(std::vector<Input> inputs) { m_inputs = std::move(inputs); }

private:
    /* A set on the GPU, for all the sources that show it. */
    struct LoadedSet;
    struct LoadedSets;
    static std::shared_ptr<LoadedSet> loadSet(ID3D12Device *device, const std::string &id);
    /* This source's camera on it: a renderer and its pictures. */
    struct View {
        explicit View(ID3D12Device *device) : renderer(device) {}
        render::Renderer renderer;
        ComPtr<ID3D12Resource> output;
        bool attached = false; /* to the set */
        bool readable = false; /* the output is a shader resource */
        /* What the output shows, set when the pass really runs. */
        render::Camera drawn;
        bool drawnCards = false;
        std::string camera; /* it was drawn ahead at this one's place */
        int warmed = 0;     /* frames drawn ahead */
        bool warm = false;  /* nothing it draws with is still made */
        LoadedSet *lent = nullptr; /* counted there as a source's */
    };
    static std::shared_ptr<View> openView(ID3D12Device *device, const std::shared_ptr<LoadedSet> &set,
                                          const std::string &camera);
    static std::shared_ptr<View> makeView(ID3D12Device *device, LoadedSet &set);
    void open();
    void giveBack(std::shared_ptr<View> view);

    const render::CameraPreset &preset(const std::string &camera) const;
    void setStatus(std::string status, bool failed);

    const render::SetInfo *m_set = nullptr;
    ComPtr<ID3D12Device> m_device;
    std::shared_ptr<LoadedSet> m_loaded;
    bool m_announced = false; /* the status says it is there */
    std::string m_means; /* what its status says of them (render thread) */
    /* With m_viewMutex held: the view, or the one a worker is opening. The
     * frame's passes hold the view themselves. */
    mutable std::mutex m_viewMutex;
    std::shared_ptr<View> m_view;
    std::future<std::shared_ptr<View>> m_opening;
    std::chrono::steady_clock::time_point m_lastDrawn;

    struct Placement {
        SceneId scene = 0;
        float size = 1.0f, x = 0.0f, y = 0.0f;
        float brightness = 1.0f, warmth = 0.0f;
    };

    mutable std::mutex m_mutex; /* camera wanted, places, status */
    std::string m_wanted;
    render::CameraAdjust m_adjust;
    render::CameraClock m_clock;
    std::vector<Placement> m_places; /* one for each place of the set */
    /* How the presenters are tied to the set, 0..1. */
    float m_lightWrap = 0.35f, m_contactShadow = 0.6f, m_colorMatch = 0.5f;
    std::string m_status = "Loading the set";
    bool m_failed = false;

    std::string m_current;
    render::Camera m_from, m_camera;
    double m_moveStart = -1.0;
    std::vector<Input> m_inputs;
};

/* The folder with the sets' models and textures. */
std::wstring virtual_set_assets();

} // namespace flux::broadcaster::engine
