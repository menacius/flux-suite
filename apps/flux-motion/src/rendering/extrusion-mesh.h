#pragma once

#include "bevel-curve.h"

#include <QPainterPath>

#include <cstdint>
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

/* Adjustable bevel profile. The silhouette stays on the outline and the
 * surface is recessed by its distance from the nearest edge, so it cannot fold
 * over itself: parts thinner than the bevel end in a ridge. When a side is
 * bevelled, the mesh contains that side's slopes and flat face (sampling the
 * artwork) and the raster face of that side must not be drawn:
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
    /* Chiselled bevel: instead of the profile, flat slopes rise from the
     * outline at height / width until they meet in a ridge along the middle of
     * the shape, or stop at `width` inwards. Curvature and segments are unused. */
    bool chisel = false;
    /* Hand-drawn profile; when not empty it replaces the curvature. Every
     * authored point is sampled exactly. Further segments go to the curved
     * spans, and with sample_straight to the straight ones too; sample_even
     * spreads them by length so the facets are equally long. */
    std::vector<BevelCurvePoint> curve;
    bool sample_straight = false;
    bool sample_even = false;
    /* Smooth blends the normals across every edge, AutoSmooth keeps sharp
     * turns hard, and Flat shades curved runs of the outline and every bevel
     * band as planar facets. facet_angle is the largest turn, in radians, that
     * one facet of a curve may cover. The silhouette is unchanged. */
    enum Shade { Smooth = 0, AutoSmooth = 1, Flat = 2 };
    int shade = AutoSmooth;
    double facet_angle = 0.5235987755982988;
    /* Mesh simplification: 0 keeps one piece per grid cell, 1 joins
     * neighbouring cells where the surface is the same plane or the same
     * slope of one straight edge (the shape does not change), 2 also uses a
     * coarser grid near corners and curves. */
    int simplify = 1;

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

/* One strip across the bevel: `outer` lies nearer the wall than `inner`. The
 * normals are those of this strip, so authored corners stay hard. */
struct BevelBand {
    BevelSample outer;
    BevelSample inner;
};

/* The profile cut into strips, from the wall to the flat face. */
std::vector<BevelBand> bevel_profile_bands(const BevelProfile &profile);

/* Triangle list for the walls of every closed contour, holes included.
 * Normals are smoothed across shallow turns and stay hard at corners. */
std::vector<SideVertex> build_side_walls(const QPainterPath &outline,
                                         double depth, double sample_inset,
                                         const BevelProfile &bevel = {});

/* The same triangles with each distinct vertex stored once, so it is uploaded
 * and shaded once. Every three indices are one triangle. */
struct IndexedMesh {
    std::vector<SideVertex> vertices;
    std::vector<std::uint32_t> indices;
};

IndexedMesh index_mesh(const std::vector<SideVertex> &triangles);

} // namespace fxm::extrusion
