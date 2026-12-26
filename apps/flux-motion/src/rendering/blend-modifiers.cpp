/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The Mirror, Array and Solidify code follows Blender's implementation
 * (mesh_mirror.cc, MOD_array.cc, MOD_solidify_extrude.cc), copyright the
 * Blender Authors, rewritten for the reader's own mesh. Subdivision uses
 * Pixar's OpenSubdiv, as Blender does, with Blender's settings. */
#include "blend-mesh.h"

#include <opensubdiv/far/primvarRefiner.h>
#include <opensubdiv/far/topologyDescriptor.h>
#include <opensubdiv/far/topologyRefiner.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace fxm::object3d::blend {

M4 multiply(const M4 &a, const M4 &b)
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k)
                sum += a.m[i][k] * b.m[k][j];
            r.m[i][j] = sum;
        }
    return r;
}

/* Inverse of an affine transform; identity when it is singular. */
M4 inverted(const M4 &t)
{
    const auto &a = t.m;
    const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                       a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                       a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    M4 r;
    if (std::abs(det) < 1.0e-18)
        return r;
    const double d = 1.0 / det;
    r.m[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) * d;
    r.m[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * d;
    r.m[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * d;
    r.m[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) * d;
    r.m[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * d;
    r.m[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * d;
    r.m[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) * d;
    r.m[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * d;
    r.m[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * d;
    for (int i = 0; i < 3; ++i)
        r.m[i][3] = -(r.m[i][0] * a[0][3] + r.m[i][1] * a[1][3] + r.m[i][2] * a[2][3]);
    return r;
}

std::array<double, 3> transform_point(const M4 &m, const std::array<float, 3> &p)
{
    std::array<double, 3> out {};
    for (int i = 0; i < 3; ++i)
        out[static_cast<std::size_t>(i)] = m.m[i][0] * p[0] + m.m[i][1] * p[1] + m.m[i][2] * p[2] + m.m[i][3];
    return out;
}

std::size_t triangle_count(const RawMesh &mesh)
{
    std::size_t count = 0;
    for (std::size_t i = 0; i + 1 < mesh.face_offsets.size(); ++i) {
        const int size = mesh.face_offsets[i + 1] - mesh.face_offsets[i];
        if (size >= 3)
            count += static_cast<std::size_t>(size - 2);
    }
    return count;
}

namespace {

using Vec3 = std::array<float, 3>;

Vec3 moved(const M4 &m, const Vec3 &p)
{
    const auto q = transform_point(m, p);
    return {static_cast<float>(q[0]), static_cast<float>(q[1]), static_cast<float>(q[2])};
}

double determinant(const M4 &t)
{
    const auto &a = t.m;
    return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
           a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
}

double distance_squared(const Vec3 &a, const Vec3 &b)
{
    const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

/* Face attributes are kept per face or not at all. */
void complete_face_data(RawMesh &mesh)
{
    mesh.face_materials.resize(mesh.faces(), 0);
    if (!mesh.face_smooth.empty())
        mesh.face_smooth.resize(mesh.faces(), 1);
}

/* Appends face `f` of `source` with its vertices mapped by `vertex`, in the
 * same or the opposite winding (keeping the first corner first). */
template <typename Map>
void append_face(RawMesh &out, const RawMesh &source, std::size_t f, Map &&vertex,
                 bool reversed, int material_offset)
{
    const int begin = source.face_offsets[f], size = source.face_offsets[f + 1] - begin;
    for (int j = 0; j < size; ++j) {
        const int corner = begin + (reversed && j > 0 ? size - j : j);
        out.corner_verts.push_back(vertex(source.corner_verts[static_cast<std::size_t>(corner)]));
        if (!source.uvs.empty())
            out.uvs.push_back(source.uvs[static_cast<std::size_t>(corner)]);
    }
    out.face_offsets.push_back(static_cast<int>(out.corner_verts.size()));
    out.face_materials.push_back(std::max(0, source.face_materials[f] + material_offset));
    if (!source.face_smooth.empty())
        out.face_smooth.push_back(source.face_smooth[f]);
}

/* Drops vertices that merging left unused and faces it collapsed. */
void remap_vertices(RawMesh &mesh, std::vector<int> &target)
{
    for (std::size_t i = 0; i < target.size(); ++i) {
        int t = static_cast<int>(i);
        while (target[static_cast<std::size_t>(t)] != t)
            t = target[static_cast<std::size_t>(t)];
        target[i] = t;
    }
    std::vector<int> index(target.size(), -1);
    std::vector<Vec3> positions;
    for (std::size_t i = 0; i < target.size(); ++i)
        if (target[i] == static_cast<int>(i)) {
            index[i] = static_cast<int>(positions.size());
            positions.push_back(mesh.positions[i]);
        }
    auto to = [&](int v) { return index[static_cast<std::size_t>(target[static_cast<std::size_t>(v)])]; };

    RawMesh out;
    out.face_offsets.push_back(0);
    out.smooth_angle = mesh.smooth_angle;
    for (std::size_t f = 0; f < mesh.faces(); ++f) {
        const int begin = mesh.face_offsets[f], end = mesh.face_offsets[f + 1];
        const std::size_t first = out.corner_verts.size();
        for (int c = begin; c < end; ++c) {
            const int v = to(mesh.corner_verts[static_cast<std::size_t>(c)]);
            if (out.corner_verts.size() > first && out.corner_verts.back() == v)
                continue;
            out.corner_verts.push_back(v);
            if (!mesh.uvs.empty())
                out.uvs.push_back(mesh.uvs[static_cast<std::size_t>(c)]);
        }
        while (out.corner_verts.size() > first + 1 && out.corner_verts.back() == out.corner_verts[first]) {
            out.corner_verts.pop_back();
            if (!mesh.uvs.empty())
                out.uvs.pop_back();
        }
        if (out.corner_verts.size() - first < 3) {
            out.corner_verts.resize(first);
            if (!mesh.uvs.empty())
                out.uvs.resize(first);
            continue;
        }
        out.face_offsets.push_back(static_cast<int>(out.corner_verts.size()));
        out.face_materials.push_back(mesh.face_materials[f]);
        if (!mesh.face_smooth.empty())
            out.face_smooth.push_back(mesh.face_smooth[f]);
    }
    for (const auto &[key, value] : mesh.creases) {
        const int a = to(static_cast<int>(key >> 32)), b = to(static_cast<int>(key & 0xFFFFFFFFu));
        if (a != b)
            out.creases[edge_key(a, b)] = value;
    }
    for (const std::uint64_t key : mesh.sharp_edges) {
        const int a = to(static_cast<int>(key >> 32)), b = to(static_cast<int>(key & 0xFFFFFFFFu));
        if (a != b)
            out.sharp_edges.insert(edge_key(a, b));
    }
    out.positions = std::move(positions);
    mesh = std::move(out);
}

/* Creases and sharp edges, for a copy of the vertices. */
void copy_creases(RawMesh &out, const RawMesh &source, int vertex_offset)
{
    for (const auto &[key, value] : source.creases)
        out.creases[edge_key(static_cast<int>(key >> 32) + vertex_offset,
                             static_cast<int>(key & 0xFFFFFFFFu) + vertex_offset)] = value;
    for (const std::uint64_t key : source.sharp_edges)
        out.sharp_edges.insert(edge_key(static_cast<int>(key >> 32) + vertex_offset,
                                        static_cast<int>(key & 0xFFFFFFFFu) + vertex_offset));
}

/* Merges vertices of [from, from + count) into those of [into, into + count)
 * that lie within `distance`. */
void merge_ranges(const RawMesh &mesh, std::vector<int> &target, int into, int from,
                  int count, double distance)
{
    /* Sorted on X, so only near neighbours are compared. */
    std::vector<std::pair<float, int>> sorted;
    sorted.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
        sorted.push_back({mesh.positions[static_cast<std::size_t>(into + i)][0], into + i});
    std::sort(sorted.begin(), sorted.end());
    const double limit = distance * distance;
    for (int i = from; i < from + count; ++i) {
        const Vec3 &p = mesh.positions[static_cast<std::size_t>(i)];
        auto it = std::lower_bound(sorted.begin(), sorted.end(),
                                   std::make_pair(static_cast<float>(p[0] - distance), -1));
        double best = limit;
        int found = -1;
        for (; it != sorted.end() && it->first <= p[0] + distance; ++it) {
            const double d = distance_squared(p, mesh.positions[static_cast<std::size_t>(it->second)]);
            if (d <= best) {
                best = d;
                found = it->second;
            }
        }
        if (found >= 0 && found < i)
            target[static_cast<std::size_t>(i)] = found;
    }
}

} // namespace

void apply_mirror(RawMesh &mesh, const MirrorSettings &settings, std::size_t max_triangles)
{
    for (int axis = 0; axis < 3; ++axis) {
        if (!settings.axis[axis] || mesh.faces() == 0 ||
            triangle_count(mesh) * 2 > max_triangles)
            continue;
        complete_face_data(mesh);
        M4 reflect;
        reflect.m[axis][axis] = -1.0;
        const M4 mirror = multiply(multiply(inverted(settings.to_mirror_space), reflect),
                                   settings.to_mirror_space);
        const int verts = static_cast<int>(mesh.positions.size());
        const RawMesh source = mesh;
        std::vector<int> target(static_cast<std::size_t>(verts) * 2);
        for (std::size_t i = 0; i < target.size(); ++i)
            target[i] = static_cast<int>(i);
        const double limit = settings.tolerance * settings.tolerance;
        for (int i = 0; i < verts; ++i) {
            const Vec3 original = source.positions[static_cast<std::size_t>(i)];
            Vec3 copy = moved(mirror, original);
            if (settings.merge && distance_squared(original, copy) < limit) {
                for (int k = 0; k < 3; ++k)
                    copy[static_cast<std::size_t>(k)] =
                        0.5f * (copy[static_cast<std::size_t>(k)] + original[static_cast<std::size_t>(k)]);
                mesh.positions[static_cast<std::size_t>(i)] = copy;
                target[static_cast<std::size_t>(verts + i)] = i;
            }
            mesh.positions.push_back(copy);
        }
        const std::size_t corners = source.corner_verts.size();
        for (std::size_t f = 0; f < source.faces(); ++f)
            append_face(mesh, source, f, [verts](int v) { return v + verts; }, true, 0);
        if (!mesh.uvs.empty()) {
            for (std::size_t c = corners; c < mesh.uvs.size(); ++c) {
                auto &uv = mesh.uvs[c];
                if (settings.mirror_u)
                    uv[0] = static_cast<float>(1.0 - uv[0] + settings.uv_offset[0]);
                if (settings.mirror_v)
                    uv[1] = static_cast<float>(1.0 - uv[1] + settings.uv_offset[1]);
                uv[0] += static_cast<float>(settings.uv_offset_copy[0]);
                uv[1] += static_cast<float>(settings.uv_offset_copy[1]);
            }
        }
        copy_creases(mesh, source, verts);
        remap_vertices(mesh, target);
    }
}

void apply_array(RawMesh &mesh, const ArraySettings &settings, std::size_t max_triangles)
{
    if (mesh.faces() == 0 || mesh.positions.empty())
        return;
    complete_face_data(mesh);
    M4 offset;
    if (settings.use_constant)
        for (int i = 0; i < 3; ++i)
            offset.m[i][3] += settings.constant[i];
    if (settings.use_relative) {
        Vec3 low = mesh.positions.front(), high = mesh.positions.front();
        for (const Vec3 &p : mesh.positions)
            for (std::size_t i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], p[i]);
                high[i] = std::max(high[i], p[i]);
            }
        for (int i = 0; i < 3; ++i)
            offset.m[i][3] += settings.relative[i] *
                (high[static_cast<std::size_t>(i)] - low[static_cast<std::size_t>(i)]);
    }
    if (settings.use_object)
        offset = multiply(settings.object_offset, offset);

    long long count = settings.count;
    if (settings.fit_length) {
        const double step = std::sqrt(offset.m[0][3] * offset.m[0][3] +
                                      offset.m[1][3] * offset.m[1][3] +
                                      offset.m[2][3] * offset.m[2][3]);
        count = step > 1.0e-6
            ? static_cast<long long>((settings.length + 1.0e-6) / step) + 1 : 1;
    }
    const std::size_t triangles = std::max<std::size_t>(1, triangle_count(mesh));
    count = std::clamp<long long>(count, 1,
                                  static_cast<long long>(std::max<std::size_t>(1, max_triangles / triangles)));
    if (count < 2)
        return;

    const RawMesh source = mesh;
    const int verts = static_cast<int>(source.positions.size());
    const bool mirrored = determinant(offset) < 0.0;
    M4 current;
    for (int c = 1; c < static_cast<int>(count); ++c) {
        current = multiply(current, offset);
        for (const Vec3 &p : source.positions)
            mesh.positions.push_back(moved(current, p));
        for (std::size_t f = 0; f < source.faces(); ++f)
            append_face(mesh, source, f, [&](int v) { return v + c * verts; },
                        mirrored && (c & 1), 0);
        copy_creases(mesh, source, c * verts);
    }
    if (settings.merge) {
        std::vector<int> target(mesh.positions.size());
        for (std::size_t i = 0; i < target.size(); ++i)
            target[i] = static_cast<int>(i);
        for (int c = 1; c < static_cast<int>(count); ++c)
            merge_ranges(mesh, target, (c - 1) * verts, c * verts, verts, settings.merge_distance);
        if (settings.merge_ends)
            merge_ranges(mesh, target, 0, (static_cast<int>(count) - 1) * verts, verts,
                         settings.merge_distance);
        remap_vertices(mesh, target);
    }
}

void apply_solidify(RawMesh &mesh, const SolidifySettings &settings, std::size_t max_triangles)
{
    if (mesh.faces() == 0 || triangle_count(mesh) * 3 > max_triangles)
        return;
    complete_face_data(mesh);
    const RawMesh source = mesh;
    const int verts = static_cast<int>(source.positions.size());

    /* Angle-weighted vertex normals, as Blender computes them. */
    using D3 = std::array<double, 3>;
    auto unit = [](D3 v) {
        const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length > 1.0e-12)
            for (double &x : v)
                x /= length;
        return v;
    };
    std::vector<D3> face_normals(source.faces());
    for (std::size_t f = 0; f < source.faces(); ++f) {
        D3 n {};
        const int begin = source.face_offsets[f], end = source.face_offsets[f + 1];
        for (int c = begin; c < end; ++c) {
            const Vec3 &a = source.positions[static_cast<std::size_t>(source.corner_verts[static_cast<std::size_t>(c)])];
            const Vec3 &b = source.positions[static_cast<std::size_t>(
                source.corner_verts[static_cast<std::size_t>(c + 1 < end ? c + 1 : begin)])];
            n[0] += double(a[1] - b[1]) * (a[2] + b[2]);
            n[1] += double(a[2] - b[2]) * (a[0] + b[0]);
            n[2] += double(a[0] - b[0]) * (a[1] + b[1]);
        }
        face_normals[f] = unit(n);
    }
    std::vector<D3> normals(static_cast<std::size_t>(verts), D3 {});
    std::vector<double> weight(static_cast<std::size_t>(verts), 0.0);
    auto corner_angle = [&](std::size_t f, int c) {
        const int begin = source.face_offsets[f], end = source.face_offsets[f + 1];
        auto at = [&](int i) -> const Vec3 & {
            return source.positions[static_cast<std::size_t>(source.corner_verts[static_cast<std::size_t>(i)])];
        };
        const Vec3 &p = at(c), &a = at(c > begin ? c - 1 : end - 1), &b = at(c + 1 < end ? c + 1 : begin);
        const D3 u = unit({double(a[0] - p[0]), double(a[1] - p[1]), double(a[2] - p[2])});
        const D3 v = unit({double(b[0] - p[0]), double(b[1] - p[1]), double(b[2] - p[2])});
        return std::acos(std::clamp(u[0] * v[0] + u[1] * v[1] + u[2] * v[2], -1.0, 1.0));
    };
    for (std::size_t f = 0; f < source.faces(); ++f)
        for (int c = source.face_offsets[f]; c < source.face_offsets[f + 1]; ++c) {
            const auto v = static_cast<std::size_t>(source.corner_verts[static_cast<std::size_t>(c)]);
            const double angle = corner_angle(f, c);
            for (std::size_t i = 0; i < 3; ++i)
                normals[v][i] += face_normals[f][i] * angle;
            weight[v] += angle;
        }
    for (D3 &n : normals)
        n = unit(n);
    /* Even Thickness keeps the walls' distance at sharp corners. */
    std::vector<double> even(static_cast<std::size_t>(verts), 1.0);
    if (settings.even) {
        std::vector<double> sum(static_cast<std::size_t>(verts), 0.0);
        for (std::size_t f = 0; f < source.faces(); ++f)
            for (int c = source.face_offsets[f]; c < source.face_offsets[f + 1]; ++c) {
                const auto v = static_cast<std::size_t>(source.corner_verts[static_cast<std::size_t>(c)]);
                const double cosine = normals[v][0] * face_normals[f][0] +
                    normals[v][1] * face_normals[f][1] + normals[v][2] * face_normals[f][2];
                sum[v] += corner_angle(f, c) / std::max(0.1, std::abs(cosine));
            }
        for (std::size_t v = 0; v < even.size(); ++v)
            if (weight[v] > 1.0e-9)
                even[v] = sum[v] / weight[v];
    }

    const double original = -(((-settings.offset_factor + 1.0) * 0.5) * settings.thickness);
    const double added = settings.thickness + original;
    double front = std::max(original, added), back = std::min(original, added);
    if (settings.flip)
        std::swap(front, back);
    auto offset_vertex = [&](int v, double distance) {
        Vec3 p = source.positions[static_cast<std::size_t>(v)];
        for (std::size_t i = 0; i < 3; ++i)
            p[i] += static_cast<float>(normals[static_cast<std::size_t>(v)][i] * distance *
                                       even[static_cast<std::size_t>(v)]);
        return p;
    };
    RawMesh out;
    out.face_offsets.push_back(0);
    out.smooth_angle = source.smooth_angle;
    for (int v = 0; v < verts; ++v)
        out.positions.push_back(offset_vertex(v, front));
    for (int v = 0; v < verts; ++v)
        out.positions.push_back(offset_vertex(v, back));
    if (settings.shell) {
        for (std::size_t f = 0; f < source.faces(); ++f)
            append_face(out, source, f, [](int v) { return v; }, settings.flip, 0);
        for (std::size_t f = 0; f < source.faces(); ++f)
            append_face(out, source, f, [verts](int v) { return v + verts; }, !settings.flip,
                        settings.material_offset);
    }
    if (settings.rim) {
        std::unordered_map<std::uint64_t, int> edge_faces;
        for (std::size_t f = 0; f < source.faces(); ++f) {
            const int begin = source.face_offsets[f], end = source.face_offsets[f + 1];
            for (int c = begin; c < end; ++c)
                ++edge_faces[edge_key(source.corner_verts[static_cast<std::size_t>(c)],
                                      source.corner_verts[static_cast<std::size_t>(c + 1 < end ? c + 1 : begin)])];
        }
        for (std::size_t f = 0; f < source.faces(); ++f) {
            const int begin = source.face_offsets[f], end = source.face_offsets[f + 1];
            for (int c = begin; c < end; ++c) {
                const int next = c + 1 < end ? c + 1 : begin;
                const int a = source.corner_verts[static_cast<std::size_t>(c)];
                const int b = source.corner_verts[static_cast<std::size_t>(next)];
                if (edge_faces[edge_key(a, b)] != 1)
                    continue;
                const int quad[4] = {b, a, a + verts, b + verts};
                const int uv_of[4] = {next, c, c, next};
                for (int j = 0; j < 4; ++j) {
                    const int k = settings.flip ? 3 - j : j;
                    out.corner_verts.push_back(quad[k]);
                    if (!source.uvs.empty())
                        out.uvs.push_back(source.uvs[static_cast<std::size_t>(uv_of[k])]);
                }
                out.face_offsets.push_back(static_cast<int>(out.corner_verts.size()));
                out.face_materials.push_back(
                    std::max(0, source.face_materials[f] + settings.rim_material_offset));
                if (!source.face_smooth.empty())
                    out.face_smooth.push_back(0);
            }
        }
    }
    copy_creases(out, source, 0);
    copy_creases(out, source, verts);
    mesh = std::move(out);
}

namespace {

struct Point {
    float x = 0, y = 0, z = 0;
    void Clear(void * = nullptr) { x = y = z = 0; }
    void AddWithWeight(const Point &s, float w) { x += s.x * w; y += s.y * w; z += s.z * w; }
};

struct Uv {
    float u = 0, v = 0;
    void Clear(void * = nullptr) { u = v = 0; }
    void AddWithWeight(const Uv &s, float w) { u += s.u * w; v += s.v * w; }
};

} // namespace

void apply_subdivision(RawMesh &mesh, const SubdivisionSettings &settings,
                       std::size_t max_triangles)
{
    namespace osd = OpenSubdiv;
    if (mesh.faces() == 0 || settings.levels < 1)
        return;
    complete_face_data(mesh);

    /* Only faces with an area take part. */
    std::vector<int> counts, indices, source_face, uv_indices;
    std::vector<Uv> uv_values;
    for (std::size_t f = 0; f < mesh.faces(); ++f) {
        const int begin = mesh.face_offsets[f], size = mesh.face_offsets[f + 1] - begin;
        if (size < 3)
            continue;
        counts.push_back(size);
        source_face.push_back(static_cast<int>(f));
        for (int c = begin; c < begin + size; ++c)
            indices.push_back(mesh.corner_verts[static_cast<std::size_t>(c)]);
    }
    if (counts.empty())
        return;
    const bool has_uvs = !mesh.uvs.empty() && mesh.uvs.size() == mesh.corner_verts.size();
    if (has_uvs) {
        /* Corners of a vertex with the same UV are one value, so UVs join
         * across faces where they join in Blender. */
        std::unordered_map<std::uint64_t, std::vector<int>> at_vertex;
        for (std::size_t i = 0; i < source_face.size(); ++i) {
            const int begin = mesh.face_offsets[static_cast<std::size_t>(source_face[i])];
            for (int c = begin; c < begin + counts[i]; ++c) {
                const auto &uv = mesh.uvs[static_cast<std::size_t>(c)];
                auto &known = at_vertex[static_cast<std::uint64_t>(mesh.corner_verts[static_cast<std::size_t>(c)])];
                int value = -1;
                for (const int k : known)
                    if (uv_values[static_cast<std::size_t>(k)].u == uv[0] &&
                        uv_values[static_cast<std::size_t>(k)].v == uv[1])
                        value = k;
                if (value < 0) {
                    value = static_cast<int>(uv_values.size());
                    uv_values.push_back({uv[0], uv[1]});
                    known.push_back(value);
                }
                uv_indices.push_back(value);
            }
        }
    }

    /* Every level makes four triangles of each two. */
    int levels = std::min(settings.levels, 4);
    const std::size_t corners = indices.size();
    while (levels > 0 && corners * 2 * (std::size_t(1) << (2 * (levels - 1))) > max_triangles)
        --levels;
    if (levels < 1)
        return;

    std::vector<int> crease_pairs;
    std::vector<float> crease_weights;
    {
        std::unordered_map<std::uint64_t, bool> present;
        std::size_t at = 0;
        for (const int size : counts) {
            for (int j = 0; j < size; ++j)
                present[edge_key(indices[at + static_cast<std::size_t>(j)],
                                 indices[at + static_cast<std::size_t>((j + 1) % size)])] = true;
            at += static_cast<std::size_t>(size);
        }
        for (const auto &[key, value] : mesh.creases)
            if (value > 0.0f && present.count(key)) {
                crease_pairs.push_back(static_cast<int>(key >> 32));
                crease_pairs.push_back(static_cast<int>(key & 0xFFFFFFFFu));
                crease_weights.push_back(value * value * 10.0f); /* as Blender */
            }
    }

    osd::Far::TopologyDescriptor descriptor;
    descriptor.numVertices = static_cast<int>(mesh.positions.size());
    descriptor.numFaces = static_cast<int>(counts.size());
    descriptor.numVertsPerFace = counts.data();
    descriptor.vertIndicesPerFace = indices.data();
    descriptor.numCreases = static_cast<int>(crease_weights.size());
    descriptor.creaseVertexIndexPairs = crease_pairs.data();
    descriptor.creaseWeights = crease_weights.data();
    osd::Far::TopologyDescriptor::FVarChannel channel;
    if (has_uvs) {
        channel.numValues = static_cast<int>(uv_values.size());
        channel.valueIndices = uv_indices.data();
        descriptor.numFVarChannels = 1;
        descriptor.fvarChannels = &channel;
    }

    osd::Sdc::Options options;
    options.SetVtxBoundaryInterpolation(settings.keep_corners
        ? osd::Sdc::Options::VTX_BOUNDARY_EDGE_AND_CORNER
        : osd::Sdc::Options::VTX_BOUNDARY_EDGE_ONLY);
    options.SetFVarLinearInterpolation(settings.smooth_uvs
        ? osd::Sdc::Options::FVAR_LINEAR_BOUNDARIES
        : osd::Sdc::Options::FVAR_LINEAR_ALL);
    using Factory = osd::Far::TopologyRefinerFactory<osd::Far::TopologyDescriptor>;
    const std::unique_ptr<osd::Far::TopologyRefiner> refiner(Factory::Create(
        descriptor, Factory::Options(settings.simple ? osd::Sdc::SCHEME_BILINEAR
                                                     : osd::Sdc::SCHEME_CATMARK, options)));
    if (!refiner)
        return;
    osd::Far::TopologyRefiner::UniformOptions uniform(levels);
    uniform.fullTopologyInLastLevel = true;
    refiner->RefineUniform(uniform);
    const osd::Far::PrimvarRefiner primvar(*refiner);

    std::vector<Point> points;
    for (const Vec3 &p : mesh.positions)
        points.push_back({p[0], p[1], p[2]});
    std::vector<Uv> uvs = uv_values;
    std::vector<int> face_source = source_face;
    for (int level = 1; level <= levels; ++level) {
        const osd::Far::TopologyLevel &refined = refiner->GetLevel(level);
        std::vector<Point> next(static_cast<std::size_t>(refined.GetNumVertices()));
        Point *into = next.data();
        primvar.Interpolate(level, points.data(), into);
        points = std::move(next);
        if (has_uvs) {
            std::vector<Uv> next_uv(static_cast<std::size_t>(refined.GetNumFVarValues(0)));
            Uv *uv_into = next_uv.data();
            primvar.InterpolateFaceVarying(level, uvs.data(), uv_into, 0);
            uvs = std::move(next_uv);
        }
        std::vector<int> next_source(static_cast<std::size_t>(refined.GetNumFaces()));
        int *source_into = next_source.data();
        primvar.InterpolateFaceUniform(level, face_source.data(), source_into);
        face_source = std::move(next_source);
    }

    /* Blender puts the vertices on the limit surface. */
    if (!settings.simple) {
        std::vector<Point> limit(points.size());
        Point *limit_into = limit.data();
        primvar.Limit(points.data(), limit_into);
        points = std::move(limit);
    }

    const osd::Far::TopologyLevel &last = refiner->GetLevel(levels);
    RawMesh out;
    out.face_offsets.push_back(0);
    out.smooth_angle = mesh.smooth_angle;
    out.positions.reserve(points.size());
    for (const Point &p : points)
        out.positions.push_back({p.x, p.y, p.z});
    for (int f = 0; f < last.GetNumFaces(); ++f) {
        const osd::Far::ConstIndexArray vertices = last.GetFaceVertices(f);
        for (int j = 0; j < vertices.size(); ++j)
            out.corner_verts.push_back(vertices[j]);
        if (has_uvs) {
            const osd::Far::ConstIndexArray values = last.GetFaceFVarValues(f, 0);
            for (int j = 0; j < values.size(); ++j) {
                const Uv &uv = uvs[static_cast<std::size_t>(values[j])];
                out.uvs.push_back({uv.u, uv.v});
            }
        }
        out.face_offsets.push_back(static_cast<int>(out.corner_verts.size()));
        const auto from = static_cast<std::size_t>(face_source[static_cast<std::size_t>(f)]);
        out.face_materials.push_back(mesh.face_materials[from]);
        if (!mesh.face_smooth.empty())
            out.face_smooth.push_back(mesh.face_smooth[from]);
    }
    /* A sharp edge stays sharp in the parts it was divided into. */
    std::vector<int> sharp;
    const osd::Far::TopologyLevel &base = refiner->GetLevel(0);
    for (const std::uint64_t key : mesh.sharp_edges) {
        const int a = static_cast<int>(key >> 32), b = static_cast<int>(key & 0xFFFFFFFFu);
        const int edge = a < base.GetNumVertices() && b < base.GetNumVertices()
            ? base.FindEdge(a, b) : -1;
        if (edge >= 0)
            sharp.push_back(edge);
    }
    for (int level = 0; level < levels; ++level) {
        std::vector<int> parts;
        for (const int edge : sharp) {
            const osd::Far::ConstIndexArray children = refiner->GetLevel(level).GetEdgeChildEdges(edge);
            for (int i = 0; i < children.size(); ++i)
                if (children[i] >= 0)
                    parts.push_back(children[i]);
        }
        sharp = std::move(parts);
    }
    for (const int edge : sharp) {
        const osd::Far::ConstIndexArray ends = last.GetEdgeVertices(edge);
        out.sharp_edges.insert(edge_key(ends[0], ends[1]));
    }
    mesh = std::move(out);
}

void apply_smooth_by_angle(RawMesh &mesh, double angle, bool anew)
{
    if (anew) {
        mesh.sharp_edges.clear();
        mesh.face_smooth.clear();
        mesh.smooth_angle = 3.14159265358979323846;
    }
    std::vector<std::array<double, 3>> normals(mesh.faces());
    std::unordered_map<std::uint64_t, int> first_face;
    const double limit = std::cos(std::clamp(angle, 0.0, 3.14159265358979323846));
    for (std::size_t f = 0; f < mesh.faces(); ++f) {
        const int begin = mesh.face_offsets[f], end = mesh.face_offsets[f + 1];
        auto &n = normals[f];
        n = {0, 0, 0};
        const auto vertex = [&](int c) {
            return mesh.corner_verts[static_cast<std::size_t>(c < end ? c : begin)];
        };
        for (int c = begin; c < end; ++c) {
            const Vec3 &a = mesh.positions[static_cast<std::size_t>(vertex(c))];
            const Vec3 &b = mesh.positions[static_cast<std::size_t>(vertex(c + 1))];
            n[0] += (double(a[1]) - b[1]) * (double(a[2]) + b[2]);
            n[1] += (double(a[2]) - b[2]) * (double(a[0]) + b[0]);
            n[2] += (double(a[0]) - b[0]) * (double(a[1]) + b[1]);
        }
        const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length < 1.0e-20)
            continue; /* no area, no side */
        for (double &c : n)
            c /= length;
        for (int c = begin; c < end; ++c) {
            const std::uint64_t key = edge_key(vertex(c), vertex(c + 1));
            const auto [known, added] = first_face.emplace(key, static_cast<int>(f));
            if (added)
                continue;
            const auto &other = normals[static_cast<std::size_t>(known->second)];
            if (n[0] * other[0] + n[1] * other[1] + n[2] * other[2] < limit - 1.0e-7)
                mesh.sharp_edges.insert(key);
        }
    }
}

} // namespace fxm::object3d::blend
