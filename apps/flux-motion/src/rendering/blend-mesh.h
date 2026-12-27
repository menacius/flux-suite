#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/* The mesh the Blender scene reader works on, in the object's own space, and
 * the modifiers applied to it before it is placed in the scene. */
namespace fxm::object3d::blend {

struct M4 {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
};

M4 multiply(const M4 &a, const M4 &b);
M4 inverted(const M4 &m);
std::array<double, 3> transform_point(const M4 &m, const std::array<float, 3> &p);

struct RawMesh {
    std::vector<std::array<float, 3>> positions;
    std::vector<int> face_offsets; /* faces + 1 */
    std::vector<int> corner_verts;
    std::vector<std::array<float, 2>> uvs; /* per corner, or empty */
    std::vector<int> face_materials;       /* or empty */
    std::vector<std::uint8_t> face_smooth; /* or empty: all smooth */
    /* Subdivision creases, 0..1, keyed by edge_key(). */
    std::unordered_map<std::uint64_t, float> creases;
    /* Edges smooth shading stops at, keyed the same. */
    std::unordered_set<std::uint64_t> sharp_edges;
    double smooth_angle = 3.14159265358979323846; /* legacy auto smooth */
    std::string error;

    std::size_t faces() const { return face_offsets.empty() ? 0 : face_offsets.size() - 1; }
};

inline std::uint64_t edge_key(int a, int b)
{
    const auto low = static_cast<std::uint32_t>(a < b ? a : b);
    const auto high = static_cast<std::uint32_t>(a < b ? b : a);
    return (static_cast<std::uint64_t>(low) << 32) | high;
}

/* Blender's Mirror modifier. `to_mirror_space` takes the object's local
 * coordinates into the space whose axis planes mirror (identity without a
 * mirror object). Bisect is not applied. */
struct MirrorSettings {
    bool axis[3] = {false, false, false};
    bool merge = true;
    double tolerance = 0.001;
    bool mirror_u = false, mirror_v = false;
    double uv_offset[2] = {0, 0};
    double uv_offset_copy[2] = {0, 0};
    M4 to_mirror_space;
};
void apply_mirror(RawMesh &mesh, const MirrorSettings &settings, std::size_t max_triangles);

/* Blender's Array modifier: fixed count or fit to length, with constant,
 * relative and object offsets. Cap objects are not added. */
struct ArraySettings {
    int count = 2;
    bool fit_length = false;
    double length = 0.0;
    bool use_constant = false, use_relative = true, use_object = false;
    double constant[3] = {0, 0, 0};
    double relative[3] = {1, 0, 0};
    M4 object_offset; /* inverse(object) * offset object */
    bool merge = false, merge_ends = false;
    double merge_distance = 0.01;
};
void apply_array(RawMesh &mesh, const ArraySettings &settings, std::size_t max_triangles);

/* Blender's Solidify modifier, Simple (extrude) mode. */
struct SolidifySettings {
    double thickness = 0.01;
    double offset_factor = -1.0;
    bool even = false;
    bool rim = true;
    bool shell = true;
    bool flip = false;
    int material_offset = 0;
    int rim_material_offset = 0;
};
void apply_solidify(RawMesh &mesh, const SolidifySettings &settings, std::size_t max_triangles);

/* Blender's Subdivision Surface modifier, through OpenSubdiv. */
struct SubdivisionSettings {
    int levels = 2;
    bool simple = false;
    bool keep_corners = true; /* boundary corners stay sharp */
    bool smooth_uvs = true;
};
void apply_subdivision(RawMesh &mesh, const SubdivisionSettings &settings,
                       std::size_t max_triangles);

/* Blender's Smooth by Angle: edges whose faces turn by more than `angle`
 * (radians) are sharp. `anew` forgets the shading the mesh has. */
void apply_smooth_by_angle(RawMesh &mesh, double angle, bool anew);

std::size_t triangle_count(const RawMesh &mesh);

} // namespace fxm::object3d::blend
