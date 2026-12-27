#pragma once

/* Runs Flux Render (D3D12, DXR) for a Direct3D 11 host: libobs. The bridges of
 * a process share one D3D12 device and queue on the host's adapter, so a set is
 * on the GPU once however many cameras draw it; pictures cross between the two
 * as shared textures, ordered by a shared fence, so neither side waits on the
 * CPU while drawing. Drawing runs inside the host's graphics context, which
 * keeps one bridge at a time on the queue; create() and load() may run on any
 * thread, beside it. */

#include "flux-render/renderer.h"

#include <d3d11.h>

#include <memory>
#include <vector>

namespace fxm::raytrace {

/* A live or raster picture standing in the set; `picture` is a texture of the
 * host's device (8 bits per channel, sRGB-encoded). Without one a card is not
 * drawn, and a surface is dark. */
struct BridgeCard {
    flux::render::Card card;
    ID3D11Texture2D *picture = nullptr;
};

class Bridge {
public:
    /* Null when the adapter cannot ray trace or share textures. */
    static std::unique_ptr<Bridge> create(ID3D11Device *host, std::uint32_t width, std::uint32_t height);
    ~Bridge();

    /* Uploads a set, for this bridge or any other, on a queue of its own: what
     * is drawn meanwhile goes on. Waits for the GPU. Throws on failure. With
     * `from`, its geometry in the materials and lights of `scene`:
     * GpuScene::restyle(). */
    std::shared_ptr<flux::render::GpuScene> load(const flux::render::Scene &scene,
                                                 const flux::render::GpuScene *from = nullptr);

    /* The set to draw, from load() of any bridge. Waits for the GPU. */
    void setScene(std::shared_ptr<flux::render::GpuScene> scene);

    /* Of this view alone; nothing is loaded: Renderer::setPoses() and the rest. */
    void setPoses(const std::vector<flux::render::Pose> &poses);
    void setLights(const std::vector<flux::render::Light> &lights, flux::render::Float3 environment);
    bool setMaterials(const flux::render::Scene &scene);
    bool changing() const; /* one of them did since the last picture */

    /* Draws into `destination`, an R16G16B16A16_FLOAT texture of the host of
     * the bridge's size. False on failure. */
    bool render(const flux::render::Camera &camera, const flux::render::Settings &settings,
                const std::vector<BridgeCard> &cards, ID3D11Texture2D *destination);
    bool reconstructing() const; /* the last picture was Ray Reconstruction's */
    bool upscaling() const;      /* or DLSS's or FSR's */
    bool converged(const flux::render::Settings &settings) const; /* more frames add nothing */
    bool ready(const flux::render::Settings &settings) const; /* nothing it draws with is still made */

private:
    Bridge() = default;
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace fxm::raytrace
