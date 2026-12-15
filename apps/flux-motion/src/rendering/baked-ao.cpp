#include "baked-ao.h"

#include "layer-model.h"
#include "title-data.h"
#include "title-preview-renderer.h"

#include <QImage>
#include <QCoreApplication>
#include <QEventLoop>
#include <QThread>
#include <chrono>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <vector>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <cstdio>
#include <thread>

namespace fxm::baked_ao {
namespace {

constexpr int kAtlasWidth = 1024;
constexpr int kMaxAtlasHeight = 8192;
constexpr int kRaysPerTexel = 48;

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
float length(Vec3 a) { return std::sqrt(dot(a, a)); }
Vec3 normalized(Vec3 a)
{
    const float l = length(a);
    return l > 1.0e-12f ? a * (1.0f / l) : Vec3{0.0f, 0.0f, 1.0f};
}

Vec3 position_of(const extrusion::SideVertex &v) { return {v.x, v.y, v.z}; }
Vec3 normal_of(const extrusion::SideVertex &v)
{
    return {v.normal_x, v.normal_y, v.normal_z};
}

struct Triangle {
    Vec3 a, edge1, edge2;
};

struct Node {
    Vec3 lo, hi;
    int left = -1; /* child index, or -1 for a leaf */
    int right = -1;
    int first = 0; /* leaf: range in the ordered triangle list */
    int count = 0;
};

class Bvh {
public:
    explicit Bvh(std::vector<Triangle> triangles) : triangles_(std::move(triangles))
    {
        order_.resize(triangles_.size());
        for (std::size_t i = 0; i < order_.size(); ++i)
            order_[i] = static_cast<int>(i);
        centres_.resize(triangles_.size());
        for (std::size_t i = 0; i < triangles_.size(); ++i) {
            const Triangle &t = triangles_[i];
            centres_[i] = t.a + (t.edge1 + t.edge2) * (1.0f / 3.0f);
        }
        nodes_.reserve(triangles_.size() / 2 + 2);
        if (!triangles_.empty())
            build(0, static_cast<int>(order_.size()));
    }

    /* Distance to the nearest hit closer than max_t, or a negative value.
     * `skip` is the triangle the ray starts on. */
    float nearest(Vec3 origin, Vec3 dir, float max_t, int skip) const
    {
        if (nodes_.empty())
            return -1.0f;
        const Vec3 inv {1.0f / (std::fabs(dir.x) > 1.0e-9f ? dir.x : 1.0e-9f),
                        1.0f / (std::fabs(dir.y) > 1.0e-9f ? dir.y : 1.0e-9f),
                        1.0f / (std::fabs(dir.z) > 1.0e-9f ? dir.z : 1.0e-9f)};
        float best = max_t;
        bool hit = false;
        int stack[64];
        int top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const Node &node = nodes_[stack[--top]];
            if (!box_hit(node, origin, inv, best))
                continue;
            if (node.left < 0) {
                for (int i = 0; i < node.count; ++i) {
                    const int index = order_[node.first + i];
                    if (index == skip)
                        continue;
                    const float t = triangle_hit(triangles_[index], origin, dir);
                    if (t > 0.0f && t < best) {
                        best = t;
                        hit = true;
                    }
                }
            } else if (top < 62) {
                stack[top++] = node.left;
                stack[top++] = node.right;
            }
        }
        return hit ? best : -1.0f;
    }

private:
    static bool box_hit(const Node &node, Vec3 origin, Vec3 inv, float max_t)
    {
        float t0 = 0.0f, t1 = max_t;
        const float o[3] = {origin.x, origin.y, origin.z};
        const float iv[3] = {inv.x, inv.y, inv.z};
        const float lo[3] = {node.lo.x, node.lo.y, node.lo.z};
        const float hi[3] = {node.hi.x, node.hi.y, node.hi.z};
        for (int axis = 0; axis < 3; ++axis) {
            float near_t = (lo[axis] - o[axis]) * iv[axis];
            float far_t = (hi[axis] - o[axis]) * iv[axis];
            if (near_t > far_t)
                std::swap(near_t, far_t);
            t0 = std::max(t0, near_t);
            t1 = std::min(t1, far_t);
            if (t0 > t1)
                return false;
        }
        return true;
    }

    static float triangle_hit(const Triangle &t, Vec3 origin, Vec3 dir)
    {
        const Vec3 p = cross(dir, t.edge2);
        const float det = dot(t.edge1, p);
        if (std::fabs(det) < 1.0e-12f)
            return -1.0f;
        const float inv = 1.0f / det;
        const Vec3 s = origin - t.a;
        const float u = dot(s, p) * inv;
        if (u < 0.0f || u > 1.0f)
            return -1.0f;
        const Vec3 q = cross(s, t.edge1);
        const float v = dot(dir, q) * inv;
        if (v < 0.0f || u + v > 1.0f)
            return -1.0f;
        return dot(t.edge2, q) * inv;
    }

    int build(int first, int count)
    {
        const int index = static_cast<int>(nodes_.size());
        nodes_.emplace_back();
        Vec3 lo {1.0e30f, 1.0e30f, 1.0e30f};
        Vec3 hi {-1.0e30f, -1.0e30f, -1.0e30f};
        Vec3 clo = lo, chi = hi;
        for (int i = first; i < first + count; ++i) {
            const Triangle &t = triangles_[order_[i]];
            for (const Vec3 &p : {t.a, t.a + t.edge1, t.a + t.edge2}) {
                lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
            }
            const Vec3 c = centres_[order_[i]];
            clo = {std::min(clo.x, c.x), std::min(clo.y, c.y), std::min(clo.z, c.z)};
            chi = {std::max(chi.x, c.x), std::max(chi.y, c.y), std::max(chi.z, c.z)};
        }
        nodes_[index].lo = lo;
        nodes_[index].hi = hi;
        if (count <= 4) {
            nodes_[index].first = first;
            nodes_[index].count = count;
            return index;
        }
        const Vec3 extent = chi - clo;
        const int axis = extent.x >= extent.y && extent.x >= extent.z
            ? 0 : (extent.y >= extent.z ? 1 : 2);
        auto key = [&](int tri) {
            const Vec3 c = centres_[tri];
            return axis == 0 ? c.x : (axis == 1 ? c.y : c.z);
        };
        const int middle = first + count / 2;
        std::nth_element(order_.begin() + first, order_.begin() + middle,
                         order_.begin() + first + count,
                         [&](int a, int b) { return key(a) < key(b); });
        const int left = build(first, middle - first);
        const int right = build(middle, first + count - middle);
        nodes_[index].left = left;
        nodes_[index].right = right;
        return index;
    }

    std::vector<Triangle> triangles_;
    std::vector<int> order_;
    std::vector<Vec3> centres_;
    std::vector<Node> nodes_;
};

double radical_inverse(std::uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<double>(bits) * 2.3283064365386963e-10;
}

std::uint32_t hash32(std::uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

float longest_edge(const extrusion::IndexedMesh &mesh, std::size_t triangle)
{
    const Vec3 a = position_of(mesh.vertices[mesh.indices[triangle * 3]]);
    const Vec3 b = position_of(mesh.vertices[mesh.indices[triangle * 3 + 1]]);
    const Vec3 c = position_of(mesh.vertices[mesh.indices[triangle * 3 + 2]]);
    return std::max({length(b - a), length(c - b), length(a - c)});
}

bool pack(const extrusion::IndexedMesh &mesh, int big_tile, float big_edge,
          Layout &layout)
{
    const std::size_t count = mesh.indices.size() / 3;
    layout.tiles.assign(count, {});
    std::vector<int> big, small;
    for (std::size_t i = 0; i < count; ++i) {
        if (big_tile > 4 && longest_edge(mesh, i) > big_edge)
            big.push_back(static_cast<int>(i));
        else
            small.push_back(static_cast<int>(i));
    }
    int x = 0, y = 0, row = 0;
    auto place = [&](const std::vector<int> &list, int size) {
        if (list.empty())
            return;
        if (x > 0) {
            y += row;
            x = 0;
        }
        row = size;
        for (int triangle : list) {
            if (x + size > kAtlasWidth) {
                y += size;
                x = 0;
            }
            layout.tiles[triangle] = {x, y, size};
            x += size;
        }
    };
    place(big, big_tile);
    place(small, 4);
    const int height = y + row;
    if (height > kMaxAtlasHeight)
        return false;
    layout.width = kAtlasWidth;
    /* Round up to a multiple of 8 so the atlas is never degenerate. */
    layout.height = std::max(8, (height + 7) / 8 * 8);
    return true;
}

std::mutex g_request_mutex;
std::map<std::string, double> g_requests;
std::set<std::string> g_stale;
std::function<void(double)> g_fraction_callback;
std::thread::id g_fraction_thread;
std::map<std::string, std::shared_ptr<const BakedAmbientOcclusion>> g_results;

bool any_keyframes(const AnimatedProperty &property)
{
    return !property.keyframes.empty();
}

} // namespace

Layout build_layout(const extrusion::IndexedMesh &mesh, double radius)
{
    Layout layout;
    if (mesh.vertices.empty() || mesh.indices.size() < 3)
        return layout;
    /* Triangles longer than a quarter of the occlusion distance get 8x8
     * texels, the rest 4x4. */
    const float big_edge = static_cast<float>(std::max(0.5, radius * 0.25));
    if (!pack(mesh, 8, big_edge, layout) && !pack(mesh, 4, big_edge, layout))
        return {};
    return layout;
}

void corner_uv(const Layout &layout, std::size_t triangle, int corner,
               float &u, float &v)
{
    const Layout::Tile &tile = layout.tiles[triangle];
    const float size = static_cast<float>(tile.size);
    const float cx = corner == 1 ? size - 0.5f : 0.5f;
    const float cy = corner == 2 ? size - 0.5f : 0.5f;
    u = (static_cast<float>(tile.x) + cx) / static_cast<float>(layout.width);
    v = (static_cast<float>(tile.y) + cy) / static_cast<float>(layout.height);
}

std::string mesh_signature(const extrusion::IndexedMesh &mesh)
{
    std::uint64_t hash = 1469598103934665603ull;
    auto mix = [&hash](std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    mix(mesh.vertices.size());
    mix(mesh.indices.size());
    for (const extrusion::SideVertex &v : mesh.vertices) {
        mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(
            std::lround(v.x * 32.0f))));
        mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(
            std::lround(v.y * 32.0f))));
        mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(
            std::lround(v.z * 32.0f))));
    }
    for (std::uint32_t index : mesh.indices)
        mix(index);
    static const char digits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 0; i < 16; ++i)
        text[15 - i] = digits[(hash >> (i * 4)) & 0xF];
    return text;
}

double radius_for(double extrusion_depth, double canvas_radius_px)
{
    /* The authored radius, but never so small that it misses the walls of a
     * deep solid. */
    return std::max({canvas_radius_px, extrusion_depth * 0.75, 4.0});
}

std::shared_ptr<const BakedAmbientOcclusion> bake(
    const extrusion::IndexedMesh &mesh, double radius)
{
    const std::size_t triangle_count = mesh.indices.size() / 3;
    if (triangle_count == 0 || radius <= 0.0)
        return nullptr;
    const Layout layout = build_layout(mesh, radius);
    if (!layout.valid())
        return nullptr;

    std::vector<Triangle> triangles(triangle_count);
    for (std::size_t i = 0; i < triangle_count; ++i) {
        const Vec3 a = position_of(mesh.vertices[mesh.indices[i * 3]]);
        const Vec3 b = position_of(mesh.vertices[mesh.indices[i * 3 + 1]]);
        const Vec3 c = position_of(mesh.vertices[mesh.indices[i * 3 + 2]]);
        triangles[i] = {a, b - a, c - a};
    }
    const Bvh bvh(triangles);

    auto result = std::make_shared<BakedAmbientOcclusion>();
    result->width = layout.width;
    result->height = layout.height;
    result->texels.assign(static_cast<std::size_t>(layout.width) *
                              layout.height, 255);
    result->signature = mesh_signature(mesh);
    result->radius = radius;

    const float max_distance = static_cast<float>(radius);
    const float origin_lift = std::max(0.02f, max_distance * 0.002f);

    std::atomic<std::size_t> next {0};
    const bool report = g_fraction_callback &&
        g_fraction_thread == std::this_thread::get_id();
    auto work = [&]() {
        const bool main_thread = report &&
            g_fraction_thread == std::this_thread::get_id();
        constexpr std::size_t kChunk = 64;
        for (;;) {
            const std::size_t begin = next.fetch_add(kChunk);
            if (begin >= triangle_count)
                return;
            const std::size_t end = std::min(triangle_count, begin + kChunk);
            if (main_thread)
                g_fraction_callback(std::min(1.0, static_cast<double>(begin) /
                                                      static_cast<double>(triangle_count)));
            for (std::size_t t = begin; t < end; ++t) {
                const extrusion::SideVertex &va = mesh.vertices[mesh.indices[t * 3]];
                const extrusion::SideVertex &vb = mesh.vertices[mesh.indices[t * 3 + 1]];
                const extrusion::SideVertex &vc = mesh.vertices[mesh.indices[t * 3 + 2]];
                const Vec3 pa = position_of(va), pb = position_of(vb),
                           pc = position_of(vc);
                const Vec3 na = normal_of(va), nb = normal_of(vb),
                           nc = normal_of(vc);
                const Vec3 face = cross(pb - pa, pc - pa);
                const bool degenerate = dot(face, face) < 1.0e-14f;
                const Vec3 face_normal = normalized(face);
                const Layout::Tile &tile = layout.tiles[t];
                const int size = tile.size;
                for (int j = 0; j < size; ++j) {
                    for (int i = 0; i < size; ++i) {
                        float u = static_cast<float>(i) / (size - 1);
                        float v = static_cast<float>(j) / (size - 1);
                        if (u + v > 1.0f) {
                            const float sum = u + v;
                            u /= sum;
                            v /= sum;
                        }
                        const float w = 1.0f - u - v;
                        const Vec3 point = pa * w + pb * u + pc * v;
                        Vec3 normal = na * w + nb * u + nc * v;
                        if (dot(normal, normal) < 0.25f)
                            normal = face_normal;
                        normal = normalized(normal);
                        float visibility = 1.0f;
                        if (!degenerate) {
                            const Vec3 helper = std::fabs(normal.z) < 0.9f
                                ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
                            const Vec3 tangent = normalized(cross(helper, normal));
                            const Vec3 bitangent = cross(normal, tangent);
                            const std::uint32_t seed = hash32(
                                static_cast<std::uint32_t>(t) * 31u +
                                static_cast<std::uint32_t>(j * size + i));
                            const double turn = seed * 2.3283064365386963e-10;
                            const Vec3 origin = point + normal * origin_lift;
                            float occluded = 0.0f;
                            for (int r = 0; r < kRaysPerTexel; ++r) {
                                const double e1 = (r + 0.5) / kRaysPerTexel;
                                const double e2 = std::fmod(
                                    radical_inverse(static_cast<std::uint32_t>(r)) +
                                        turn, 1.0);
                                const double radial = std::sqrt(e1);
                                const double angle = 6.283185307179586 * e2;
                                const float x = static_cast<float>(radial * std::cos(angle));
                                const float y = static_cast<float>(radial * std::sin(angle));
                                /* Keep grazing rays off the neighbouring facets
                                 * of a curved surface. */
                                const float z = std::max(0.12f, static_cast<float>(
                                    std::sqrt(std::max(0.0, 1.0 - e1))));
                                const Vec3 dir = normalized(
                                    tangent * x + bitangent * y + normal * z);
                                const float hit = bvh.nearest(
                                    origin, dir, max_distance,
                                    static_cast<int>(t));
                                if (hit > 0.0f)
                                    occluded += 1.0f - hit / max_distance;
                            }
                            visibility = std::clamp(
                                1.0f - occluded / kRaysPerTexel, 0.0f, 1.0f);
                        }
                        result->texels[static_cast<std::size_t>(tile.y + j) *
                                           layout.width + tile.x + i] =
                            static_cast<std::uint8_t>(
                                std::lround(visibility * 255.0f));
                    }
                }
            }
        }
    };
    const unsigned workers = std::clamp(
        std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> threads;
    for (unsigned i = 1; i < workers; ++i)
        threads.emplace_back(work);
    work();
    for (std::thread &thread : threads)
        thread.join();
    return result;
}

std::shared_ptr<const BakedAmbientOcclusion> matching_atlas(
    const Layer &layer, const extrusion::IndexedMesh &mesh)
{
    const auto &atlas = layer.baked_ambient_occlusion;
    if (!atlas || !atlas->valid() || mesh.vertices.empty())
        return nullptr;
    if (atlas->signature != mesh_signature(mesh))
        return nullptr;
    const Layout layout = build_layout(mesh, atlas->radius);
    if (!layout.valid() || layout.width != atlas->width ||
        layout.height != atlas->height)
        return nullptr;
    return atlas;
}

bool layer_geometry_is_animated(const Layer &layer)
{
    if (layer.type != LayerType::Shape && layer.type != LayerType::Text &&
        layer.type != LayerType::Object3D)
        return true;
    if (layer.size.is_animated() || layer.origin_prop.is_animated() ||
        any_keyframes(layer.geometry_extrusion_depth) ||
        any_keyframes(layer.geometry_bevel_depth) ||
        any_keyframes(layer.stroke_width_prop) ||
        any_keyframes(layer.stroke_offset_prop))
        return true;
    if (layer.type == LayerType::Text) {
        const bool animated_glyphs = std::any_of(
            layer.text_animators.animators.begin(),
            layer.text_animators.animators.end(),
            [](const TextAnimator &animator) { return animator.enabled; });
        if (animated_glyphs ||
            any_keyframes(layer.font_size_prop) ||
            any_keyframes(layer.char_tracking_prop) ||
            any_keyframes(layer.char_scale_x_prop) ||
            any_keyframes(layer.char_scale_y_prop) ||
            any_keyframes(layer.baseline_shift_prop) ||
            !layer.text_path_layer_id.empty())
            return true;
    }
    return false;
}

bool layer_is_bakeable_solid(const Layer &layer)
{
    if (layer.type == LayerType::Object3D)
        return layer.geometry_extrusion_depth.evaluate(0.0) > 0.001 &&
               !layer_geometry_is_animated(layer);
    return layer.geometry_extrusion_enabled &&
           layer.dimension_mode == LayerDimensionMode::ThreeD &&
           (layer.type == LayerType::Shape || layer.type == LayerType::Text) &&
           !layer_geometry_is_animated(layer);
}

void request_bake(const std::string &layer_id, double canvas_radius_px)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    g_requests[layer_id] = canvas_radius_px;
    g_results.erase(layer_id);
}

bool bake_requested(const std::string &layer_id, double *canvas_radius_px)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    const auto found = g_requests.find(layer_id);
    if (found == g_requests.end())
        return false;
    if (canvas_radius_px)
        *canvas_radius_px = found->second;
    return true;
}

void store_result(const std::string &layer_id,
                  std::shared_ptr<const BakedAmbientOcclusion> result)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    g_requests.erase(layer_id);
    g_stale.erase(layer_id);
    if (result)
        g_results[layer_id] = std::move(result);
}

std::shared_ptr<const BakedAmbientOcclusion> take_result(
    const std::string &layer_id)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    const auto found = g_results.find(layer_id);
    if (found == g_results.end())
        return nullptr;
    auto result = found->second;
    g_results.erase(found);
    return result;
}

void mark_stale(const std::string &layer_id)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    g_stale.insert(layer_id);
}

bool is_stale(const std::string &layer_id)
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    return g_stale.count(layer_id) != 0;
}

BakeResult bake_pending(Title &title, double canvas_radius_px,
                        const BakeOptions &options)
{
    static std::atomic<std::uint64_t> next_revision {std::uint64_t(1) << 61};
    BakeResult result;
    std::vector<std::shared_ptr<Layer>> queue;
    for (const std::shared_ptr<Layer> &layer : title.layers) {
        if (!layer)
            continue;
        const bool eligible_type = layer->type == LayerType::Object3D ||
            ((layer->type == LayerType::Shape ||
              layer->type == LayerType::Text) &&
             layer->geometry_extrusion_enabled &&
             layer->dimension_mode == LayerDimensionMode::ThreeD);
        if (!eligible_type)
            continue;
        if (!options.all_solid_layers && !layer->geometry_bake_ambient_occlusion)
            continue;
        if (layer_geometry_is_animated(*layer)) {
            ++result.skipped_animated;
            continue;
        }
        const bool current = layer->baked_ambient_occlusion &&
            layer->baked_ambient_occlusion->valid() && !is_stale(layer->id);
        if (current && !options.force)
            continue;
        queue.push_back(layer);
    }
    const int count = static_cast<int>(queue.size());
    for (int index = 0; index < count; ++index) {
        const std::shared_ptr<Layer> &layer = queue[static_cast<std::size_t>(index)];
        if (options.progress) {
            options.progress(index, count, 0.0, layer->name);
            g_fraction_thread = std::this_thread::get_id();
            g_fraction_callback = [&](double fraction) {
                options.progress(index, count, fraction, layer->name);
            };
        }
        const double half = std::max(0.0, layer->out_time - layer->in_time) * 0.5;
        const double time = std::clamp(layer->in_time + std::min(0.05, half),
                                       0.0, std::max(0.0, title.duration));
        request_bake(layer->id, canvas_radius_px);
        /* The first draws of a session can be deferred while its shaders
         * compile, so draw again until the renderer has answered. */
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(60);
        int attempts = 0;
        while (bake_requested(layer->id, nullptr) &&
               std::chrono::steady_clock::now() < deadline) {
            render_title_to_image(title, time, next_revision.fetch_add(1));
            if (!bake_requested(layer->id, nullptr))
                break;
            /* Shader compilation reports back through the event loop. */
            if (++attempts > 3)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(15);
        }
        g_fraction_callback = nullptr;
        std::shared_ptr<const BakedAmbientOcclusion> baked = take_result(layer->id);
        /* A layer that was never drawn left its request unanswered. */
        store_result(layer->id, nullptr);
        if (baked) {
            layer->baked_ambient_occlusion = std::move(baked);
            if (options.all_solid_layers)
                layer->geometry_bake_ambient_occlusion = true;
            ++result.baked;
        } else {
            ++result.not_drawn;
        }
        if (options.progress)
            options.progress(index, count, 1.0, layer->name);
    }
    return result;
}

bool bake_pending(Title &title, double canvas_radius_px)
{
    return bake_pending(title, canvas_radius_px, BakeOptions{}).baked > 0;
}

void clear_requests()
{
    std::lock_guard<std::mutex> lock(g_request_mutex);
    g_stale.clear();
    g_requests.clear();
    g_results.clear();
}

} // namespace fxm::baked_ao
