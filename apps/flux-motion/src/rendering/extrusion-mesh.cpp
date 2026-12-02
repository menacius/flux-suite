#include "extrusion-mesh.h"

#include <QPointF>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <sstream>

namespace fxm::extrusion {
namespace {

/* Curves are flattened at this magnification so large titles stay round. */
constexpr double kFlattenScale = 8.0;
constexpr double kMinimumEdge = 0.01;
/* Neighbouring edges turning less than 35 degrees share a smooth normal. */
constexpr double kSmoothCosine = 0.81915204;
/* Inset offsets follow the corner bisector; this bounds the miter spike. */
constexpr double kMaxMiter = 2.5;
constexpr double kHalfPi = 1.57079632679489661923;

double dot(const QPointF &a, const QPointF &b)
{
    return a.x() * b.x() + a.y() * b.y();
}

double cross(const QPointF &a, const QPointF &b)
{
    return a.x() * b.y() - a.y() * b.x();
}

QPointF normalized(const QPointF &v, const QPointF &fallback)
{
    const double length = std::hypot(v.x(), v.y());
    return length > 1.0e-9 ? v / length : fallback;
}

std::vector<QPointF> clean_contour(const QPolygonF &polygon)
{
    std::vector<QPointF> points;
    points.reserve(static_cast<std::size_t>(polygon.size()));
    for (const QPointF &scaled : polygon) {
        const QPointF point = scaled / kFlattenScale;
        if (points.empty() ||
            std::hypot(point.x() - points.back().x(),
                       point.y() - points.back().y()) > kMinimumEdge)
            points.push_back(point);
    }
    while (points.size() > 1 &&
           std::hypot(points.front().x() - points.back().x(),
                      points.front().y() - points.back().y()) <= kMinimumEdge)
        points.pop_back();
    return points;
}

double signed_area(const std::vector<QPointF> &points)
{
    double area = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i)
        area += cross(points[i], points[(i + 1) % points.size()]);
    return area * 0.5;
}

double perimeter(const std::vector<QPointF> &points)
{
    double length = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const QPointF d = points[(i + 1) % points.size()] - points[i];
        length += std::hypot(d.x(), d.y());
    }
    return length;
}

/* ---------------------------------------------------------------------- */
/* Triangulation of the flat caps (polygons with holes, ear clipping).     */
/* ---------------------------------------------------------------------- */

bool segments_cross(const QPointF &a, const QPointF &b, const QPointF &c,
                    const QPointF &d)
{
    auto same = [](const QPointF &p, const QPointF &q) {
        return std::abs(p.x() - q.x()) < 1.0e-9 &&
               std::abs(p.y() - q.y()) < 1.0e-9;
    };
    if (same(a, c) || same(a, d) || same(b, c) || same(b, d))
        return false;
    const double d1 = cross(b - a, c - a);
    const double d2 = cross(b - a, d - a);
    const double d3 = cross(d - c, a - c);
    const double d4 = cross(d - c, b - c);
    return ((d1 > 0.0) != (d2 > 0.0)) && ((d3 > 0.0) != (d4 > 0.0)) &&
           std::abs(d1) > 1.0e-12 && std::abs(d2) > 1.0e-12 &&
           std::abs(d3) > 1.0e-12 && std::abs(d4) > 1.0e-12;
}

bool inside_polygon(const std::vector<QPointF> &poly, const QPointF &p)
{
    bool inside = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        if (((poly[i].y() > p.y()) != (poly[j].y() > p.y())) &&
            p.x() < (poly[j].x() - poly[i].x()) * (p.y() - poly[i].y()) /
                        (poly[j].y() - poly[i].y()) + poly[i].x())
            inside = !inside;
    }
    return inside;
}

using Triangle = std::array<QPointF, 3>;

void ear_clip(const std::vector<QPointF> &ring, std::vector<Triangle> &out)
{
    const std::size_t n = ring.size();
    if (n < 3)
        return;
    const double orient = signed_area(ring) >= 0.0 ? 1.0 : -1.0;
    std::vector<std::size_t> v(n);
    std::iota(v.begin(), v.end(), std::size_t{0});

    auto same = [](const QPointF &p, const QPointF &q) {
        return std::abs(p.x() - q.x()) < 1.0e-9 &&
               std::abs(p.y() - q.y()) < 1.0e-9;
    };
    auto convex = [&](const QPointF &a, const QPointF &b, const QPointF &c) {
        return cross(b - a, c - b) * orient > 1.0e-12;
    };
    auto in_triangle = [&](const QPointF &p, const QPointF &a,
                           const QPointF &b, const QPointF &c) {
        const double s1 = cross(b - a, p - a) * orient;
        const double s2 = cross(c - b, p - b) * orient;
        const double s3 = cross(a - c, p - c) * orient;
        return s1 >= -1.0e-12 && s2 >= -1.0e-12 && s3 >= -1.0e-12;
    };

    std::size_t guard = n * n + 16;
    while (v.size() > 3 && guard-- > 0) {
        const std::size_t m = v.size();
        bool clipped = false;
        for (std::size_t t = 0; t < m && !clipped; ++t) {
            const QPointF &a = ring[v[(t + m - 1) % m]];
            const QPointF &b = ring[v[t]];
            const QPointF &c = ring[v[(t + 1) % m]];
            if (!convex(a, b, c))
                continue;
            bool empty = true;
            for (std::size_t k = 0; k < m && empty; ++k) {
                const QPointF &p = ring[v[k]];
                if (same(p, a) || same(p, b) || same(p, c))
                    continue;
                if (in_triangle(p, a, b, c))
                    empty = false;
            }
            if (!empty)
                continue;
            out.push_back({a, b, c});
            v.erase(v.begin() + static_cast<std::ptrdiff_t>(t));
            clipped = true;
        }
        if (!clipped) {
            /* Numerically degenerate input: drop one vertex and continue. */
            v.erase(v.begin());
        }
    }
    if (v.size() == 3)
        out.push_back({ring[v[0]], ring[v[1]], ring[v[2]]});
}

/* Triangulates an outer contour with its holes. */
void triangulate(std::vector<QPointF> outer,
                 std::vector<std::vector<QPointF>> holes,
                 std::vector<Triangle> &out)
{
    if (outer.size() < 3)
        return;
    const double outer_sign = signed_area(outer) >= 0.0 ? 1.0 : -1.0;
    for (auto &hole : holes) {
        if (hole.size() < 3)
            continue;
        if ((signed_area(hole) >= 0.0 ? 1.0 : -1.0) == outer_sign)
            std::reverse(hole.begin(), hole.end());
    }

    std::vector<QPointF> ring = std::move(outer);
    std::vector<std::vector<QPointF>> pending;
    for (auto &hole : holes)
        if (hole.size() >= 3)
            pending.push_back(std::move(hole));

    while (!pending.empty()) {
        /* Bridge the hole that reaches furthest left first. */
        std::size_t pick = 0;
        double best_x = 1.0e300;
        for (std::size_t h = 0; h < pending.size(); ++h)
            for (const QPointF &p : pending[h])
                if (p.x() < best_x) { best_x = p.x(); pick = h; }
        std::vector<QPointF> hole = std::move(pending[pick]);
        pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(pick));

        std::size_t hi = 0;
        for (std::size_t i = 1; i < hole.size(); ++i)
            if (hole[i].x() < hole[hi].x()) hi = i;
        const QPointF h_point = hole[hi];

        std::vector<std::size_t> order(ring.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::sort(order.begin(), order.end(),
                  [&](std::size_t a, std::size_t b) {
                      const QPointF da = ring[a] - h_point;
                      const QPointF db = ring[b] - h_point;
                      return dot(da, da) < dot(db, db);
                  });

        auto visible = [&](const QPointF &target) {
            auto crosses_polygon = [&](const std::vector<QPointF> &poly) {
                for (std::size_t i = 0; i < poly.size(); ++i)
                    if (segments_cross(h_point, target, poly[i],
                                       poly[(i + 1) % poly.size()]))
                        return true;
                return false;
            };
            if (crosses_polygon(ring) || crosses_polygon(hole))
                return false;
            for (const auto &other : pending)
                if (crosses_polygon(other))
                    return false;
            return inside_polygon(ring, (h_point + target) * 0.5);
        };
        std::size_t bridge = order.front();
        for (std::size_t candidate : order) {
            if (visible(ring[candidate])) { bridge = candidate; break; }
        }

        std::vector<QPointF> merged;
        merged.reserve(ring.size() + hole.size() + 2);
        for (std::size_t i = 0; i <= bridge; ++i)
            merged.push_back(ring[i]);
        for (std::size_t k = 0; k < hole.size(); ++k)
            merged.push_back(hole[(hi + k) % hole.size()]);
        merged.push_back(h_point);
        merged.push_back(ring[bridge]);
        for (std::size_t i = bridge + 1; i < ring.size(); ++i)
            merged.push_back(ring[i]);
        ring = std::move(merged);
    }
    ear_clip(ring, out);
}

/* ---------------------------------------------------------------------- */
/* Wall cross-section.                                                     */
/* ---------------------------------------------------------------------- */

/* One cross-section station of the wall: how far it sits inside the original
 * outline (negative offset = inset), where it lies along the extrusion axis
 * and which way it faces. */
struct Station {
    double offset = 0.0;
    double z = 0.0;
    double normal_out = 1.0;
    double normal_z = 0.0;
};

struct Band {
    Station from;
    Station to;
};

struct Section {
    std::vector<Band> bands;
    double front_inset = 0.0; /* inset of the front cap, 0 = no bevel */
    double back_inset = 0.0;
};

Section build_section(double depth, const BevelProfile &bevel)
{
    Section section;
    if (!bevel.active()) {
        section.bands.push_back({{0.0, 0.0, 1.0, 0.0},
                                 {0.0, depth, 1.0, 0.0}});
        return section;
    }

    const double width = bevel.width;
    const bool both = bevel.front && bevel.back;
    BevelProfile fitted = bevel;
    fitted.height = std::min(bevel.height, both ? depth * 0.5 : depth);
    const double height = fitted.height;
    const int segments = std::clamp(bevel.segments, 1, 16);

    double wall_start = 0.0;
    double wall_stop = depth;
    if (bevel.front) {
        for (int k = 0; k < segments; ++k) {
            const BevelSample a = sample_bevel_profile(
                fitted, static_cast<double>(k) / segments);
            const BevelSample b = sample_bevel_profile(
                fitted, static_cast<double>(k + 1) / segments);
            /* The silhouette stays on the outline; the flat face is inset. */
            section.bands.push_back({
                {-width * (1.0 - a.across), height * a.along, a.normal_out,
                 a.normal_depth},
                {-width * (1.0 - b.across), height * b.along, b.normal_out,
                 b.normal_depth}});
        }
        wall_start = height;
        section.front_inset = width;
    }
    if (bevel.back)
        wall_stop = depth - height;
    section.bands.push_back({{0.0, wall_start, 1.0, 0.0},
                             {0.0, std::max(wall_start, wall_stop), 1.0, 0.0}});
    if (bevel.back) {
        for (int k = segments; k > 0; --k) {
            const BevelSample a = sample_bevel_profile(
                fitted, static_cast<double>(k) / segments);
            const BevelSample b = sample_bevel_profile(
                fitted, static_cast<double>(k - 1) / segments);
            section.bands.push_back({
                {-width * (1.0 - a.across), depth - height * a.along,
                 a.normal_out, -a.normal_depth},
                {-width * (1.0 - b.across), depth - height * b.along,
                 b.normal_out, -b.normal_depth}});
        }
        section.back_inset = width;
    }
    return section;
}

struct Contour {
    std::vector<QPointF> points;
    std::vector<QPointF> edge_normals;
    std::vector<QPointF> corner_normals;
    std::vector<QPointF> samples;
    std::vector<double> offset_scale;
    std::vector<bool> smooth;
};

} // namespace

std::string BevelProfile::key() const
{
    std::ostringstream stream;
    stream.precision(5);
    stream << std::fixed << (active() ? 1 : 0);
    if (!active())
        return stream.str();
    stream << ',' << height << ',' << width << ',' << curvature << ','
           << segments << ',' << (front ? 1 : 0) << ',' << (back ? 1 : 0);
    return stream.str();
}

BevelSample sample_bevel_profile(const BevelProfile &profile, double u)
{
    u = std::clamp(u, 0.0, 1.0);
    const double curvature = std::clamp(profile.curvature, -1.0, 1.0);
    const double mix = std::abs(curvature);
    const double angle = u * kHalfPi;
    const double s = std::sin(angle);
    const double c = std::cos(angle);

    /* Straight chamfer blended with a quarter-circle round-over (curvature > 0)
     * or cove (curvature < 0). Both quarter circles start and end on the exact
     * face and wall tangents, so the join stays smooth. */
    double across = u, along = u, d_across = 1.0, d_along = 1.0;
    if (curvature > 0.0) {
        across = (1.0 - mix) * u + mix * s;
        along = (1.0 - mix) * u + mix * (1.0 - c);
        d_across = (1.0 - mix) + mix * kHalfPi * c;
        d_along = (1.0 - mix) + mix * kHalfPi * s;
    } else if (curvature < 0.0) {
        across = (1.0 - mix) * u + mix * (1.0 - c);
        along = (1.0 - mix) * u + mix * s;
        d_across = (1.0 - mix) + mix * kHalfPi * s;
        d_along = (1.0 - mix) + mix * kHalfPi * c;
    }

    BevelSample sample;
    sample.across = across;
    sample.along = along;
    /* The surface tangent is (width * d_across, height * d_along) in
     * (outward, depth). Its normal toward the viewer is (height * d_along,
     * -width * d_across). */
    const double out = profile.height * d_along;
    const double depth = -profile.width * d_across;
    const double length = std::hypot(out, depth);
    if (length > 1.0e-12) {
        sample.normal_out = out / length;
        sample.normal_depth = depth / length;
    }
    return sample;
}

std::vector<SideVertex> build_side_walls(const QPainterPath &outline,
                                         double depth, double sample_inset,
                                         const BevelProfile &requested)
{
    std::vector<SideVertex> vertices;
    if (outline.isEmpty() || !(depth > 0.0))
        return vertices;

    const auto polygons = outline.toSubpathPolygons(
        QTransform::fromScale(kFlattenScale, kFlattenScale));
    std::vector<Contour> contours;
    for (const QPolygonF &polygon : polygons) {
        Contour contour;
        contour.points = clean_contour(polygon);
        const std::size_t count = contour.points.size();
        if (count < 3)
            continue;
        const auto &points = contour.points;

        /* The fill rule, not the winding, decides which side is outside, so
         * holes and mixed contour directions work alike. */
        contour.edge_normals.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const QPointF &a = points[i];
            const QPointF &b = points[(i + 1) % count];
            const QPointF edge = b - a;
            QPointF normal = normalized(QPointF(edge.y(), -edge.x()),
                                        QPointF(0.0, -1.0));
            const double probe = std::min(
                0.05, std::hypot(edge.x(), edge.y()) * 0.25);
            if (outline.contains((a + b) * 0.5 + normal * probe))
                normal = -normal;
            contour.edge_normals[i] = normal;
        }
        contour.corner_normals.resize(count);
        contour.samples.resize(count);
        contour.offset_scale.resize(count);
        contour.smooth.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const QPointF &incoming = contour.edge_normals[(i + count - 1) % count];
            const QPointF &outgoing = contour.edge_normals[i];
            contour.corner_normals[i] = normalized(incoming + outgoing, outgoing);
            contour.smooth[i] = dot(incoming, outgoing) > kSmoothCosine;
            const double facing = dot(contour.corner_normals[i], outgoing);
            contour.samples[i] = points[i] - contour.corner_normals[i] *
                (sample_inset / std::max(0.5, facing));
            contour.offset_scale[i] = std::min(
                kMaxMiter, 1.0 / std::max(1.0e-3, facing));
        }
        contours.push_back(std::move(contour));
    }
    if (contours.empty())
        return vertices;

    /* An inset wider than half the thinnest stroke would fold the face over
     * itself. Area / perimeter estimates that half thickness. */
    BevelProfile bevel = requested;
    if (bevel.active()) {
        double limit = 1.0e300;
        for (const Contour &contour : contours) {
            const double length = perimeter(contour.points);
            if (length > 1.0e-6)
                limit = std::min(limit,
                                 std::abs(signed_area(contour.points)) / length);
        }
        const double allowed = limit * 0.9;
        if (bevel.width > allowed) {
            const double scale = std::max(0.0, allowed) / bevel.width;
            /* Never drop below "active": the caller replaces the raster face
             * with these caps whenever the requested bevel is active. */
            bevel.width = std::max(1.0e-3, bevel.width * scale);
            bevel.height = std::max(1.0e-3, bevel.height * scale);
        }
    }
    const Section section = build_section(depth, bevel);

    for (const Contour &contour : contours) {
        const std::size_t count = contour.points.size();
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t j = (i + 1) % count;
            auto vertex = [&](std::size_t index, const Station &station) {
                /* Positions follow the corner bisector so neighbouring edges
                 * share vertices; shading normals stay hard at sharp turns. */
                const QPointF position = contour.points[index] +
                    contour.corner_normals[index] *
                        (station.offset * contour.offset_scale[index]);
                const QPointF &normal = contour.smooth[index]
                    ? contour.corner_normals[index] : contour.edge_normals[i];
                SideVertex v;
                v.x = static_cast<float>(position.x());
                v.y = static_cast<float>(position.y());
                v.z = static_cast<float>(station.z);
                v.normal_x = static_cast<float>(normal.x() * station.normal_out);
                v.normal_y = static_cast<float>(normal.y() * station.normal_out);
                v.normal_z = static_cast<float>(station.normal_z);
                /* Inset stations lie on the face artwork, so they sample it
                 * in place and continue the cap seamlessly; the outline
                 * itself samples just inside to avoid the antialiased rim. */
                const QPointF sample = station.offset < -1.0e-6
                    ? position : contour.samples[index];
                v.sample_x = static_cast<float>(sample.x());
                v.sample_y = static_cast<float>(sample.y());
                return v;
            };
            for (const Band &band : section.bands) {
                vertices.push_back(vertex(i, band.from));
                vertices.push_back(vertex(j, band.from));
                vertices.push_back(vertex(j, band.to));
                vertices.push_back(vertex(i, band.from));
                vertices.push_back(vertex(j, band.to));
                vertices.push_back(vertex(i, band.to));
            }
        }
    }

    /* Flat caps for the bevelled faces. They replace the raster face, so they
     * sample the artwork at their own position. */
    if (section.front_inset > 0.0 || section.back_inset > 0.0) {
        /* Nesting: a contour inside an odd number of others is a hole of the
         * smallest contour that encloses it. */
        const std::size_t total = contours.size();
        std::vector<int> parent(total, -1);
        std::vector<bool> is_hole(total, false);
        for (std::size_t c = 0; c < total; ++c) {
            int depth_count = 0;
            double best_area = 1.0e300;
            for (std::size_t o = 0; o < total; ++o) {
                if (o == c)
                    continue;
                if (inside_polygon(contours[o].points, contours[c].points[0])) {
                    ++depth_count;
                    const double area = std::abs(signed_area(contours[o].points));
                    if (area < best_area) {
                        best_area = area;
                        parent[c] = static_cast<int>(o);
                    }
                }
            }
            is_hole[c] = (depth_count % 2) == 1;
        }

        auto emit_cap = [&](double inset, double z, double normal_z) {
            std::vector<std::vector<QPointF>> insets(total);
            for (std::size_t c = 0; c < total; ++c) {
                const Contour &contour = contours[c];
                insets[c].resize(contour.points.size());
                for (std::size_t i = 0; i < contour.points.size(); ++i)
                    insets[c][i] = contour.points[i] -
                        contour.corner_normals[i] *
                            (inset * contour.offset_scale[i]);
            }
            std::vector<Triangle> triangles;
            for (std::size_t c = 0; c < total; ++c) {
                if (is_hole[c])
                    continue;
                std::vector<std::vector<QPointF>> holes;
                for (std::size_t h = 0; h < total; ++h)
                    if (is_hole[h] && parent[h] == static_cast<int>(c))
                        holes.push_back(insets[h]);
                triangulate(insets[c], std::move(holes), triangles);
            }
            for (const Triangle &triangle : triangles) {
                for (const QPointF &p : triangle) {
                    SideVertex v;
                    v.x = static_cast<float>(p.x());
                    v.y = static_cast<float>(p.y());
                    v.z = static_cast<float>(z);
                    v.normal_z = static_cast<float>(normal_z);
                    v.sample_x = v.x;
                    v.sample_y = v.y;
                    vertices.push_back(v);
                }
            }
        };
        if (section.front_inset > 0.0)
            emit_cap(section.front_inset, 0.0, -1.0);
        if (section.back_inset > 0.0)
            emit_cap(section.back_inset, depth, 1.0);
    }
    return vertices;
}

} // namespace fxm::extrusion
