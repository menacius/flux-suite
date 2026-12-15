#pragma once

#include "baked-ao-data.h"
#include "extrusion-mesh.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Layer;
struct Title;

namespace fxm::baked_ao {

/* Where each triangle of an indexed mesh lives in the atlas. Every triangle
 * owns a square tile of `size` texels; its corners sit on the centres of the
 * tile's first column, first row and the far ends of both, so bilinear
 * filtering reproduces the baked values exactly along shared edges. */
struct Layout {
    struct Tile {
        int x = 0;
        int y = 0;
        int size = 4;
    };
    int width = 0;
    int height = 0;
    std::vector<Tile> tiles; /* one per triangle */

    bool valid() const { return width > 0 && height > 0 && !tiles.empty(); }
};

/* Deterministic: the same mesh and radius always give the same layout. */
Layout build_layout(const extrusion::IndexedMesh &mesh, double radius);

/* Atlas position of corner 0..2 of a triangle, in 0..1 texture space. */
void corner_uv(const Layout &layout, std::size_t triangle, int corner,
               float &u, float &v);

/* Hash of the geometry; a stored atlas is used only while it matches. */
std::string mesh_signature(const extrusion::IndexedMesh &mesh);

/* Ray-traces the occlusion of the solid onto its triangles. Returns null for
 * an empty mesh or when no atlas fits. */
std::shared_ptr<const BakedAmbientOcclusion> bake(
    const extrusion::IndexedMesh &mesh, double radius);

/* Occlusion radius for a layer's solid, in layer units. */
double radius_for(double extrusion_depth, double canvas_radius_px);

/* The atlas of `layer` when it matches `mesh`, otherwise null. */
std::shared_ptr<const BakedAmbientOcclusion> matching_atlas(
    const Layer &layer, const extrusion::IndexedMesh &mesh);

/* True while the mesh of the layer can change over time, so its occlusion
 * cannot be baked: keyframes on the size, depth, bevel, outline or text
 * metrics, or text animators. Layer types without a retained solid are
 * counted as animated. */
bool layer_geometry_is_animated(const Layer &layer);
/* A solid the bake can handle: extruded Shape/Text or a 3D Object, static. */
bool layer_is_bakeable_solid(const Layer &layer);

/* A save asks the renderer to bake the layers it names; the renderer does so
 * the next time it builds their mesh and leaves the result here. */
void request_bake(const std::string &layer_id, double canvas_radius_px);
bool bake_requested(const std::string &layer_id, double *canvas_radius_px);
void store_result(const std::string &layer_id,
                  std::shared_ptr<const BakedAmbientOcclusion> result);
std::shared_ptr<const BakedAmbientOcclusion> take_result(
    const std::string &layer_id);
/* The renderer finds that a stored atlas no longer fits the layer's mesh; the
 * next save bakes it again. */
void mark_stale(const std::string &layer_id);
bool is_stale(const std::string &layer_id);
void clear_requests();

/* Bakes every layer of the title that asks for it and has no current bake.
 * The renderer builds a layer's mesh and ray-traces it the next time it draws
 * the layer, so each such layer is drawn once at a time it is on screen.
 * Layers with animated geometry stay on the live occlusion. Returns true when
 * a layer received new data. */
bool bake_pending(Title &title, double canvas_radius_px);

struct BakeOptions {
    /* Bake every static extruded Shape and Text layer, not only those whose
     * switch is on; baked layers get their switch turned on. */
    bool all_solid_layers = false;
    /* Bake again even when the layer already has current data. */
    bool force = false;
    /* layer_index of layer_count is being baked; fraction is how far its
     * ray tracing has come (0..1). Called on the calling thread. */
    std::function<void(int layer_index, int layer_count, double fraction,
                       const std::string &layer_name)> progress;
};

struct BakeResult {
    int baked = 0;
    int skipped_animated = 0;
    int not_drawn = 0;
};

BakeResult bake_pending(Title &title, double canvas_radius_px,
                        const BakeOptions &options);

} // namespace fxm::baked_ao
