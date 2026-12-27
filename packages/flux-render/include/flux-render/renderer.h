#pragma once

/* Flux Render: a real-time ray traced renderer of one Scene on the caller's
 * D3D12 device (needs DXR 1.1).
 *
 * Cards (live pictures) are not part of the traced lighting: the set converges
 * once, and each frame only adds the cards, their shadows and reflections.
 *
 * The caller owns the queue and the command lists. render() records compute
 * work that leaves the picture in output(): linear light, RGBA16F, tone mapped
 * to 0..1. While neither camera nor settings change the picture converges and
 * then only its composite is recorded. So it is while bodies, lights or the
 * values of materials change: their light is gathered anew over the picture
 * there is, and nothing is loaded.
 *
 * record() changes the command list's descriptor heaps, compute root signature
 * and pipeline: a caller with its own binds them again after it. */

#include "flux-render/scene.h"

#include <d3d12.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace flux::render {

/* Draws fewer pixels and makes the full size of several frames. */
enum class Upscaler { None, Dlss, Fsr };
/* The size drawn at: the output's over 1, 1.5, 1.7, 2 and 3. */
enum class UpscaleQuality { Native, Quality, Balanced, Performance, UltraPerformance };

struct Settings {
    /* Accumulated frames after which a still picture is finished. */
    int targetSamples = 256;
    /* Frames of history kept while the camera moves: more of them blur. */
    int movingHistory = 12;
    bool denoise = true;
    /* Leave the noise to the external denoiser where there is one that runs
     * (reconstruction-abi.h; NVIDIA DLSS Ray Reconstruction). It is made
     * beside the drawing; until then, and without one, the own denoiser works. */
    bool rayReconstruction = false;
    /* NVIDIA DLSS (an RTX card and its files) or AMD FSR (any card). It too is
     * made beside the drawing, which stays at full size until then. DLSS where
     * it does not run is FSR. Ray Reconstruction upscales by itself, to the
     * same quality. A still picture ends as sharp as one drawn at full size. */
    Upscaler upscaler = Upscaler::None;
    UpscaleQuality upscaleQuality = UpscaleQuality::Quality;
    bool globalIllumination = true;
    bool reflections = true;
    /* For a host that composites in sRGB-encoded values: encode the output,
     * and leave where no geometry is transparent. */
    bool encodeSrgb = false;
    bool transparentMisses = false;
};

/* A scene on the GPU: its geometry, textures and acceleration structure, and
 * the pictures a frame only passes through. Any number of renderers draw the
 * same one, each from its own camera with its own history; it is loaded once.
 *
 * Renderers of one scene must run on one queue, one after the other. */
class GpuScene {
public:
    ~GpuScene();
    GpuScene(const GpuScene &) = delete;
    GpuScene &operator=(const GpuScene &) = delete;

    /* Records the upload of the scene and the build of its acceleration
     * structure. Call releaseUploads() once that list finished on the GPU.
     * Any thread. Throws std::runtime_error. */
    static std::shared_ptr<GpuScene> build(ID3D12Device *device, ID3D12GraphicsCommandList *list,
                                           const Scene &scene);
    /* The geometry of `from` with the materials, textures, lights and cards of
     * `scene`, which was put together as the one of `from`: its materials are
     * in the same order; its meshes are not looked at. Textures `from` has are
     * not loaded again. As build() otherwise. */
    static std::shared_ptr<GpuScene> restyle(ID3D12Device *device, ID3D12GraphicsCommandList *list,
                                             const GpuScene &from, const Scene &scene);
    /* The textures it has, for Scene::resident. */
    std::set<std::wstring> files() const;
    /* Metres that 0..1 of the uv spans on the materials of this name, across
     * and down, on average; zero when there are none, or without uv. `poses`:
     * with the bodies there; empty: where the scene has them. */
    Float2 surfaceSize(const std::string &name, const std::vector<Pose> &poses = {}) const;
    std::size_t bodies() const;
    void releaseUploads();

private:
    GpuScene();
    struct Impl;
    std::unique_ptr<Impl> m;
    friend class Renderer;
};

class Renderer {
public:
    /* Throws std::runtime_error when the device cannot ray trace. */
    explicit Renderer(ID3D12Device *device);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    static bool supported(ID3D12Device *device);
    /* Its module is there; whether the card can run it shows when it is made. */
    static bool reconstructionInstalled();
    static bool upscalerInstalled(Upscaler upscaler);

    /* Draws this scene from now on, also one other renderers draw. The GPU
     * must be done with the renderer. */
    void setScene(std::shared_ptr<GpuScene> scene);
    const std::shared_ptr<GpuScene> &scene() const;

    /* A scene of its own: GpuScene::build(). */
    void setScene(ID3D12GraphicsCommandList *list, const Scene &scene);
    void releaseUploads();

    /* Records the textures of the output size. The GPU must be done with the
     * renderer. */
    void resize(std::uint32_t width, std::uint32_t height);

    /* The picture of card `index`: an RGBA texture with straight alpha, sampled
     * as linear light, in NON_PIXEL_SHADER_RESOURCE state while render() runs.
     * Null removes it. May change every frame. */
    void setCardTexture(std::uint32_t index, ID3D12Resource *texture, DXGI_FORMAT format);

    /* Moves the cards (at most 8); the converged set is kept. */
    void setCards(const std::vector<Card> &cards);

    /* Where the scene's bodies are from now on, one for each; how it is lit; and
     * its materials, those of a scene put together as the loaded one. Of this
     * renderer alone. The same again costs nothing. Materials with other maps
     * or names are not taken (false): GpuScene::restyle() is for those. */
    void setPoses(const std::vector<Pose> &poses);
    void setLights(const std::vector<Light> &lights, Float3 environment);
    bool setMaterials(const Scene &scene);
    bool changing() const; /* one of them is new since the last picture */

    /* Forgets the accumulated picture (a card's picture changed once, say). */
    void invalidate();

    void render(ID3D12GraphicsCommandList *list, const Camera &camera, const Settings &settings);

    /* In UNORDERED_ACCESS state between render() calls. */
    ID3D12Resource *output() const;
    int samples() const; /* accumulated frames of the current picture */
    bool converged(const Settings &settings) const;
    /* It draws with everything the settings ask for: nothing is still made. */
    bool ready(const Settings &settings) const;
    bool reconstructing() const; /* the picture is the external denoiser's */
    Upscaler upscaling() const;  /* and this made its size (None: the denoiser, or nothing) */
    /* The size drawn at. */
    std::uint32_t renderWidth() const;
    std::uint32_t renderHeight() const;

private:
    void attachWorkspace();
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace flux::render
