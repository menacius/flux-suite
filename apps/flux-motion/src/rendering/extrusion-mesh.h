#pragma once

#include <QPainterPath>

#include <string>
#include <vector>

namespace fxm::extrusion {

/* One side-wall vertex in layer-local units. The front face lies at z = 0 and
 * the wall extends towards +z, away from the default camera. */
struct SideVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    /* Outward unit normal in the layer XY plane, already scaled by the
     * outward component of the surface normal. */
    float normal_x = 0.0f;
    float normal_y = 0.0f;
    /* Component of the surface normal along the extrusion axis. Zero on the
     * straight wall; negative on the front bevel (it faces the viewer) and
     * positive on the back bevel. */
    float normal_z = 0.0f;
    /* Point just inside the outline whose face colour this wall continues. */
    float sample_x = 0.0f;
    float sample_y = 0.0f;
};

/* Adjustable bevel profile. The silhouette stays on the outline and the flat
 * front/back faces shrink inwards. When a side is bevelled, the mesh contains
 * that side's cap (triangulated, sampling the artwork) and the raster face of
 * that side must not be drawn:
 *   height  - extent along the extrusion axis
 *   width   - extent inwards in the layer plane
 *   curvature - -1 (concave cove) .. 0 (straight chamfer) .. +1 (round-over)
 * A zero height or width, or both ends disabled, leaves a plain wall. */
struct BevelProfile {
    double height = 0.0;
    double width = 0.0;
    double curvature = 0.0;
    int segments = 1;
    bool front = true;
    bool back = true;

    bool active() const
    {
        return height > 1.0e-4 && width > 1.0e-4 && (front || back);
    }
    /* Stable text used in mesh cache keys. */
    std::string key() const;
};

/* One point of the normalised bevel curve. `across` runs from 0 at the flat
 * face edge to 1 where the bevel meets the straight wall; `along` is the
 * matching depth fraction. The normal is expressed in (outward, depth)
 * components and already points away from the solid, towards the face. */
struct BevelSample {
    double across = 0.0;
    double along = 0.0;
    double normal_out = 1.0;
    double normal_depth = 0.0;
};

/* Samples the profile at u in [0, 1]. */
BevelSample sample_bevel_profile(const BevelProfile &profile, double u);

/* Triangle list for the walls of every closed contour, holes included.
 * Normals are smoothed across shallow turns and stay hard at corners. */
std::vector<SideVertex> build_side_walls(const QPainterPath &outline,
                                         double depth, double sample_inset,
                                         const BevelProfile &bevel = {});

} // namespace fxm::extrusion
