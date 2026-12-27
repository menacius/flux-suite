#include "object3d-mesh.h"

#include "blend-file.h"
#include "model-package.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <atomic>
#include <sstream>
#include <unordered_map>

namespace fxm::object3d {
namespace {

constexpr double kPi = 3.14159265358979323846;
/* Larger models are refused rather than stalling the renderer. */
constexpr std::size_t kMaxObjTriangles = 4000000;

struct V3 {
    double x = 0.0, y = 0.0, z = 0.0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
V3 normalized(V3 a, V3 fallback = {0.0, 0.0, -1.0})
{
    const double length = std::sqrt(dot(a, a));
    return length > 1.0e-12 ? a * (1.0 / length) : fallback;
}

/* Builds in a "canonical" frame whose +Y is the primitive's height axis
 * (mathematical, up), then turns it into title space. All three turns are
 * rotations, so the surface keeps its orientation. */
V3 canonical_to_title(V3 c, int axis)
{
    switch (axis) {
    case 0: return {c.y, -c.x, c.z};  /* up -> +X */
    case 2: return {c.x, c.z, -c.y};  /* up -> towards the camera (-Z) */
    default: return {c.x, -c.y, -c.z}; /* up -> screen up (-Y) */
    }
}

class Builder {
public:
    explicit Builder(int axis) : axis_(axis) {}

    std::uint32_t vertex(V3 p, V3 n, double u, double v)
    {
        const V3 tp = canonical_to_title(p, axis_);
        const V3 tn = normalized(canonical_to_title(n, axis_));
        Vertex out;
        out.x = static_cast<float>(tp.x);
        out.y = static_cast<float>(tp.y);
        out.z = static_cast<float>(tp.z);
        out.nx = static_cast<float>(tn.x);
        out.ny = static_cast<float>(tn.y);
        out.nz = static_cast<float>(tn.z);
        out.u = static_cast<float>(u);
        out.v = static_cast<float>(v);
        mesh.vertices.push_back(out);
        return static_cast<std::uint32_t>(mesh.vertices.size() - 1);
    }
    void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c)
    {
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
        mesh.indices.push_back(c);
    }
    /* A flat polygon of a convex solid centred on the origin: the normal
     * points away from the centre. */
    void flat_polygon(const std::vector<V3> &points,
                      const std::vector<std::array<double, 2>> &uvs)
    {
        if (points.size() < 3)
            return;
        V3 normal = cross(points[1] - points[0], points[2] - points[0]);
        V3 centroid;
        for (const V3 &p : points)
            centroid = centroid + p;
        centroid = centroid * (1.0 / static_cast<double>(points.size()));
        if (dot(normal, centroid) < 0.0)
            normal = normal * -1.0;
        normal = normalized(normal);
        const std::uint32_t first = static_cast<std::uint32_t>(mesh.vertices.size());
        for (std::size_t i = 0; i < points.size(); ++i)
            vertex(points[i], normal, uvs[i][0], uvs[i][1]);
        for (std::size_t i = 1; i + 1 < points.size(); ++i)
            triangle(first, first + static_cast<std::uint32_t>(i),
                     first + static_cast<std::uint32_t>(i + 1));
    }

    Mesh mesh;

private:
    int axis_ = 1;
};

/* Angle around the height axis: u = 0.5 faces the camera and grows to the
 * right as seen from it, so the seam is at the back. */
V3 ring_direction(double u)
{
    const double theta = 2.0 * kPi * u;
    return {-std::sin(theta), 0.0, -std::cos(theta)};
}

void build_cube(Builder &b)
{
    /* Each face shows the whole fill, upright as seen from outside. Built in
     * title space directly (the cube has no height axis). */
    struct Face { V3 n; V3 right; V3 down; };
    const Face faces[] = {
        {{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},   /* front */
        {{0, 0, 1}, {-1, 0, 0}, {0, 1, 0}},   /* back */
        {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}},    /* right */
        {{-1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  /* left */
        {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}},  /* top, front edge at the bottom */
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},    /* bottom */
    };
    for (const Face &face : faces) {
        const V3 c = face.n * 0.5;
        const std::array<std::array<double, 2>, 4> uv {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        const std::uint32_t first = static_cast<std::uint32_t>(b.mesh.vertices.size());
        for (const auto &corner : uv) {
            const V3 p = c + face.right * (corner[0] - 0.5) + face.down * (corner[1] - 0.5);
            Vertex out;
            out.x = static_cast<float>(p.x);
            out.y = static_cast<float>(p.y);
            out.z = static_cast<float>(p.z);
            out.nx = static_cast<float>(face.n.x);
            out.ny = static_cast<float>(face.n.y);
            out.nz = static_cast<float>(face.n.z);
            out.u = static_cast<float>(corner[0]);
            out.v = static_cast<float>(corner[1]);
            b.mesh.vertices.push_back(out);
        }
        b.triangle(first, first + 1, first + 2);
        b.triangle(first, first + 2, first + 3);
    }
}

void build_sphere(Builder &b, int segments)
{
    const int sectors = std::max(3, segments);
    const int rings = std::max(2, segments / 2);
    for (int i = 0; i <= rings; ++i) {
        const double v = static_cast<double>(i) / rings;
        const double phi = kPi * v;
        const double y = 0.5 * std::cos(phi);
        const double r = 0.5 * std::sin(phi);
        for (int j = 0; j <= sectors; ++j) {
            const double u = static_cast<double>(j) / sectors;
            const V3 d = ring_direction(u);
            const V3 p {d.x * r, y, d.z * r};
            b.vertex(p, p * 2.0, u, v);
        }
    }
    const int stride = sectors + 1;
    for (int i = 0; i < rings; ++i) {
        for (int j = 0; j < sectors; ++j) {
            const auto a = static_cast<std::uint32_t>(i * stride + j);
            const auto c = static_cast<std::uint32_t>((i + 1) * stride + j);
            if (i != 0)
                b.triangle(a, c, a + 1);
            if (i != rings - 1)
                b.triangle(a + 1, c, c + 1);
        }
    }
}

/* A disc at height y facing up (+1) or down (-1), mapped as seen from that
 * side with the camera-facing edge at the bottom. */
void build_cap(Builder &b, int sectors, double y, double facing)
{
    const V3 n {0.0, facing, 0.0};
    const std::uint32_t centre = b.vertex({0.0, y, 0.0}, n, 0.5, 0.5);
    const std::uint32_t first = static_cast<std::uint32_t>(b.mesh.vertices.size());
    for (int j = 0; j <= sectors; ++j) {
        const V3 d = ring_direction(static_cast<double>(j) / sectors);
        const V3 p {d.x * 0.5, y, d.z * 0.5};
        b.vertex(p, n, 0.5 + p.x, facing > 0.0 ? 0.5 + p.z : 0.5 - p.z);
    }
    for (int j = 0; j < sectors; ++j)
        b.triangle(centre, first + static_cast<std::uint32_t>(j),
                   first + static_cast<std::uint32_t>(j + 1));
}

/* Side of a cylinder or (top_radius 0) a cone, without caps. */
void build_round_side(Builder &b, int segments, double top_radius)
{
    const int sectors = std::max(3, segments);
    const double bottom_radius = 0.5;
    /* Slope of the side: the normal leans up by (r_bottom - r_top) / height. */
    const double lean = bottom_radius - top_radius;
    const std::uint32_t first = static_cast<std::uint32_t>(b.mesh.vertices.size());
    for (int row = 0; row < 2; ++row) {
        const double y = row == 0 ? 0.5 : -0.5;
        const double r = row == 0 ? top_radius : bottom_radius;
        for (int j = 0; j <= sectors; ++j) {
            /* The apex of a cone takes the middle of its sector, so each
             * triangle of the side is shaded evenly around it. */
            const double u = (row == 0 && top_radius <= 0.0 && j < sectors)
                ? (j + 0.5) / sectors
                : static_cast<double>(j) / sectors;
            const V3 d = ring_direction(u);
            b.vertex({d.x * r, y, d.z * r}, {d.x, lean, d.z},
                     static_cast<double>(j) / sectors, row == 0 ? 0.0 : 1.0);
        }
    }
    const int stride = sectors + 1;
    for (int j = 0; j < sectors; ++j) {
        const auto top = first + static_cast<std::uint32_t>(j);
        const auto bottom = first + static_cast<std::uint32_t>(stride + j);
        if (top_radius > 0.0) {
            b.triangle(top, bottom, top + 1);
            b.triangle(top + 1, bottom, bottom + 1);
        } else {
            b.triangle(top, bottom, bottom + 1); /* apex, base edge */
        }
    }
}

void build_pyramid(Builder &b)
{
    const V3 apex {0.0, 0.5, 0.0};
    /* Base corners seen from above, starting front left (front = +Z here,
     * which faces the camera). */
    const V3 fl {-0.5, -0.5, 0.5}, fr {0.5, -0.5, 0.5};
    const V3 br {0.5, -0.5, -0.5}, bl {-0.5, -0.5, -0.5};
    const std::array<std::array<V3, 2>, 4> sides {{{fl, fr}, {fr, br}, {br, bl}, {bl, fl}}};
    for (const auto &side : sides)
        b.flat_polygon({apex, side[0], side[1]}, {{0.5, 0.0}, {0.0, 1.0}, {1.0, 1.0}});
    b.flat_polygon({fl, bl, br, fr},
                   {{0.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}, {1.0, 0.0}});
}

void build_torus(Builder &b, int segments, double thickness_percent)
{
    const int major = std::max(3, segments);
    const int minor = std::max(3, segments / 2);
    const double tube = 0.5 * std::clamp(thickness_percent, 5.0, 95.0) / 100.0;
    const double centre = 0.5 - tube;
    for (int j = 0; j <= major; ++j) {
        const double u = static_cast<double>(j) / major;
        const V3 d = ring_direction(u);
        for (int i = 0; i <= minor; ++i) {
            const double v = static_cast<double>(i) / minor;
            /* v = 0 is the top of the tube, then the outside, the bottom
             * and the inside. */
            const double phi = 2.0 * kPi * v;
            const V3 n = d * std::sin(phi) + V3 {0.0, std::cos(phi), 0.0};
            b.vertex(d * centre + n * tube, n, u, v);
        }
    }
    const int stride = minor + 1;
    for (int j = 0; j < major; ++j) {
        for (int i = 0; i < minor; ++i) {
            const auto a = static_cast<std::uint32_t>(j * stride + i);
            const auto c = static_cast<std::uint32_t>((j + 1) * stride + i);
            b.triangle(a, c, a + 1);
            b.triangle(a + 1, c, c + 1);
        }
    }
}

void build_plane(Builder &b)
{
    const V3 n {0.0, 1.0, 0.0};
    const auto a = b.vertex({-0.5, 0.0, -0.5}, n, 0.0, 0.0);
    const auto c = b.vertex({0.5, 0.0, -0.5}, n, 1.0, 0.0);
    const auto d = b.vertex({0.5, 0.0, 0.5}, n, 1.0, 1.0);
    const auto e = b.vertex({-0.5, 0.0, 0.5}, n, 0.0, 1.0);
    b.triangle(a, c, d);
    b.triangle(a, d, e);
}

/* A screen around the vertical axis, hollow towards the camera, 1 wide. */
struct CurvedScreen {
    double half;   /* of its angle */
    double inner;  /* radius of the picture */
    double outer;  /* of the back */
    double nearest, farthest; /* from the axis, away from the camera */

    explicit CurvedScreen(double arc_degrees)
    {
        constexpr double kThickness = 0.012;
        half = std::clamp(arc_degrees, kMinObject3DArcAngle, kMaxObject3DArcAngle) * kPi / 360.0;
        outer = 0.5 / (half < kPi * 0.5 ? std::sin(half) : 1.0);
        inner = outer - kThickness;
        farthest = outer;
        nearest = std::cos(half) * (half < kPi * 0.5 ? inner : outer);
    }
};

/* The picture is on the hollow side, uv 0..1 along the curve. The back and the
 * edges have no part of it: their uv is far outside. */
void build_curved_screen(Builder &b, int segments, double arc_degrees)
{
    constexpr double kNoPicture = -1000.0;
    const CurvedScreen shape(arc_degrees);
    const auto at = [&](double u, double radius, double y) {
        const double angle = (u * 2.0 - 1.0) * shape.half;
        return V3{std::sin(angle) * radius, y, -std::cos(angle) * radius};
    };
    const auto quad = [&](std::uint32_t p, std::uint32_t q, std::uint32_t r, std::uint32_t s) {
        b.triangle(p, q, r);
        b.triangle(p, r, s);
    };
    const auto plain = [&](V3 p, V3 n) { return b.vertex(p, n, kNoPicture, kNoPicture); };
    for (int i = 0; i < segments; ++i) {
        const double u0 = double(i) / segments, u1 = double(i + 1) / segments;
        const V3 out0 = normalized(at(u0, 1.0, 0.0)), out1 = normalized(at(u1, 1.0, 0.0));
        const V3 in0 = out0 * -1.0, in1 = out1 * -1.0;
        quad(b.vertex(at(u0, shape.inner, 0.5), in0, u0, 0.0),
             b.vertex(at(u1, shape.inner, 0.5), in1, u1, 0.0),
             b.vertex(at(u1, shape.inner, -0.5), in1, u1, 1.0),
             b.vertex(at(u0, shape.inner, -0.5), in0, u0, 1.0));
        quad(plain(at(u1, shape.outer, 0.5), out1), plain(at(u0, shape.outer, 0.5), out0),
             plain(at(u0, shape.outer, -0.5), out0), plain(at(u1, shape.outer, -0.5), out1));
        for (const double y : {0.5, -0.5}) {
            const V3 n{0.0, y * 2.0, 0.0};
            quad(plain(at(u0, shape.inner, y), n), plain(at(u0, shape.outer, y), n),
                 plain(at(u1, shape.outer, y), n), plain(at(u1, shape.inner, y), n));
        }
    }
    for (const double u : {0.0, 1.0}) {
        const double angle = (u * 2.0 - 1.0) * shape.half;
        const V3 n = V3{std::cos(angle), 0.0, std::sin(angle)} * (u * 2.0 - 1.0);
        quad(plain(at(u, shape.inner, 0.5), n), plain(at(u, shape.outer, 0.5), n),
             plain(at(u, shape.outer, -0.5), n), plain(at(u, shape.inner, -0.5), n));
    }
}

/* Stretches the mesh so its bounds fill the unit box. A flat axis stays
 * flat. Normals follow the inverse scale. */
void fit_unit_box(Mesh &mesh, double *size = nullptr)
{
    if (mesh.vertices.empty())
        return;
    std::array<double, 3> lo {1e300, 1e300, 1e300}, hi {-1e300, -1e300, -1e300};
    for (const Vertex &v : mesh.vertices) {
        const double p[3] = {v.x, v.y, v.z};
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
    }
    std::array<double, 3> extent {}, centre {};
    for (int i = 0; i < 3; ++i) {
        extent[i] = hi[i] - lo[i];
        centre[i] = (hi[i] + lo[i]) * 0.5;
        if (size)
            size[i] = extent[i];
    }
    for (Vertex &v : mesh.vertices) {
        float *p[3] = {&v.x, &v.y, &v.z};
        float *n[3] = {&v.nx, &v.ny, &v.nz};
        V3 normal;
        double *nn[3] = {&normal.x, &normal.y, &normal.z};
        for (int i = 0; i < 3; ++i) {
            if (extent[i] > 1.0e-9) {
                *p[i] = static_cast<float>((*p[i] - centre[i]) / extent[i]);
                *nn[i] = *n[i] * extent[i];
            } else {
                *p[i] = 0.0f;
                *nn[i] = *n[i];
            }
        }
        normal = normalized(normal);
        v.nx = static_cast<float>(normal.x);
        v.ny = static_cast<float>(normal.y);
        v.nz = static_cast<float>(normal.z);
    }
}

/* Every triangle gets its own corners with the triangle's normal. */
void flatten(Mesh &mesh)
{
    Mesh flat;
    flat.vertices.reserve(mesh.indices.size());
    flat.indices.reserve(mesh.indices.size());
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const Vertex corners[3] = {mesh.vertices[mesh.indices[t]],
                                   mesh.vertices[mesh.indices[t + 1]],
                                   mesh.vertices[mesh.indices[t + 2]]};
        const V3 p0 {corners[0].x, corners[0].y, corners[0].z};
        const V3 p1 {corners[1].x, corners[1].y, corners[1].z};
        const V3 p2 {corners[2].x, corners[2].y, corners[2].z};
        V3 n = cross(p1 - p0, p2 - p0);
        const V3 smooth {corners[0].nx + corners[1].nx + corners[2].nx,
                         corners[0].ny + corners[1].ny + corners[2].ny,
                         corners[0].nz + corners[1].nz + corners[2].nz};
        if (dot(n, smooth) < 0.0)
            n = n * -1.0;
        n = normalized(n, normalized(smooth));
        for (Vertex corner : corners) {
            corner.nx = static_cast<float>(n.x);
            corner.ny = static_cast<float>(n.y);
            corner.nz = static_cast<float>(n.z);
            flat.vertices.push_back(corner);
            flat.indices.push_back(static_cast<std::uint32_t>(flat.vertices.size() - 1));
        }
    }
    mesh = std::move(flat);
}

/* ---- OBJ ---- */

struct ObjCorner {
    int v = -1, t = -1, n = -1;
};

struct ObjData {
    /* Material of each triangle, an index into info.materials; -1 none. */
    std::vector<int> triangle_material;
    std::vector<V3> positions; /* title axes */
    std::vector<std::array<double, 2>> uvs;
    std::vector<V3> normals;   /* title axes */
    std::vector<ObjCorner> corners; /* three per triangle */
    ModelInfo info;
    /* What the parse depended on beyond the OBJ itself: map files the MTL
     * named that did not exist then, and the MTL files read (path, stamp).
     * A cached parse is stale when one of them changes. */
    std::vector<std::string> missing_maps;
    std::vector<std::pair<std::string, std::string>> mtl_stamps;
    std::uint64_t generation = 0;
};

struct ParseNotes {
    std::vector<std::string> missing_maps;
    std::vector<std::pair<std::string, std::string>> mtl_stamps;
};
thread_local ParseNotes *g_parse_notes = nullptr;

std::string file_stamp(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() ? std::to_string(info.size()) + '|' +
                               std::to_string(info.lastModified().toMSecsSinceEpoch())
                         : std::string("absent");
}

/* Reads a whole file through Qt, so paths with any characters open on
 * Windows, and hands it out line by line. */
class LineReader {
public:
    explicit LineReader(const QString &path)
    {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            data_ = file.readAll();
            ok_ = true;
        }
    }
    bool ok() const { return ok_; }
    bool next(std::string &line)
    {
        if (pos_ >= data_.size())
            return false;
        qsizetype end = data_.indexOf(char(10), pos_);
        if (end < 0)
            end = data_.size();
        line.assign(data_.constData() + pos_, static_cast<std::size_t>(end - pos_));
        if (!line.empty() && line.back() == char(13))
            line.pop_back();
        pos_ = end + 1;
        return true;
    }

private:
    QByteArray data_;
    qsizetype pos_ = 0;
    bool ok_ = false;
};

std::string trim(const std::string &text)
{
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos)
        return {};
    const auto end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

/* OBJ indices count from 1; negative ones count back from the end. */
int resolve_index(long value, std::size_t count)
{
    if (value > 0 && static_cast<std::size_t>(value) <= count)
        return static_cast<int>(value - 1);
    if (value < 0 && static_cast<std::size_t>(-value) <= count)
        return static_cast<int>(static_cast<long>(count) + value);
    return -1;
}

std::uint8_t colour_channel(double value)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

/* The file of a map line, after options such as -s, -o or -bm. Fills
 * bump_multiplier from -bm. Empty when the file does not exist. */
std::string map_file(std::istringstream &words, const QDir &dir,
                     double *bump_multiplier = nullptr)
{
    std::string rest;
    std::getline(words, rest);
    rest = trim(rest);
    while (!rest.empty() && rest[0] == '-') {
        std::istringstream option(rest);
        std::string name;
        option >> name;
        const int values = name == "-s" || name == "-o" || name == "-t" ? 3
                         : name == "-mm" ? 2 : 1;
        for (int i = 0; i < values; ++i) {
            std::string value;
            option >> value;
            if (name == "-bm" && bump_multiplier && i == 0)
                *bump_multiplier = std::strtod(value.c_str(), nullptr);
        }
        std::getline(option, rest);
        rest = trim(rest);
    }
    if (rest.empty())
        return {};
    const QString file = QString::fromUtf8(rest.c_str()).replace('\\', '/');
    const QString absolute = QFileInfo(file).isAbsolute()
        ? file : dir.absoluteFilePath(file);
    if (!QFileInfo::exists(absolute)) {
        if (g_parse_notes)
            g_parse_notes->missing_maps.push_back(absolute.toStdString());
        return {};
    }
    return QDir::toNativeSeparators(absolute).toStdString();
}

/* Bump lines name either a height map or a tangent-space normal map. Only
 * the second can be used; it is mostly blue-violet around (0.5, 0.5, 1). */
bool looks_like_normal_map(const std::string &path)
{
    QImageReader reader(QString::fromUtf8(path.c_str()));
    const QSize size = reader.size();
    if (size.isValid())
        reader.setScaledSize(size.scaled(32, 32, Qt::KeepAspectRatio));
    const QImage image = reader.read().convertToFormat(QImage::Format_RGB32);
    if (image.isNull())
        return false;
    double r = 0.0, g = 0.0, b = 0.0;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            r += qRed(row[x]);
            g += qGreen(row[x]);
            b += qBlue(row[x]);
        }
    }
    const double count = static_cast<double>(image.width()) * image.height();
    r /= count;
    g /= count;
    b /= count;
    return b > 170.0 && std::abs(r - 128.0) < 60.0 &&
           std::abs(g - 128.0) < 60.0 && b > r + 30.0 && b > g + 30.0;
}

std::uint32_t read_colour(std::istringstream &words)
{
    double r = 1.0, g = 1.0, b = 1.0;
    words >> r;
    if (!(words >> g >> b))
        g = b = r; /* one value is grey */
    return 0xFF000000u |
        (static_cast<std::uint32_t>(colour_channel(r)) << 16) |
        (static_cast<std::uint32_t>(colour_channel(g)) << 8) |
        colour_channel(b);
}

double read_number(std::istringstream &words, double fallback)
{
    double value = fallback;
    words >> value;
    return std::isfinite(value) ? value : fallback;
}

/* Reads every material of an MTL library. Returns the first name. */
std::string read_mtl(const QString &mtl_path,
                     std::unordered_map<std::string, ModelMaterial> &materials)
{
    if (g_parse_notes)
        g_parse_notes->mtl_stamps.emplace_back(mtl_path.toStdString(), file_stamp(mtl_path));
    LineReader in(mtl_path);
    if (!in.ok())
        return {};
    const QDir dir = QFileInfo(mtl_path).absoluteDir();
    std::string line, first_name;
    ModelMaterial *target = nullptr;
    bool roughness_from_pr = false;
    while (in.next(line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream words(line);
        std::string keyword;
        words >> keyword;
        if (keyword == "newmtl") {
            std::string name;
            std::getline(words, name);
            name = trim(name);
            if (first_name.empty())
                first_name = name;
            target = &materials[name]; /* references survive rehashing */
            *target = ModelMaterial {};
            target->has_material = true;
            target->material_name = name;
            roughness_from_pr = false;
            continue;
        }
        if (!target)
            continue;
        ModelMaterial &info = *target;
        if (keyword == "Kd") {
            info.has_diffuse_color = true;
            info.diffuse_color = read_colour(words);
        } else if (keyword == "map_Kd") {
            info.diffuse_map = map_file(words, dir);
        } else if (keyword == "Ks") {
            const std::uint32_t ks = read_colour(words);
            info.has_specular = true;
            info.specular = std::clamp(
                (((ks >> 16) & 0xFFu) + ((ks >> 8) & 0xFFu) + (ks & 0xFFu)) /
                    (3.0 * 255.0), 0.0, 1.0);
        } else if (keyword == "map_Ks") {
            info.specular_map = map_file(words, dir);
        } else if (keyword == "Pr") {
            info.has_roughness = true;
            roughness_from_pr = true;
            info.roughness = std::clamp(read_number(words, 0.5), 0.02, 1.0);
        } else if (keyword == "Ns" && !roughness_from_pr) {
            /* Shininess 0-1000, as Blender writes it from the roughness. */
            const double ns = std::clamp(read_number(words, 250.0), 0.0, 1000.0);
            info.has_roughness = true;
            info.roughness = std::clamp(1.0 - std::sqrt(ns / 1000.0), 0.02, 1.0);
        } else if (keyword == "map_Pr") {
            info.roughness_map = map_file(words, dir);
        } else if (keyword == "Pm") {
            info.has_metallic = true;
            info.metallic = std::clamp(read_number(words, 0.0), 0.0, 1.0);
        } else if (keyword == "map_Pm") {
            info.metallic_map = map_file(words, dir);
        } else if (keyword == "norm" || keyword == "map_Bump" ||
                   keyword == "map_bump" || keyword == "bump") {
            double strength = 1.0;
            const std::string file = map_file(words, dir, &strength);
            if (!file.empty() && (info.normal_map.empty() || keyword == "norm") &&
                (keyword == "norm" || looks_like_normal_map(file))) {
                info.normal_map = file;
                info.normal_strength = std::isfinite(strength)
                    ? std::clamp(strength, 0.0, 4.0) : 1.0;
            }
        } else if (keyword == "Ke") {
            /* Lamps are brighter than 1: the colour keeps its hue and the
             * rest is its strength. */
            double r = 0.0;
            words >> r;
            double g = r, b = r;
            if (!(words >> g >> b))
                g = b = r;
            const double peak = std::max({r, g, b});
            if (std::isfinite(peak) && peak > 0.0) {
                const double strength = std::max(1.0, peak);
                info.has_emission = true;
                info.emission_strength = strength;
                info.emission_color = 0xFF000000u |
                    (static_cast<std::uint32_t>(colour_channel(r / strength)) << 16) |
                    (static_cast<std::uint32_t>(colour_channel(g / strength)) << 8) |
                    colour_channel(b / strength);
            }
        } else if (keyword == "map_Ke") {
            info.emission_map = map_file(words, dir);
        } else if (keyword == "d") {
            std::string first;
            words >> first;
            if (first == "-halo")
                words >> first;
            info.has_alpha = true;
            info.alpha = std::clamp(std::strtod(first.c_str(), nullptr), 0.0, 1.0);
        } else if (keyword == "Tr" && !info.has_alpha) {
            info.has_alpha = true;
            info.alpha = std::clamp(1.0 - read_number(words, 0.0), 0.0, 1.0);
        } else if (keyword == "Ni") {
            const double ior = read_number(words, 1.5);
            /* 1 or less means "not set" in many exporters. */
            if (ior > 1.0001) {
                info.has_ior = true;
                info.ior = std::clamp(ior, 1.0, 4.0);
            }
        }
    }
    return first_name;
}

/* Size of the faces' bounds, before fitting. */
void measure_model(ObjData &data)
{
    std::array<double, 3> lo {1e300, 1e300, 1e300}, hi {-1e300, -1e300, -1e300};
    for (const ObjCorner &corner : data.corners) {
        const V3 &p = data.positions[static_cast<std::size_t>(corner.v)];
        const double c[3] = {p.x, p.y, p.z};
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], c[i]);
            hi[i] = std::max(hi[i], c[i]);
        }
    }
    data.info.size_x = std::max(0.0, hi[0] - lo[0]);
    data.info.size_y = std::max(0.0, hi[1] - lo[1]);
    data.info.size_z = std::max(0.0, hi[2] - lo[2]);
    if (!data.corners.empty()) {
        data.info.center_x = (lo[0] + hi[0]) * 0.5;
        data.info.center_y = (lo[1] + hi[1]) * 0.5;
        data.info.center_z = (lo[2] + hi[2]) * 0.5;
    }
}

/* For packed titles: what a scene has not packed goes beside it, where the
 * reader looks for it. */
[[maybe_unused]] const bool g_blend_textures_known = [] {
    model_package::blend_textures = [](const QString &path) {
        QList<model_package::File> out;
        for (const auto &[name, found] : blend::external_files(path))
            out.append({QStringLiteral("textures/") + name, found, QByteArray()});
        return out;
    };
    return true;
}();

/* A Blender scene, or one of its objects, as the same data an OBJ gives. */
std::shared_ptr<const ObjData> parse_blend(const QString &path, const std::string &object)
{
    auto data = std::make_shared<ObjData>();
    blend::Geometry geometry = blend::read_geometry(path, object, kMaxObjTriangles);
    if (!geometry.error.empty()) {
        data->info.error = geometry.error;
        return data;
    }
    data->positions.reserve(geometry.positions.size());
    for (const auto &p : geometry.positions)
        data->positions.push_back({p[0], p[1], p[2]});
    data->uvs = std::move(geometry.uvs);
    data->normals.reserve(geometry.normals.size());
    for (const auto &n : geometry.normals)
        data->normals.push_back({n[0], n[1], n[2]});
    data->corners.reserve(geometry.corners.size());
    bool with_uvs = false;
    for (const auto &c : geometry.corners) {
        data->corners.push_back({c.position, c.uv, c.normal});
        with_uvs = with_uvs || c.uv >= 0;
    }
    data->triangle_material = std::move(geometry.triangle_material);
    data->info.materials = std::move(geometry.materials);
    data->info.loaded = true;
    data->info.triangle_count = data->corners.size() / 3;
    data->info.has_uvs = with_uvs;
    data->info.has_normals = !data->normals.empty();
    measure_model(*data);
    data->info.missing_textures = std::move(geometry.missing_textures);
    for (const ModelMaterial &material : data->info.materials) {
        if (material.has_material) {
            static_cast<ModelMaterial &>(data->info) = material;
            break;
        }
    }
    return data;
}

std::shared_ptr<const ObjData> parse_obj_unchecked(const QString &path);

std::shared_ptr<const ObjData> parse_obj(const QString &path)
{
    static std::atomic<std::uint64_t> generations{0};
    ParseNotes notes;
    ParseNotes *previous = g_parse_notes;
    g_parse_notes = &notes;
    std::shared_ptr<const ObjData> parsed = parse_obj_unchecked(path);
    g_parse_notes = previous;
    auto data = std::const_pointer_cast<ObjData>(parsed);
    data->missing_maps = std::move(notes.missing_maps);
    data->mtl_stamps = std::move(notes.mtl_stamps);
    data->generation = ++generations;
    return parsed;
}

std::shared_ptr<const ObjData> parse_obj_unchecked(const QString &path)
{
    auto data = std::make_shared<ObjData>();
    LineReader in(path);
    if (!in.ok()) {
        data->info.error = "The model file could not be opened.";
        return data;
    }
    std::string line, mtllib;
    std::vector<std::string> material_names;
    int current_material = -1;
    std::vector<ObjCorner> polygon;
    std::size_t triangles = 0;
    bool faces_with_uv = false;
    while (in.next(line)) {
        if (line.size() < 2)
            continue;
        const char *s = line.c_str();
        while (*s == ' ' || *s == '\t')
            ++s;
        if (s[0] == 'v' && (s[1] == ' ' || s[1] == '\t')) {
            char *end = nullptr;
            const double x = std::strtod(s + 2, &end);
            const double y = std::strtod(end, &end);
            const double z = std::strtod(end, &end);
            /* OBJ: Y up, front towards +Z. Title: Y down, the camera on -Z.
             * A half turn about X maps one onto the other. */
            data->positions.push_back({x, -y, -z});
        } else if (s[0] == 'v' && s[1] == 't') {
            char *end = nullptr;
            const double u = std::strtod(s + 2, &end);
            const double v = std::strtod(end, &end);
            data->uvs.push_back({u, v});
        } else if (s[0] == 'v' && s[1] == 'n') {
            char *end = nullptr;
            const double x = std::strtod(s + 2, &end);
            const double y = std::strtod(end, &end);
            const double z = std::strtod(end, &end);
            data->normals.push_back(normalized({x, -y, -z}));
        } else if (s[0] == 'f' && (s[1] == ' ' || s[1] == '\t')) {
            polygon.clear();
            const char *p = s + 2;
            while (*p) {
                while (*p == ' ' || *p == '\t' || *p == '\r')
                    ++p;
                if (!*p)
                    break;
                char *end = nullptr;
                ObjCorner corner;
                corner.v = resolve_index(std::strtol(p, &end, 10), data->positions.size());
                p = end;
                if (*p == '/') {
                    ++p;
                    if (*p != '/') {
                        corner.t = resolve_index(std::strtol(p, &end, 10), data->uvs.size());
                        p = end;
                    }
                    if (*p == '/') {
                        ++p;
                        corner.n = resolve_index(std::strtol(p, &end, 10), data->normals.size());
                        p = end;
                    }
                }
                while (*p && *p != ' ' && *p != '\t')
                    ++p; /* skip anything malformed up to the next corner */
                if (corner.v >= 0)
                    polygon.push_back(corner);
            }
            for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
                data->corners.push_back(polygon[0]);
                data->corners.push_back(polygon[i]);
                data->corners.push_back(polygon[i + 1]);
                data->triangle_material.push_back(current_material);
                faces_with_uv = faces_with_uv || polygon[0].t >= 0;
                if (++triangles > kMaxObjTriangles) {
                    data->info.error = "The model has more than 4 million triangles.";
                    data->corners.clear();
                    return data;
                }
            }
        } else if (std::strncmp(s, "mtllib", 6) == 0 && mtllib.empty()) {
            mtllib = trim(std::string(s + 6));
        } else if (std::strncmp(s, "usemtl", 6) == 0) {
            const std::string name = trim(std::string(s + 6));
            const auto found = std::find(material_names.begin(),
                                         material_names.end(), name);
            current_material = static_cast<int>(found - material_names.begin());
            if (found == material_names.end())
                material_names.push_back(name);
        }
    }
    if (data->corners.empty()) {
        data->info.error = "The file contains no faces.";
        return data;
    }
    data->info.loaded = true;
    data->info.triangle_count = triangles;
    data->info.has_uvs = faces_with_uv;
    data->info.has_normals = !data->normals.empty();
    measure_model(*data);
    if (!mtllib.empty()) {
        const QString file = QString::fromUtf8(mtllib.c_str()).replace('\\', '/');
        const QString mtl = QFileInfo(file).isAbsolute()
            ? file : QFileInfo(path).absoluteDir().absoluteFilePath(file);
        std::unordered_map<std::string, ModelMaterial> library;
        const std::string first_in_file = read_mtl(mtl, library);
        /* Faces without usemtl take the library's first material. */
        if (material_names.empty() && !first_in_file.empty()) {
            material_names.push_back(first_in_file);
            std::fill(data->triangle_material.begin(),
                      data->triangle_material.end(), 0);
        }
        for (const std::string &name : material_names) {
            const auto found = library.find(name);
            ModelMaterial material;
            if (found != library.end())
                material = found->second;
            material.material_name = name;
            data->info.materials.push_back(material);
        }
        for (const ModelMaterial &material : data->info.materials) {
            if (material.has_material) {
                static_cast<ModelMaterial &>(data->info) = material;
                break;
            }
        }
    }
    return data;
}

struct ObjCacheEntry {
    qint64 size = -1;
    qint64 modified = 0;
    qint64 checked_ms = 0;
    std::shared_ptr<const ObjData> data;
};

/* False when a map the MTL could not find now exists, or an MTL changed:
 * a model whose textures were copied in after it was first read must not
 * keep its untextured parse until the program restarts. */
bool dependencies_unchanged(const ObjData &data)
{
    for (const std::string &path : data.missing_maps)
        if (QFileInfo::exists(QString::fromStdString(path)))
            return false;
    for (const auto &mtl : data.mtl_stamps)
        if (file_stamp(QString::fromStdString(mtl.first)) != mtl.second)
            return false;
    return true;
}

std::mutex &cache_mutex()
{
    static std::mutex mutex;
    return mutex;
}

/* Parsed files, keyed by absolute path (and the scene object read). */
std::unordered_map<std::string, ObjCacheEntry> &obj_cache()
{
    static std::unordered_map<std::string, ObjCacheEntry> cache;
    return cache;
}

/* A model file as last looked at on the disk, by the path asked for. */
struct FileLook {
    std::string absolute;
    bool scene = false; /* a Blender scene */
    qint64 size = 0;
    qint64 modified = 0;
    std::int64_t looked_ms = 0; /* steady clock */
};

/* Drawing asks for a model many times a frame: the disk is asked once a
 * second. A file that is missing is asked for every time. */
bool look_at_file(const std::string &path, FileLook &out)
{
    static std::unordered_map<std::string, FileLook> looks;
    static std::mutex mutex;
    const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = looks.find(path);
        if (it != looks.end() && now - it->second.looked_ms < 1000) {
            out = it->second;
            return true;
        }
    }
    const QFileInfo file(QString::fromUtf8(path.c_str()));
    const bool found = file.exists() && file.isFile();
    if (found)
        out = {file.absoluteFilePath().toStdString(), blend::is_blend_path(path), file.size(),
               file.lastModified().toMSecsSinceEpoch(), now};
    std::lock_guard<std::mutex> lock(mutex);
    if (!found) {
        looks.erase(path);
        return false;
    }
    if (looks.size() > 256)
        looks.clear();
    looks[path] = out;
    return true;
}

/* `object` names the object of a Blender scene; empty reads the whole
 * scene. OBJ files ignore it. */
std::shared_ptr<const ObjData> cached_obj(const std::string &path,
                                          const std::string &object,
                                          std::string *stamp = nullptr)
{
    FileLook file;
    if (!look_at_file(path, file)) {
        auto missing = std::make_shared<ObjData>();
        missing->info.error = "The model file was not found.";
        return missing;
    }
    const bool scene = file.scene;
    std::string key = file.absolute;
    if (scene)
        key += "|object:" + object;
    const qint64 size = file.size;
    const qint64 modified = file.modified;
    const auto stamp_of = [&](const ObjData &data) {
        return key + '|' + std::to_string(size) + '|' + std::to_string(modified) + '|' +
            std::to_string(data.generation);
    };
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    {
        std::lock_guard<std::mutex> lock(cache_mutex());
        auto it = obj_cache().find(key);
        if (it != obj_cache().end() && it->second.size == size &&
            it->second.modified == modified) {
            /* Dependencies are re-checked once a second, not every frame. */
            if (now_ms - it->second.checked_ms >= 1000) {
                it->second.checked_ms = now_ms;
                if (!dependencies_unchanged(*it->second.data))
                    it->second.size = -1;
            }
            if (it->second.size == size) {
                if (stamp)
                    *stamp = stamp_of(*it->second.data);
                return it->second.data;
            }
        }
    }
    /* Parse outside the lock; two threads may parse the same file once. */
    std::shared_ptr<const ObjData> data = scene
        ? parse_blend(QString::fromStdString(file.absolute), object)
        : parse_obj(QString::fromStdString(file.absolute));
    std::lock_guard<std::mutex> lock(cache_mutex());
    if (obj_cache().size() > 128)
        obj_cache().clear();
    obj_cache()[key] = {size, modified, now_ms, data};
    if (stamp)
        *stamp = stamp_of(*data);
    return data;
}

struct CornerKey {
    int v, t;
    std::int32_t n[3];
    bool operator==(const CornerKey &o) const
    {
        return v == o.v && t == o.t && n[0] == o.n[0] && n[1] == o.n[1] &&
               n[2] == o.n[2];
    }
};
struct CornerKeyHash {
    std::size_t operator()(const CornerKey &k) const
    {
        std::size_t h = static_cast<std::size_t>(k.v) * 1000003u;
        h ^= static_cast<std::size_t>(k.t + 1) * 9176u;
        for (std::int32_t n : k.n)
            h = h * 31u + static_cast<std::size_t>(n);
        return h;
    }
};

Mesh build_obj(const ObjData &data, int shade, double crease_degrees)
{
    Mesh mesh;
    const std::size_t triangle_count = data.corners.size() / 3;
    std::vector<V3> face_normals(triangle_count);
    for (std::size_t t = 0; t < triangle_count; ++t) {
        const V3 &a = data.positions[static_cast<std::size_t>(data.corners[t * 3].v)];
        const V3 &b = data.positions[static_cast<std::size_t>(data.corners[t * 3 + 1].v)];
        const V3 &c = data.positions[static_cast<std::size_t>(data.corners[t * 3 + 2].v)];
        /* Unnormalised: larger faces weigh more in smoothed normals. The
         * turn to title axes keeps the counter-clockwise front of OBJ. */
        face_normals[t] = cross(b - a, c - a);
    }
    /* Faces around each position, for normals the file does not give. */
    std::vector<std::vector<std::uint32_t>> faces_at;
    const bool flat = shade == 2;
    bool need_smoothing = false;
    if (!flat) {
        for (const ObjCorner &corner : data.corners)
            need_smoothing = need_smoothing || corner.n < 0;
    }
    if (need_smoothing) {
        faces_at.resize(data.positions.size());
        for (std::size_t i = 0; i < data.corners.size(); ++i)
            faces_at[static_cast<std::size_t>(data.corners[i].v)].push_back(
                static_cast<std::uint32_t>(i / 3));
    }
    const double crease_cos = shade == 0
        ? -2.0 : std::cos(std::clamp(crease_degrees, 1.0, 180.0) * kPi / 180.0);

    /* Bounds for the box projection of models without UVs. */
    std::array<double, 3> lo {1e300, 1e300, 1e300}, hi {-1e300, -1e300, -1e300};
    for (const V3 &p : data.positions) {
        const double c[3] = {p.x, p.y, p.z};
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], c[i]);
            hi[i] = std::max(hi[i], c[i]);
        }
    }
    auto box_uv = [&](const V3 &p, const V3 &n) -> std::array<double, 2> {
        auto rel = [&](double value, int axis) {
            const double extent = hi[axis] - lo[axis];
            return extent > 1e-12 ? (value - lo[axis]) / extent : 0.5;
        };
        const double ax = std::abs(n.x), ay = std::abs(n.y), az = std::abs(n.z);
        if (az >= ax && az >= ay)
            return {rel(p.x, 0), rel(p.y, 1)};
        if (ax >= ay)
            return {rel(p.z, 2), rel(p.y, 1)};
        return {rel(p.x, 0), rel(p.z, 2)};
    };

    std::unordered_map<CornerKey, std::uint32_t, CornerKeyHash> lookup;
    lookup.reserve(data.corners.size());
    mesh.indices.reserve(data.corners.size());
    for (std::size_t i = 0; i < data.corners.size(); ++i) {
        const ObjCorner &corner = data.corners[i];
        const std::size_t triangle = i / 3;
        const V3 face = normalized(face_normals[triangle]);
        V3 normal;
        if (flat) {
            normal = face;
        } else if (corner.n >= 0) {
            normal = data.normals[static_cast<std::size_t>(corner.n)];
        } else {
            V3 sum;
            for (const std::uint32_t other : faces_at[static_cast<std::size_t>(corner.v)]) {
                if (dot(normalized(face_normals[other]), face) >= crease_cos)
                    sum = sum + face_normals[other];
            }
            normal = normalized(sum, face);
        }
        const V3 &p = data.positions[static_cast<std::size_t>(corner.v)];
        std::array<double, 2> uv;
        if (corner.t >= 0) {
            const auto &t = data.uvs[static_cast<std::size_t>(corner.t)];
            uv = {t[0], 1.0 - t[1]}; /* OBJ V runs up */
        } else {
            uv = box_uv(p, face);
        }
        CornerKey key {corner.v, corner.t,
                       {static_cast<std::int32_t>(std::lround(normal.x * 4096.0)),
                        static_cast<std::int32_t>(std::lround(normal.y * 4096.0)),
                        static_cast<std::int32_t>(std::lround(normal.z * 4096.0))}};
        if (corner.t < 0) {
            /* Projected UVs depend on the face, so faces do not share them. */
            key.t = -2 - static_cast<int>(std::abs(face.x) >= std::abs(face.y) &&
                                          std::abs(face.x) >= std::abs(face.z)
                                              ? 0 : (std::abs(face.y) >= std::abs(face.z) ? 1 : 2));
        }
        auto found = lookup.find(key);
        if (found != lookup.end()) {
            mesh.indices.push_back(found->second);
            continue;
        }
        Vertex out;
        out.x = static_cast<float>(p.x);
        out.y = static_cast<float>(p.y);
        out.z = static_cast<float>(p.z);
        out.nx = static_cast<float>(normal.x);
        out.ny = static_cast<float>(normal.y);
        out.nz = static_cast<float>(normal.z);
        out.u = static_cast<float>(uv[0]);
        out.v = static_cast<float>(uv[1]);
        mesh.vertices.push_back(out);
        const auto index = static_cast<std::uint32_t>(mesh.vertices.size() - 1);
        lookup.emplace(key, index);
        mesh.indices.push_back(index);
    }
    /* Group the triangles by material so each group is one draw. */
    const std::size_t triangles = mesh.indices.size() / 3;
    auto material_of = [&](std::size_t t) {
        return t < data.triangle_material.size() ? data.triangle_material[t] : -1;
    };
    std::vector<std::uint32_t> order(triangles);
    for (std::size_t t = 0; t < triangles; ++t)
        order[t] = static_cast<std::uint32_t>(t);
    std::stable_sort(order.begin(), order.end(),
                     [&](std::uint32_t a, std::uint32_t b) {
                         return material_of(a) < material_of(b);
                     });
    std::vector<std::uint32_t> grouped;
    grouped.reserve(mesh.indices.size());
    for (const std::uint32_t t : order) {
        const int material = material_of(t);
        if (mesh.parts.empty() || mesh.parts.back().material != material) {
            MeshPart part;
            part.first_index = static_cast<std::uint32_t>(grouped.size());
            part.material = material;
            mesh.parts.push_back(part);
        }
        for (int c = 0; c < 3; ++c)
            grouped.push_back(mesh.indices[t * 3 + c]);
        mesh.parts.back().index_count += 3;
    }
    mesh.indices = std::move(grouped);
    fit_unit_box(mesh);
    return mesh;
}

/* Built unit meshes, keyed by layer_unit_mesh(). */
std::unordered_map<std::string, std::shared_ptr<const Mesh>> &mesh_cache()
{
    static std::unordered_map<std::string, std::shared_ptr<const Mesh>> cache;
    return cache;
}

} // namespace

Mesh build_primitive(Object3DPrimitive primitive, int segments,
                     double torus_thickness_percent, int axis, int shade,
                     double /*crease_degrees*/, double arc_degrees)
{
    segments = std::clamp(segments, 3, 256);
    axis = std::clamp(axis, 0, 2);
    Builder b(axis);
    switch (primitive) {
    case Object3DPrimitive::Cube:
        build_cube(b);
        break;
    case Object3DPrimitive::Sphere:
        build_sphere(b, segments);
        break;
    case Object3DPrimitive::Cylinder:
        build_round_side(b, segments, 0.5);
        build_cap(b, segments, 0.5, 1.0);
        build_cap(b, segments, -0.5, -1.0);
        break;
    case Object3DPrimitive::Cone:
        build_round_side(b, segments, 0.0);
        build_cap(b, segments, -0.5, -1.0);
        break;
    case Object3DPrimitive::Torus:
        build_torus(b, segments, torus_thickness_percent);
        break;
    case Object3DPrimitive::Pyramid:
        build_pyramid(b);
        break;
    case Object3DPrimitive::Plane:
    case Object3DPrimitive::Custom:
        build_plane(b);
        break;
    case Object3DPrimitive::CurvedScreen:
        /* Always upright. */
        b = Builder(1);
        build_curved_screen(b, segments, arc_degrees);
        break;
    }
    /* Primitives are generated with their sharp edges already split, so
     * Smooth and Auto Smooth give the same mesh. */
    if (shade == 2)
        flatten(b.mesh);
    fit_unit_box(b.mesh);
    return std::move(b.mesh);
}

double curved_screen_depth(double arc_degrees)
{
    const CurvedScreen shape(arc_degrees);
    return shape.farthest - shape.nearest;
}

std::shared_ptr<const Mesh> load_obj_mesh(const std::string &path, int shade,
                                          double crease_degrees,
                                          ModelInfo *info,
                                          const std::string &object)
{
    const std::shared_ptr<const ObjData> data = cached_obj(path, object);
    if (info)
        *info = data->info;
    if (!data->info.loaded)
        return nullptr;
    return std::make_shared<Mesh>(build_obj(*data, shade, crease_degrees));
}

ModelInfo read_model_info(const std::string &path, const std::string &object)
{
    return cached_obj(path, object)->info;
}

ModelInfo read_layer_model_info(const Layer &layer)
{
    ModelInfo info = read_model_info(layer.object3d_model_path, layer.object3d_model_object);
    if (!layer.object3d_material_edits.empty())
        for (ModelMaterial &material : info.materials)
            if (const ObjectMaterialEdit *edit = material.has_material
                    ? find_material_edit(layer, material.material_name) : nullptr)
                apply_material_edit(material, *edit);
    return info;
}

const ObjectMaterialEdit *find_material_edit(const Layer &layer, const std::string &name)
{
    for (const ObjectMaterialEdit &edit : layer.object3d_material_edits)
        if (edit.name == name)
            return &edit;
    return nullptr;
}

std::uint32_t shown_color(std::uint32_t argb, bool edited)
{
    if (edited)
        return argb;
    std::uint32_t out = argb & 0xFF000000u;
    for (int shift : {16, 8, 0}) {
        const double value = ((argb >> shift) & 0xFFu) / 255.0;
        const double encoded = value <= 0.0031308
            ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
        out |= static_cast<std::uint32_t>(std::lround(encoded * 255.0)) << shift;
    }
    return out;
}

void apply_material_edit(ModelMaterial &material, const ObjectMaterialEdit &edit)
{
    const auto number = [](const std::optional<double> &from, bool &has, double &to) {
        if (from) {
            has = true;
            to = *from;
        }
    };
    const auto map = [](const std::optional<std::string> &from, std::string &to) {
        if (from)
            to = *from;
    };
    if (edit.color) {
        material.has_diffuse_color = material.diffuse_edited = true;
        material.diffuse_color = *edit.color;
    }
    number(edit.specular, material.has_specular, material.specular);
    number(edit.metallic, material.has_metallic, material.metallic);
    number(edit.roughness, material.has_roughness, material.roughness);
    number(edit.alpha, material.has_alpha, material.alpha);
    number(edit.ior, material.has_ior, material.ior);
    if (edit.normal_strength)
        material.normal_strength = *edit.normal_strength;
    map(edit.diffuse_map, material.diffuse_map);
    map(edit.specular_map, material.specular_map);
    map(edit.metallic_map, material.metallic_map);
    map(edit.roughness_map, material.roughness_map);
    map(edit.normal_map, material.normal_map);
    map(edit.emission_map, material.emission_map);
    /* A colour alone lights nothing that does not glow yet: the strength
     * does. At zero the surface is as one without emission. */
    if (edit.emission_color) {
        material.emission_color = *edit.emission_color;
        material.emission_color_edited = true;
        material.has_emission = material.has_emission || !material.emission_map.empty();
    }
    if (edit.emission_strength) {
        material.emission_strength = *edit.emission_strength;
        material.emission_strength_edited = true;
        material.has_emission = *edit.emission_strength > 0.0;
        if (!material.has_emission)
            material.emission_map.clear();
    }
    material.emission_scene = edit.emission_scene;
}

bool model_has_objects(const std::string &path)
{
    return blend::is_blend_path(path);
}

std::vector<ModelObject> list_model_objects(const std::string &path, std::string *error)
{
    std::vector<ModelObject> out;
    if (!blend::is_blend_path(path))
        return out;
    const blend::SceneListing listing = blend::list_objects(QString::fromUtf8(path.c_str()));
    if (error)
        *error = listing.error;
    for (const blend::SceneObject &object : listing.objects)
        out.push_back({object.name, object.triangle_count, object.hidden_in_render});
    return out;
}

std::shared_ptr<const Mesh> layer_unit_mesh(const Layer &layer, std::string *key)
{
    const bool custom = layer.object3d_primitive == Object3DPrimitive::Custom;
    const int shade = std::clamp(layer.material_shade_type, 0, 2);
    std::ostringstream stream;
    stream << std::setprecision(9) << static_cast<int>(layer.object3d_primitive)
           << '|' << shade << '|' << layer.geometry_facet_angle;
    std::string stamp;
    if (custom) {
        if (layer.object3d_model_path.empty())
            return nullptr;
        const std::shared_ptr<const ObjData> data =
            cached_obj(layer.object3d_model_path, layer.object3d_model_object, &stamp);
        if (!data->info.loaded)
            return nullptr;
        stream << "|obj|" << stamp;
    } else {
        stream << '|' << std::clamp(layer.object3d_segments, 3, 256) << '|'
               << layer.object3d_torus_thickness << '|'
               << std::clamp(layer.object3d_axis, 0, 2);
        if (layer.object3d_primitive == Object3DPrimitive::CurvedScreen)
            stream << '|' << layer.object3d_arc_angle;
    }
    const std::string mesh_key = stream.str();
    if (key)
        *key = mesh_key;
    {
        std::lock_guard<std::mutex> lock(cache_mutex());
        auto it = mesh_cache().find(mesh_key);
        if (it != mesh_cache().end())
            return it->second;
    }
    std::shared_ptr<const Mesh> mesh = custom
        ? load_obj_mesh(layer.object3d_model_path, shade, layer.geometry_facet_angle,
                        nullptr, layer.object3d_model_object)
        : std::make_shared<Mesh>(build_primitive(
              layer.object3d_primitive, layer.object3d_segments,
              layer.object3d_torus_thickness, layer.object3d_axis, shade,
              layer.geometry_facet_angle, layer.object3d_arc_angle));
    if (!mesh)
        return nullptr;
    std::lock_guard<std::mutex> lock(cache_mutex());
    if (mesh_cache().size() > 512)
        mesh_cache().clear();
    mesh_cache()[mesh_key] = mesh;
    return mesh;
}

namespace {

void set_static(AnimatedProperty &property, double value)
{
    property.keyframes.clear();
    property.static_value = value;
}

void set_colour_channels(AnimatedProperty &a, AnimatedProperty &r,
                         AnimatedProperty &g, AnimatedProperty &b,
                         std::uint32_t argb)
{
    set_static(a, (argb >> 24) & 0xFFu);
    set_static(r, (argb >> 16) & 0xFFu);
    set_static(g, (argb >> 8) & 0xFFu);
    set_static(b, argb & 0xFFu);
}

bool model_proportions(const ModelInfo &info, double &x, double &y, double &z)
{
    const double largest = std::max({info.size_x, info.size_y, info.size_z});
    if (!info.loaded || !(largest > 1.0e-12))
        return false;
    x = info.size_x / largest;
    y = info.size_y / largest;
    z = info.size_z / largest;
    return true;
}

} // namespace

void apply_model_base_size(Layer &layer, const ModelInfo &info)
{
    double x = 1.0, y = 1.0, z = 1.0;
    model_proportions(info, x, y, z);
    /* A flat side keeps a sliver so the box stays selectable. */
    const double width = std::max(1.0, kModelBaseSize * x);
    const double height = std::max(1.0, kModelBaseSize * y);
    const double depth = std::max(1.0, kModelBaseSize * z);
    layer.rect_width = static_cast<float>(width);
    layer.rect_height = static_cast<float>(height);
    layer.size.keyframes.clear();
    layer.size.static_value.x = width;
    layer.size.static_value.y = height;
    layer.geometry_extrusion_enabled = true;
    layer.geometry_extrusion_direction = 1;
    set_static(layer.geometry_extrusion_depth, depth);
    layer.lock_aspect_ratio = true;
}

void apply_model_material(Layer &layer, const ModelInfo &info)
{
    if (!info.has_material)
        return;
    if (!info.diffuse_map.empty()) {
        /* The texture over white, so its colours show as they are. */
        layer.material_diffuse_map = info.diffuse_map;
        layer.fill_type = 0;
        layer.fill_color = 0xFFFFFFFFu;
    } else if (info.has_diffuse_color) {
        layer.material_diffuse_map.clear();
        layer.fill_type = 0;
        layer.fill_color = info.diffuse_color;
    }
    if (!info.diffuse_map.empty() || info.has_diffuse_color)
        set_colour_channels(layer.fill_color_a, layer.fill_color_r,
                            layer.fill_color_g, layer.fill_color_b,
                            layer.fill_color);
    if (info.has_specular)
        set_static(layer.material_specular, info.specular);
    if (info.has_roughness)
        set_static(layer.material_roughness, info.roughness);
    if (info.has_metallic)
        set_static(layer.material_metallic, info.metallic);
    if (info.has_alpha)
        set_static(layer.material_alpha, info.alpha);
    if (info.has_ior)
        set_static(layer.material_ior, info.ior);
    if (info.has_emission) {
        layer.material_emissive_color = info.emission_color;
        set_colour_channels(layer.material_emissive_color_a,
                            layer.material_emissive_color_r,
                            layer.material_emissive_color_g,
                            layer.material_emissive_color_b,
                            info.emission_color);
        if (layer.material_emissive_intensity.evaluate(0.0) <= 0.0)
            set_static(layer.material_emissive_intensity, 1.0);
    }
    layer.material_specular_map = info.specular_map;
    layer.material_roughness_map = info.roughness_map;
    layer.material_metallic_map = info.metallic_map;
    layer.material_normal_map = info.normal_map;
    if (!info.normal_map.empty())
        layer.material_normal_strength = info.normal_strength;
    layer.material_emissive_map = info.emission_map;
    if (!info.emission_map.empty() && !info.has_emission &&
        layer.material_emissive_intensity.evaluate(0.0) <= 0.0)
        set_static(layer.material_emissive_intensity, 1.0);
}

bool layer_uses_model_materials(const Layer &layer)
{
    if (layer.type != LayerType::Object3D ||
        layer.object3d_primitive != Object3DPrimitive::Custom ||
        layer.object3d_model_path.empty())
        return false;
    const std::shared_ptr<const ObjData> data =
        cached_obj(layer.object3d_model_path, layer.object3d_model_object);
    const ModelInfo &info = data->info;
    return info.loaded && std::any_of(info.materials.begin(), info.materials.end(),
        [](const ModelMaterial &material) { return material.has_material; });
}

double model_min_alpha(const Layer &layer)
{
    if (!layer_uses_model_materials(layer))
        return 1.0;
    double lowest = 1.0;
    for (const ModelMaterial &material :
         read_layer_model_info(layer).materials) {
        if (material.has_alpha)
            lowest = std::min(lowest, material.alpha);
    }
    return lowest;
}

std::vector<SceneSurface> scene_surfaces(const Layer &layer)
{
    std::vector<SceneSurface> out;
    if (layer.type != LayerType::Object3D || layer.use_as_scene_mask)
        return out;
    const std::string name = layer.name.empty() ? layer.id : layer.name;
    const bool edited = std::any_of(layer.object3d_material_edits.begin(), layer.object3d_material_edits.end(),
                                    [](const ObjectMaterialEdit &edit) { return edit.emission_scene; });
    if (!layer.material_emissive_scene && !edited)
        return out;
    if (!layer_uses_model_materials(layer)) {
        if (layer.material_emissive_scene)
            out.push_back({layer.id, name, layer.id, {}});
        return out;
    }
    if (!edited)
        return out;
    const std::shared_ptr<const ObjData> data =
        cached_obj(layer.object3d_model_path, layer.object3d_model_object);
    for (const ObjectMaterialEdit &edit : layer.object3d_material_edits)
        if (edit.emission_scene &&
            std::any_of(data->info.materials.begin(), data->info.materials.end(),
                        [&edit](const ModelMaterial &material) {
                            return material.has_material && material.material_name == edit.name;
                        }))
            out.push_back({layer.id + '/' + edit.name, name + " \xC2\xB7 " + edit.name, layer.id, edit.name});
    return out;
}

double layer_mesh_depth(const Layer &layer, double box_width,
                        double box_height, double stored_depth)
{
    if (layer.object3d_primitive == Object3DPrimitive::CurvedScreen)
        return std::max(0.0001, box_width * curved_screen_depth(layer.object3d_arc_angle));
    if (layer.object3d_primitive != Object3DPrimitive::Custom ||
        layer.object3d_model_path.empty())
        return stored_depth;
    double x = 1.0, y = 1.0, z = 1.0;
    if (!model_proportions(read_layer_model_info(layer), x, y, z))
        return stored_depth;
    /* Z follows the box the way X and Y do, so the model is never
     * stretched in depth. */
    double scale = 0.0;
    int sides = 0;
    if (x > 1.0e-6) { scale += box_width / x; ++sides; }
    if (y > 1.0e-6) { scale += box_height / y; ++sides; }
    if (sides == 0)
        return stored_depth;
    return std::max(0.0001, z * scale / sides);
}

const char *primitive_name(Object3DPrimitive primitive)
{
    switch (primitive) {
    case Object3DPrimitive::Cube: return "Cube";
    case Object3DPrimitive::Sphere: return "Sphere";
    case Object3DPrimitive::Cylinder: return "Cylinder";
    case Object3DPrimitive::Cone: return "Cone";
    case Object3DPrimitive::Torus: return "Torus";
    case Object3DPrimitive::Pyramid: return "Pyramid";
    case Object3DPrimitive::Plane: return "Plane";
    case Object3DPrimitive::Custom: return "3D Model";
    case Object3DPrimitive::CurvedScreen: return "Curved Screen";
    }
    return "3D Object";
}

} // namespace fxm::object3d
