#include "extrusion-mesh.h"

#include <QPointF>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace fxm::extrusion {
namespace {

/* Curves are flattened at this magnification so large titles stay round. */
constexpr double kFlattenScale = 8.0;
/* Path booleans leave tiny edges that only make slivers. */
constexpr double kMinimumEdge = 0.12;
/* Neighbouring edges turning less than 35 degrees share a smooth normal. */
constexpr double kSmoothCosine = 0.81915204;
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

struct Contour {
    std::vector<QPointF> points;
    std::vector<QPointF> edge_normals;
    std::vector<QPointF> corner_normals;
    std::vector<QPointF> samples;
    std::vector<bool> smooth;
    /* Shared normal of the facet each edge belongs to, for flat shading. */
    std::vector<QPointF> facet_normals;
};

/* Groups consecutive edges of a curve into facets that turn at most `angle`.
 * A straight edge between two corners keeps its own normal. */
void assign_facet_normals(Contour &contour, double angle)
{
    const std::size_t count = contour.points.size();
    contour.facet_normals = contour.edge_normals;
    std::size_t start = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!contour.smooth[i]) {
            start = i;
            break;
        }
    }
    const double limit = std::cos(std::clamp(angle, 0.01, kHalfPi));
    std::size_t done = 0;
    while (done < count) {
        const std::size_t first = (start + done) % count;
        std::size_t length = 1;
        while (done + length < count) {
            const std::size_t edge = (start + done + length) % count;
            if (!contour.smooth[edge] ||
                dot(contour.edge_normals[edge],
                    contour.edge_normals[first]) < limit)
                break;
            ++length;
        }
        QPointF sum;
        for (std::size_t k = 0; k < length; ++k) {
            const std::size_t edge = (first + k) % count;
            const QPointF span = contour.points[(edge + 1) % count] -
                contour.points[edge];
            sum += contour.edge_normals[edge] *
                std::hypot(span.x(), span.y());
        }
        const QPointF normal = normalized(sum, contour.edge_normals[first]);
        for (std::size_t k = 0; k < length; ++k)
            contour.facet_normals[(first + k) % count] = normal;
        done += length;
    }
}

/* ---------------------------------------------------------------------- */
/* Bevelled solids.                                                        */
/* ---------------------------------------------------------------------- */

/* The bevel is a height field over the inside of the outline: every point is
 * recessed according to its distance from the nearest edge. Unlike offsetting
 * the outline inwards, this cannot fold over itself, whatever the bevel width
 * is compared to the thickness of a stroke: where the two sides of a thin part
 * are closer than the bevel, their slopes simply meet in a ridge.
 *
 * The inside is cut into columns of a regular grid and each column into
 * horizontal slabs at every outline vertex, outline crossing and grid line.
 * All pieces are trapezoids with exact outline sides; no general polygon
 * triangulation is involved, and the walls reuse the very same outline
 * points, so the solid is closed. */

struct Segment {
    QPointF a;
    QPointF b;
    QPointF normal_a; /* shading normal at a */
    QPointF normal_b;
    QPointF normal;   /* of the straight edge */
    QPointF facet;
    QPointF sample_a;
    QPointF sample_b;
    /* The outline edge this piece of it was cut from: pieces of one edge lie
     * on the same straight line. */
    int line = -1;
};

/* Coordinates are snapped to this lattice, so shared points match exactly. */
constexpr double kSnap = 1.0 / 512.0;

std::int64_t lattice(double v)
{
    return static_cast<std::int64_t>(std::llround(v / kSnap));
}

struct PointKey {
    std::int64_t x;
    std::int64_t y;
    bool operator==(const PointKey &o) const { return x == o.x && y == o.y; }
};

struct PointHash {
    std::size_t operator()(const PointKey &k) const
    {
        return std::hash<std::int64_t>()(k.x * 1000003 ^ k.y);
    }
};

/* Segments bucketed in square bins, for distance queries up to one bin. */
class SegmentBins {
public:
    SegmentBins(const std::vector<Segment> &segments, double size)
        : segments_(segments), size_(size)
    {
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const Segment &s = segments[i];
            for (std::int64_t y = bin(std::min(s.a.y(), s.b.y()));
                 y <= bin(std::max(s.a.y(), s.b.y())); ++y)
                for (std::int64_t x = bin(std::min(s.a.x(), s.b.x()));
                     x <= bin(std::max(s.a.x(), s.b.x())); ++x)
                    bins_[{x, y}].push_back(i);
        }
    }

    /* Distance to the outline, saturating at the bin size. `segment` stays
     * unchanged when nothing is that close. */
    double nearest(const QPointF &p, std::size_t &segment, double &t) const
    {
        double best = size_ * size_;
        for (std::int64_t y = bin(p.y()) - 1; y <= bin(p.y()) + 1; ++y) {
            for (std::int64_t x = bin(p.x()) - 1; x <= bin(p.x()) + 1; ++x) {
                const auto found = bins_.find({x, y});
                if (found == bins_.end())
                    continue;
                for (const std::size_t i : found->second) {
                    const Segment &s = segments_[i];
                    const QPointF edge = s.b - s.a;
                    const double length = dot(edge, edge);
                    const double at = length > 0.0
                        ? std::clamp(dot(p - s.a, edge) / length, 0.0, 1.0)
                        : 0.0;
                    const QPointF d = p - (s.a + edge * at);
                    const double distance = dot(d, d);
                    if (distance < best) {
                        best = distance;
                        segment = i;
                        t = at;
                    }
                }
            }
        }
        return std::sqrt(best);
    }

private:
    std::int64_t bin(double v) const
    {
        return static_cast<std::int64_t>(std::floor(v / size_));
    }

    const std::vector<Segment> &segments_;
    double size_;
    std::unordered_map<PointKey, std::vector<std::size_t>, PointHash> bins_;
};

struct Corner {
    QPointF position;
    double distance = 0.0;
    int segment = -1; /* outline segment the point lies on */
    double t = 0.0;
    int nearest = -1; /* segment whose line gives the distance */
};

/* One normal for every position, weighted by the angle each triangle covers
 * there, so no edge of the solid shows in the shading. */
void smooth_normals(std::vector<SideVertex> &vertices)
{
    struct Key {
        std::int64_t x, y, z;
        bool operator==(const Key &o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct Hash {
        std::size_t operator()(const Key &k) const
        {
            return std::hash<std::int64_t>()((k.x * 1000003 ^ k.y) * 1000003 ^ k.z);
        }
    };
    auto key = [](const SideVertex &v) {
        return Key {lattice(v.x), lattice(v.y), lattice(v.z)};
    };
    std::unordered_map<Key, std::array<double, 3>, Hash> sums;
    sums.reserve(vertices.size() / 3);
    for (std::size_t i = 0; i + 2 < vertices.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            const SideVertex &a = vertices[i + k];
            const SideVertex &b = vertices[i + (k + 1) % 3];
            const SideVertex &c = vertices[i + (k + 2) % 3];
            const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
            const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
            const double lengths = std::sqrt((ux * ux + uy * uy + uz * uz) *
                                             (vx * vx + vy * vy + vz * vz));
            if (!(lengths > 1.0e-12))
                continue;
            const double angle = std::acos(
                std::clamp((ux * vx + uy * vy + uz * vz) / lengths, -1.0, 1.0));
            auto &sum = sums[key(a)];
            sum[0] += a.normal_x * angle;
            sum[1] += a.normal_y * angle;
            sum[2] += a.normal_z * angle;
        }
    }
    for (SideVertex &v : vertices) {
        const auto found = sums.find(key(v));
        if (found == sums.end())
            continue;
        const auto &sum = found->second;
        const double length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] +
                                        sum[2] * sum[2]);
        if (!(length > 1.0e-9))
            continue;
        v.normal_x = static_cast<float>(sum[0] / length);
        v.normal_y = static_cast<float>(sum[1] / length);
        v.normal_z = static_cast<float>(sum[2] / length);
    }
}

/* Walls, bevel slopes and flat faces of every bevelled side. */
void emit_bevel_solid(const std::vector<Contour> &contours,
                      const BevelProfile &bevel, double depth,
                      double sample_inset, std::vector<SideVertex> &vertices)
{
    const double width = bevel.width;
    const bool both = bevel.front && bevel.back;
    BevelProfile profile = bevel;
    profile.height = std::min(bevel.height, both ? depth * 0.5 : depth);
    if (bevel.chisel)
        profile.curvature = 0.0;
    const double height = profile.height;

    auto snapped = [](const QPointF &p) {
        return QPointF(lattice(p.x()) * kSnap, lattice(p.y()) * kSnap);
    };
    double area = 0.0;
    double half_thickness = 1.0e300;
    for (const Contour &contour : contours) {
        const double length = perimeter(contour.points);
        area += std::abs(signed_area(contour.points));
        if (length > 1.0e-6)
            half_thickness = std::min(
                half_thickness,
                std::abs(signed_area(contour.points)) / length);
    }
    /* The strongest simplification samples corners and curves more coarsely. */
    const bool coarse = bevel.simplify >= 2;
    const double maximum_cells = coarse ? 3500.0 : 6000.0;
    const double cell = std::max(
        coarse ? std::clamp(std::min(width, half_thickness) / 2.0, 1.5, 9.0)
               : std::clamp(std::min(width, half_thickness) / 2.5, 1.5, 7.0),
        std::sqrt(area / maximum_cells));

    /* No segment crosses a column line: it is cut there, on the exact line,
     * so both columns see the same point. */
    std::vector<Segment> segments;
    double left = 1.0e300, right = -1.0e300;
    double top = 1.0e300, bottom = -1.0e300;
    int line = 0;
    for (const Contour &contour : contours) {
        const std::size_t count = contour.points.size();
        for (std::size_t i = 0; i < count; ++i, ++line) {
            const std::size_t j = (i + 1) % count;
            const QPointF a = snapped(contour.points[i]);
            const QPointF b = snapped(contour.points[j]);
            const QPointF &normal = contour.edge_normals[i];
            const QPointF start = contour.smooth[i]
                ? contour.corner_normals[i] : normal;
            const QPointF end = contour.smooth[j]
                ? contour.corner_normals[j] : normal;
            std::vector<double> cuts {0.0, 1.0};
            if (std::abs(b.x() - a.x()) > kSnap) {
                const double low = std::min(a.x(), b.x());
                const double high = std::max(a.x(), b.x());
                for (double k = std::floor(low / cell) + 1.0;
                     k * cell < high; k += 1.0) {
                    const double x = lattice(k * cell) * kSnap;
                    if (x > low && x < high)
                        cuts.push_back((x - a.x()) / (b.x() - a.x()));
                }
                std::sort(cuts.begin(), cuts.end());
            }
            auto point = [&](double t) {
                return t <= 0.0 ? a : t >= 1.0 ? b : snapped(a + (b - a) * t);
            };
            auto shading = [&](double t) {
                return normalized(start * (1.0 - t) + end * t, normal);
            };
            auto sample = [&](double t) {
                return t <= 0.0 ? contour.samples[i]
                    : t >= 1.0 ? contour.samples[j]
                    : point(t) - normal * sample_inset;
            };
            for (std::size_t c = 0; c + 1 < cuts.size(); ++c) {
                const double t0 = cuts[c], t1 = cuts[c + 1];
                Segment s;
                s.a = point(t0);
                s.b = point(t1);
                if (s.a == s.b)
                    continue;
                s.normal = normal;
                s.normal_a = shading(t0);
                s.normal_b = shading(t1);
                s.facet = contour.facet_normals[i];
                s.sample_a = sample(t0);
                s.sample_b = sample(t1);
                s.line = line;
                left = std::min({left, s.a.x(), s.b.x()});
                right = std::max({right, s.a.x(), s.b.x()});
                top = std::min({top, s.a.y(), s.b.y()});
                bottom = std::max({bottom, s.a.y(), s.b.y()});
                segments.push_back(s);
            }
        }
    }
    if (segments.empty() || !(right > left) || !(bottom > top))
        return;
    const double reach = std::max(width, cell) + 2.0 * cell;
    const SegmentBins bins(segments, reach);

    struct Reach {
        double distance = 0.0;
        int segment = -1; /* set when the foot lies on its straight edge */
    };
    std::unordered_map<PointKey, Reach, PointHash> distances;
    /* Distance to the line of a segment, positive inside. */
    auto line_distance = [&](int segment, const QPointF &p) {
        const Segment &s = segments[static_cast<std::size_t>(segment)];
        return dot(s.a - p, s.normal);
    };
    auto reach_at = [&](const QPointF &p) {
        const PointKey key {lattice(p.x()), lattice(p.y())};
        const auto found = distances.find(key);
        if (found != distances.end())
            return found->second;
        std::size_t segment = segments.size();
        double t = 0.0;
        Reach result;
        result.distance = bins.nearest(p, segment, t);
        if (result.distance < 2.0 * kSnap)
            result.distance = 0.0;
        if (segment < segments.size() &&
            std::abs(line_distance(static_cast<int>(segment), p) -
                     result.distance) < 0.02)
            result.segment = static_cast<int>(segment);
        distances.emplace(key, result);
        return result;
    };

    /* ---- Cut the inside into trapezoids. ---- */
    std::vector<std::vector<Corner>> pieces;
    /* Where each piece lies: its column, its slab, and what bounds it on the
     * left and right (an outline segment, or -1 for the column line). */
    struct PieceInfo {
        std::int64_t column;
        std::int64_t y0;
        std::int64_t y1;
        int left;
        int right;
    };
    std::vector<PieceInfo> piece_info;
    const std::int64_t first_column =
        static_cast<std::int64_t>(std::floor(left / cell));
    const std::int64_t last_column =
        static_cast<std::int64_t>(std::floor(right / cell));
    const std::size_t columns =
        static_cast<std::size_t>(last_column - first_column + 1);
    std::vector<std::vector<std::size_t>> in_column(columns);
    std::vector<std::size_t> column_of(segments.size());
    /* Segments by horizontal band of one cell, so the inside parity of a slab
     * only visits the segments that can cross it. */
    const std::int64_t first_band =
        static_cast<std::int64_t>(std::floor(top / cell));
    const std::int64_t last_band =
        static_cast<std::int64_t>(std::floor(bottom / cell));
    std::vector<std::vector<std::size_t>> in_band(
        static_cast<std::size_t>(last_band - first_band + 1));
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const Segment &s = segments[i];
        const std::int64_t c = static_cast<std::int64_t>(
            std::floor((s.a.x() + s.b.x()) * 0.5 / cell + 1.0e-6));
        column_of[i] = static_cast<std::size_t>(std::clamp<std::int64_t>(
            c - first_column, 0, static_cast<std::int64_t>(columns) - 1));
        in_column[column_of[i]].push_back(i);
        const std::int64_t from = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::floor(std::min(s.a.y(), s.b.y()) / cell)),
            first_band, last_band);
        const std::int64_t to = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::floor(std::max(s.a.y(), s.b.y()) / cell)),
            first_band, last_band);
        for (std::int64_t b = from; b <= to; ++b)
            in_band[static_cast<std::size_t>(b - first_band)].push_back(i);
    }
    auto x_at = [&](const Segment &s, double y) {
        if (lattice(y) == lattice(s.a.y()))
            return s.a.x();
        if (lattice(y) == lattice(s.b.y()))
            return s.b.x();
        return s.a.x() +
            (s.b.x() - s.a.x()) * (y - s.a.y()) / (s.b.y() - s.a.y());
    };
    for (std::size_t column = 0; column < columns; ++column) {
        const double x0 =
            lattice((first_column + static_cast<std::int64_t>(column)) * cell) *
            kSnap;
        const double x1 =
            lattice((first_column + static_cast<std::int64_t>(column) + 1) *
                    cell) * kSnap;
        std::vector<std::int64_t> events;
        for (double y = std::floor(top / cell) * cell; y < bottom + cell;
             y += cell)
            events.push_back(lattice(y));
        /* Outline points of this column and those on its two lines. */
        for (std::size_t c = column > 0 ? column - 1 : 0;
             c <= std::min(column + 1, columns - 1); ++c)
            for (const std::size_t i : in_column[c])
                for (const QPointF &p : {segments[i].a, segments[i].b})
                    if (p.x() >= x0 && p.x() <= x1)
                        events.push_back(lattice(p.y()));
        std::sort(events.begin(), events.end());
        events.erase(std::unique(events.begin(), events.end()), events.end());

        for (std::size_t e = 0; e + 1 < events.size(); ++e) {
            const double y0 = events[e] * kSnap;
            const double y1 = events[e + 1] * kSnap;
            const double middle = (y0 + y1) * 0.5;
            /* Every outline crossing of this slab, over the whole row, so the
             * inside parity at the column edge is exact. */
            struct Cross { double x; std::size_t segment; };
            std::vector<Cross> inner;
            bool inside = false;
            const std::int64_t band = std::clamp<std::int64_t>(
                static_cast<std::int64_t>(std::floor(middle / cell)),
                first_band, last_band);
            for (const std::size_t i :
                 in_band[static_cast<std::size_t>(band - first_band)]) {
                const std::size_t c = column_of[i];
                if (c > column)
                    continue;
                const Segment &s = segments[i];
                if ((s.a.y() > middle) == (s.b.y() > middle))
                    continue;
                if (c < column)
                    inside = !inside;
                else
                    inner.push_back({x_at(s, middle), i});
            }
            std::sort(inner.begin(), inner.end(),
                      [](const Cross &a, const Cross &b) { return a.x < b.x; });
            auto side = [&](int index, double y) {
                Corner corner;
                if (index < 0) {
                    corner.position = QPointF(x0, y);
                } else if (index >= static_cast<int>(inner.size())) {
                    corner.position = QPointF(x1, y);
                } else {
                    const std::size_t i = inner[index].segment;
                    const Segment &s = segments[i];
                    corner.position = snapped(QPointF(
                        std::clamp(x_at(s, y), x0, x1), y));
                    const QPointF edge = s.b - s.a;
                    corner.segment = static_cast<int>(i);
                    corner.t = std::clamp(
                        dot(corner.position - s.a, edge) /
                            std::max(1.0e-12, dot(edge, edge)),
                        0.0, 1.0);
                }
                return corner;
            };
            const int count = static_cast<int>(inner.size());
            for (int k = -1; k < count; ++k) {
                if (k >= 0)
                    inside = !inside;
                if (!inside)
                    continue;
                pieces.push_back({side(k, y0), side(k + 1, y0),
                                  side(k + 1, y1), side(k, y1)});
                piece_info.push_back(
                    {static_cast<std::int64_t>(column), events[e],
                     events[e + 1],
                     k < 0 ? -1 : static_cast<int>(inner[k].segment),
                     k + 1 >= count
                         ? -1 : static_cast<int>(inner[k + 1].segment)});
            }
        }
    }

    /* ---- Join pieces that carry the very same surface. ----
     * Where the height field is the flat face, or the slope of one straight
     * edge, it is a single plane, so neighbouring pieces there become one and
     * the shape does not change. Every corner of the original pieces is
     * tested, so nothing is assumed between them that the full grid did not
     * assume. The neighbours' points on shared lines are still collected
     * below, so the surface stays closed. */
    if (bevel.simplify >= 1 && pieces.size() > 1) {
        constexpr int kMixed = -3;
        constexpr int kPlateau = -2;
        std::vector<int> kind(pieces.size(), kMixed);
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            bool plateau = true;
            int shared = -1;
            bool one_line = true;
            for (const Corner &corner : pieces[i]) {
                const Reach r = reach_at(corner.position);
                plateau = plateau && r.distance >= width;
                const int line_id =
                    r.segment >= 0 ? segments[r.segment].line : -1;
                if (line_id < 0 || (shared >= 0 && line_id != shared))
                    one_line = false;
                shared = line_id;
            }
            kind[i] = plateau ? kPlateau : one_line ? shared : kMixed;
        }
        auto same = [](const Corner &a, const Corner &b) {
            return lattice(a.position.x()) == lattice(b.position.x()) &&
                lattice(a.position.y()) == lattice(b.position.y());
        };
        std::vector<char> alive(pieces.size(), 1);
        std::vector<std::size_t> order(pieces.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return piece_info[a].column != piece_info[b].column
                ? piece_info[a].column < piece_info[b].column
                : piece_info[a].y0 < piece_info[b].y0;
        });

        /* Down each column: the same two sides, slab after slab. */
        struct VerticalKey {
            std::int64_t column, y0;
            int left, right;
            bool operator<(const VerticalKey &o) const
            {
                return std::tie(column, y0, left, right) <
                    std::tie(o.column, o.y0, o.left, o.right);
            }
        };
        std::map<VerticalKey, std::size_t> below;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const PieceInfo &p = piece_info[i];
            below[{p.column, p.y0, p.left, p.right}] = i;
        }
        for (const std::size_t i : order) {
            if (!alive[i] || kind[i] == kMixed)
                continue;
            for (;;) {
                PieceInfo &p = piece_info[i];
                const auto next = below.find({p.column, p.y1, p.left, p.right});
                if (next == below.end())
                    break;
                const std::size_t j = next->second;
                if (j == i || !alive[j] || kind[j] != kind[i] ||
                    !same(pieces[i][3], pieces[j][0]) ||
                    !same(pieces[i][2], pieces[j][1]))
                    break;
                pieces[i][2] = pieces[j][2];
                pieces[i][3] = pieces[j][3];
                p.y1 = piece_info[j].y1;
                alive[j] = 0;
            }
        }

        /* Across columns: the same slab on both sides of a column line. */
        struct AcrossKey {
            std::int64_t column, y0, y1;
            bool operator<(const AcrossKey &o) const
            {
                return std::tie(column, y0, y1) <
                    std::tie(o.column, o.y0, o.y1);
            }
        };
        std::map<AcrossKey, std::size_t> starting;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const PieceInfo &p = piece_info[i];
            if (alive[i] && p.left < 0)
                starting[{p.column, p.y0, p.y1}] = i;
        }
        for (const std::size_t i : order) {
            if (!alive[i] || kind[i] == kMixed)
                continue;
            for (;;) {
                PieceInfo &p = piece_info[i];
                if (p.right >= 0)
                    break;
                const auto next = starting.find({p.column + 1, p.y0, p.y1});
                if (next == starting.end())
                    break;
                const std::size_t j = next->second;
                if (j == i || !alive[j] || kind[j] != kind[i] ||
                    !same(pieces[i][1], pieces[j][0]) ||
                    !same(pieces[i][2], pieces[j][3]))
                    break;
                pieces[i][1] = pieces[j][1];
                pieces[i][2] = pieces[j][2];
                p.column = piece_info[j].column;
                p.right = piece_info[j].right;
                alive[j] = 0;
            }
        }

        std::vector<std::vector<Corner>> joined;
        joined.reserve(pieces.size());
        for (std::size_t i = 0; i < pieces.size(); ++i)
            if (alive[i])
                joined.push_back(std::move(pieces[i]));
        pieces = std::move(joined);
    }

    /* ---- Join neighbours: collect the points of every shared line. ---- */
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> rows;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> verticals;
    std::vector<std::vector<double>> on_segment(segments.size(), {0.0, 1.0});
    std::unordered_map<std::int64_t, char> column_lines;
    for (std::size_t column = 0; column <= columns; ++column)
        column_lines[lattice(
            (first_column + static_cast<std::int64_t>(column)) * cell)] = 1;
    for (const auto &piece : pieces) {
        for (const Corner &corner : piece) {
            const std::int64_t x = lattice(corner.position.x());
            const std::int64_t y = lattice(corner.position.y());
            rows[y].push_back(x);
            if (column_lines.count(x))
                verticals[x].push_back(y);
            if (corner.segment >= 0)
                on_segment[corner.segment].push_back(corner.t);
        }
    }
    for (auto *lines : {&rows, &verticals}) {
        for (auto &line : *lines) {
            std::sort(line.second.begin(), line.second.end());
            line.second.erase(
                std::unique(line.second.begin(), line.second.end()),
                line.second.end());
        }
    }
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const Segment &s = segments[i];
        if (lattice(s.a.y()) != lattice(s.b.y()) ||
            lattice(s.a.x()) == lattice(s.b.x()))
            continue;
        const auto row = rows.find(lattice(s.a.y()));
        if (row == rows.end())
            continue;
        for (const std::int64_t x : row->second) {
            const double t = (x * kSnap - s.a.x()) / (s.b.x() - s.a.x());
            if (t > 0.0 && t < 1.0)
                on_segment[i].push_back(t);
        }
    }

    /* ---- Straight walls. ---- */
    const double wall_start = bevel.front ? height : 0.0;
    const double wall_stop =
        std::max(wall_start, bevel.back ? depth - height : depth);
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const Segment &s = segments[i];
        auto &stations = on_segment[i];
        std::sort(stations.begin(), stations.end());
        if (!(wall_stop - wall_start > 1.0e-6))
            continue;
        double previous = 0.0;
        for (const double t : stations) {
            if (t - previous < 1.0e-6)
                continue;
            auto vertex = [&](double at, double z) {
                const QPointF position = s.a + (s.b - s.a) * at;
                const QPointF normal = bevel.shade == BevelProfile::Flat ? s.facet
                    : normalized(s.normal_a * (1.0 - at) + s.normal_b * at,
                                 s.normal);
                const QPointF sample = at <= 0.0 ? s.sample_a
                    : at >= 1.0 ? s.sample_b
                    : position - s.normal * sample_inset;
                SideVertex v;
                v.x = static_cast<float>(position.x());
                v.y = static_cast<float>(position.y());
                v.z = static_cast<float>(z);
                v.normal_x = static_cast<float>(normal.x());
                v.normal_y = static_cast<float>(normal.y());
                v.sample_x = static_cast<float>(sample.x());
                v.sample_y = static_cast<float>(sample.y());
                return v;
            };
            vertices.push_back(vertex(previous, wall_start));
            vertices.push_back(vertex(t, wall_start));
            vertices.push_back(vertex(t, wall_stop));
            vertices.push_back(vertex(previous, wall_start));
            vertices.push_back(vertex(t, wall_stop));
            vertices.push_back(vertex(previous, wall_stop));
            previous = t;
        }
    }

    /* ---- Slopes and flat faces. ---- */
    auto corner_at = [&](const QPointF &p) {
        const Reach r = reach_at(p);
        Corner corner;
        corner.position = p;
        corner.distance = r.distance;
        corner.nearest = r.segment;
        return corner;
    };

    /* Level lines of the distance field, from the outline to the flat face. */
    const std::vector<BevelBand> bands = bevel_profile_bands(profile);

    /* Direction in the layer plane that the slope under `p` faces. */
    auto outward = [&](const QPointF &p, const QPointF &centroid, int fixed) {
        if (fixed >= 0) {
            const Segment &s = segments[static_cast<std::size_t>(fixed)];
            if (bevel.shade == BevelProfile::Flat)
                return s.facet;
            const QPointF edge = s.b - s.a;
            const double at = std::clamp(
                dot(p - s.a, edge) / std::max(1.0e-12, dot(edge, edge)),
                0.0, 1.0);
            return normalized(s.normal_a * (1.0 - at) + s.normal_b * at,
                              s.normal);
        }
        std::size_t segment = segments.size();
        double t = 0.0;
        const QPointF probe = p * 0.85 + centroid * 0.15;
        bins.nearest(probe, segment, t);
        if (segment >= segments.size())
            return QPointF(0.0, 0.0);
        const Segment &s = segments[segment];
        if (bevel.shade == BevelProfile::Flat)
            return s.facet;
        if (t > 1.0e-3 && t < 1.0 - 1.0e-3)
            return normalized(s.normal_a * (1.0 - t) + s.normal_b * t,
                              s.normal);
        const QPointF end = t < 0.5 ? s.a : s.b;
        const QPointF &smooth = t < 0.5 ? s.normal_a : s.normal_b;
        if (dot(smooth, s.normal) < 0.9999999)
            return smooth;
        return normalized(end - probe, s.normal);
    };

    auto clip = [](const std::vector<Corner> &polygon, double level,
                   bool keep_above) {
        std::vector<Corner> result;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Corner &from = polygon[i];
            const Corner &to = polygon[(i + 1) % polygon.size()];
            const double a = keep_above ? from.distance - level
                                        : level - from.distance;
            const double b = keep_above ? to.distance - level
                                        : level - to.distance;
            if (a >= 0.0)
                result.push_back(from);
            if (a * b < 0.0) {
                const double t = a / (a - b);
                result.push_back({from.position +
                                      (to.position - from.position) * t,
                                  level});
            }
        }
        return result;
    };

    auto add_band = [&](const std::vector<Corner> &polygon,
                        const BevelSample &outer, const BevelSample &inner,
                        bool plateau, int fixed) {
        if (polygon.size() < 3)
            return;
        QPointF centroid;
        for (const Corner &corner : polygon)
            centroid += corner.position;
        centroid /= static_cast<double>(polygon.size());
        const double d0 = width * (1.0 - outer.across);
        const double d1 = width * (1.0 - inner.across);

        std::vector<SideVertex> corners(polygon.size());
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Corner &corner = polygon[i];
            SideVertex &v = corners[i];
            v.x = static_cast<float>(corner.position.x());
            v.y = static_cast<float>(corner.position.y());
            double rise = 0.0;
            QPointF direction;
            double out = 0.0;
            double along = -1.0;
            if (!plateau) {
                direction = outward(corner.position, centroid, fixed);
                const double u = d1 - d0 > 1.0e-9
                    ? std::clamp((corner.distance - d0) / (d1 - d0), 0.0, 1.0)
                    : 0.0;
                rise = height *
                    (outer.along + (inner.along - outer.along) * u);
                const double mix = bevel.shade == BevelProfile::Flat ? 0.5 : u;
                out = outer.normal_out +
                    (inner.normal_out - outer.normal_out) * mix;
                along = outer.normal_depth +
                    (inner.normal_depth - outer.normal_depth) * mix;
                const double length = std::hypot(out, along);
                if (length > 1.0e-9) {
                    out /= length;
                    along /= length;
                }
            }
            v.z = static_cast<float>(rise);
            v.normal_x = static_cast<float>(direction.x() * out);
            v.normal_y = static_cast<float>(direction.y() * out);
            v.normal_z = static_cast<float>(along);
            /* Slopes and faces sample the artwork where they are; only close
             * to the outline do they sample just inside, past the
             * antialiased rim. */
            QPointF sample = corner.position;
            if (!plateau && corner.distance < sample_inset)
                sample -= direction * (sample_inset - corner.distance);
            v.sample_x = static_cast<float>(sample.x());
            v.sample_y = static_cast<float>(sample.y());
        }
        for (int face = 0; face < 2; ++face) {
            if (face == 0 ? !bevel.front : !bevel.back)
                continue;
            auto vertex = [&](std::size_t index) {
                SideVertex v = corners[index];
                if (face == 1) {
                    v.z = static_cast<float>(depth - v.z);
                    v.normal_z = -v.normal_z;
                }
                return v;
            };
            for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
                /* Points in a row, as on a shared line, make empty
                 * triangles. */
                const SideVertex &a = corners[0], &b = corners[i],
                                 &c = corners[i + 1];
                const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
                const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
                if (std::abs(uy * vz - uz * vy) + std::abs(uz * vx - ux * vz) +
                        std::abs(ux * vy - uy * vx) < 1.0e-5)
                    continue;
                vertices.push_back(vertex(0));
                vertices.push_back(vertex(i));
                vertices.push_back(vertex(i + 1));
            }
        }
    };

    /* A convex polygon whose distance varies linearly, cut at the levels. */
    auto add_slopes = [&](const std::vector<Corner> &whole, int fixed) {
        double low = 1.0e300, high = -1.0e300;
        for (const Corner &corner : whole) {
            low = std::min(low, corner.distance);
            high = std::max(high, corner.distance);
        }
        for (const BevelBand &band : bands) {
            const double lower = width * (1.0 - band.outer.across);
            const double upper = width * (1.0 - band.inner.across);
            /* A flat polygon, such as a sliver with every point on the
             * outline, belongs to the band that starts at its value. */
            if (upper - lower <= 1.0e-9 || low >= upper || high < lower ||
                (high <= lower && high > low))
                continue;
            add_band(clip(clip(whole, lower, true), upper, false), band.outer,
                     band.inner, false, fixed);
        }
        if (high > width)
            add_band(clip(whole, width, true), bands.back().inner,
                     bands.back().inner, true, -1);
    };

    /* Where the nearest edge changes along a triangle side to one facing
     * another way, the distance has a crease there. The point depends only on
     * the side's two ends, so both triangles sharing it agree. */
    auto crease = [&](const Corner &p, const Corner &q, Corner &result) {
        const int a = p.nearest, b = q.nearest;
        if (a < 0 || b < 0 || a == b ||
            dot(segments[a].normal, segments[b].normal) > kSmoothCosine)
            return false;
        const double g0 = line_distance(a, p.position) -
                          line_distance(b, p.position);
        const double g1 = line_distance(a, q.position) -
                          line_distance(b, q.position);
        if (!(g0 < -1.0e-6 && g1 > 1.0e-6))
            return false;
        const double t = g0 / (g0 - g1);
        result = Corner {};
        result.position = p.position + (q.position - p.position) * t;
        result.distance =
            std::max(0.0, line_distance(a, result.position));
        return true;
    };

    auto add_triangle = [&](const Corner &a, const Corner &b, const Corner &c) {
        const std::array<const Corner *, 3> corner {&a, &b, &c};
        std::array<Corner, 3> point;
        std::array<bool, 3> has {};
        int creases = 0;
        for (int k = 0; k < 3; ++k) {
            has[k] = crease(*corner[k], *corner[(k + 1) % 3], point[k]);
            creases += has[k] ? 1 : 0;
        }
        /* Level cuts need a distance that is linear over each polygon, so
         * everything is handed on as triangles. */
        auto quad = [&](const Corner &p, const Corner &q, const Corner &r,
                        const Corner &t, int segment) {
            add_slopes({p, q, r}, segment);
            add_slopes({p, r, t}, segment);
        };
        if (creases == 0) {
            add_slopes({a, b, c}, -1);
            return;
        }
        if (creases == 2) {
            /* One corner is cut off from the other two. */
            for (int k = 0; k < 3; ++k) {
                const int before = (k + 2) % 3;
                if (!has[k] || !has[before])
                    continue;
                const Corner &lone = *corner[k];
                const Corner &next = *corner[(k + 1) % 3];
                const Corner &last = *corner[before];
                const int other = next.nearest >= 0 ? next.nearest
                                                    : last.nearest;
                add_slopes({lone, point[k], point[before]}, lone.nearest);
                quad(point[k], next, last, point[before], other);
                return;
            }
        }
        if (creases == 3) {
            /* Three edges meet in one point. */
            const int i = a.nearest, j = b.nearest, k = c.nearest;
            const QPointF u = segments[j].normal - segments[i].normal;
            const QPointF v = segments[k].normal - segments[i].normal;
            const double r = dot(segments[j].a, segments[j].normal) -
                             dot(segments[i].a, segments[i].normal);
            const double q = dot(segments[k].a, segments[k].normal) -
                             dot(segments[i].a, segments[i].normal);
            const double d = cross(u, v);
            if (std::abs(d) > 1.0e-9) {
                Corner meet;
                meet.position = QPointF((r * v.y() - q * u.y()) / d,
                                        (u.x() * q - v.x() * r) / d);
                meet.distance =
                    std::max(0.0, line_distance(i, meet.position));
                for (int n = 0; n < 3; ++n)
                    quad(*corner[n], point[n], meet, point[(n + 2) % 3],
                         corner[n]->nearest);
                return;
            }
        }
        std::vector<Corner> ring;
        Corner centre;
        for (int k = 0; k < 3; ++k) {
            ring.push_back(*corner[k]);
            if (has[k])
                ring.push_back(point[k]);
        }
        for (const Corner &value : ring) {
            centre.position += value.position / double(ring.size());
            centre.distance += value.distance / double(ring.size());
        }
        for (std::size_t k = 0; k < ring.size(); ++k)
            add_slopes({ring[k], ring[(k + 1) % ring.size()], centre}, -1);
    };

    for (const auto &piece : pieces) {
        /* The outline of the piece with the points its neighbours placed on
         * the shared lines. */
        std::vector<Corner> ring;
        for (std::size_t k = 0; k < piece.size(); ++k) {
            const QPointF &from = piece[k].position;
            const QPointF &to = piece[(k + 1) % piece.size()].position;
            const std::int64_t fx = lattice(from.x()), fy = lattice(from.y());
            const std::int64_t tx = lattice(to.x()), ty = lattice(to.y());
            if (fx == tx && fy == ty)
                continue;
            ring.push_back(corner_at(from));
            const bool horizontal = fy == ty;
            if (!horizontal && !(fx == tx && column_lines.count(fx)))
                continue;
            const std::vector<std::int64_t> &line =
                horizontal ? rows[fy] : verticals[fx];
            const std::int64_t start = horizontal ? fx : fy;
            const std::int64_t stop = horizontal ? tx : ty;
            auto add = [&](std::int64_t value) {
                const QPointF p = horizontal
                    ? QPointF(value * kSnap, from.y())
                    : QPointF(from.x(), value * kSnap);
                ring.push_back(corner_at(p));
            };
            if (start < stop) {
                for (auto it = std::upper_bound(line.begin(), line.end(), start);
                     it != line.end() && *it < stop; ++it)
                    add(*it);
            } else {
                auto it = std::lower_bound(line.begin(), line.end(), start);
                while (it != line.begin() && *(it - 1) > stop)
                    add(*--it);
            }
        }
        if (ring.size() < 3)
            continue;
        QPointF centroid;
        double low = 1.0e300;
        for (const Corner &corner : ring) {
            centroid += corner.position;
            low = std::min(low, corner.distance);
        }
        centroid /= static_cast<double>(ring.size());
        double high = 0.0;
        for (const Corner &corner : ring)
            high = std::max(high, corner.distance);
        /* A piece thinner than a cell can have every point on the outline;
         * it still needs its centre. */
        /* Away from creases the distance runs straight across the piece, so
         * the whole of it is cut at the levels without a centre point. */
        bool even = low >= width;
        if (!even && high > 0.0 && ring.front().nearest >= 0) {
            const QPointF &facing = segments[ring.front().nearest].normal;
            even = std::all_of(ring.begin(), ring.end(), [&](const Corner &c) {
                return c.nearest >= 0 &&
                    dot(segments[c.nearest].normal, facing) > kSmoothCosine;
            });
        }
        for (std::size_t i = 0; even && i < ring.size(); ++i) {
            Corner unused;
            const Corner &p = ring[i], &q = ring[(i + 1) % ring.size()];
            even = !crease(p, q, unused) && !crease(q, p, unused);
        }
        if (even) {
            add_slopes(ring, -1);
        } else if (ring.size() == 3 && high > 0.0) {
            add_triangle(ring[0], ring[1], ring[2]);
        } else if (ring.size() == 4 && low > width + cell) {
            add_triangle(ring[0], ring[1], ring[2]);
            add_triangle(ring[0], ring[2], ring[3]);
        } else {
            /* A centre point follows the ridge better than a diagonal. */
            const Corner centre = corner_at(centroid);
            for (std::size_t i = 0; i < ring.size(); ++i)
                add_triangle(ring[i], ring[(i + 1) % ring.size()], centre);
        }
    }
}

} // namespace

std::string BevelProfile::key() const
{
    std::ostringstream stream;
    stream.precision(5);
    stream << std::fixed << shade << ',' << (shade == Flat ? facet_angle : 0.0) << ','
           << (chisel ? 1 : 0) << ',' << (active() ? 1 : 0);
    if (!active())
        return stream.str();
    stream << ',' << height << ',' << width << ',' << curvature << ','
           << segments << ',' << (front ? 1 : 0) << ',' << (back ? 1 : 0)
           << ",s" << simplify;
    if (!chisel && !curve.empty()) {
        stream << ',' << (sample_straight ? 1 : 0) << (sample_even ? 1 : 0);
        for (const BevelCurvePoint &point : curve)
            stream << ';' << point.x << ',' << point.y << ','
                   << (point.smooth ? 1 : 0);
    }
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

namespace {

std::vector<BevelBand> drawn_profile_bands(const BevelProfile &profile)
{
    const std::vector<BevelCurvePoint> points =
        fxm::bevel_curve::sanitized(profile.curve);
    const std::size_t spans = points.size() - 1;
    const double width = std::max(1.0e-9, profile.width);
    const double height = std::max(1.0e-9, profile.height);

    /* Length along each span in bevel units, measured on a fine polyline. */
    constexpr int kSteps = 48;
    std::vector<std::array<double, kSteps + 1>> lengths(spans);
    for (std::size_t i = 0; i < spans; ++i) {
        const fxm::bevel_curve::Span span = fxm::bevel_curve::span(points, i);
        double px = points[i].x, py = points[i].y;
        lengths[i][0] = 0.0;
        for (int k = 1; k <= kSteps; ++k) {
            double x = 0.0, y = 0.0;
            span.evaluate(double(k) / kSteps, x, y);
            lengths[i][k] = lengths[i][k - 1] +
                std::hypot((x - px) * width, (y - py) * height);
            px = x;
            py = y;
        }
    }

    std::vector<int> counts(spans, 1);
    int total = 0;
    for (std::size_t i = 0; i < spans; ++i) {
        if (fxm::bevel_curve::span_is_curved(points, i))
            counts[i] = 2;
        total += counts[i];
    }
    for (; total < std::clamp(profile.segments, 1, 16); ++total) {
        int chosen = -1;
        double best = 0.0;
        for (std::size_t i = 0; i < spans; ++i) {
            if (!profile.sample_straight &&
                !fxm::bevel_curve::span_is_curved(points, i))
                continue;
            const double need = profile.sample_even
                ? lengths[i][kSteps] / counts[i]
                : 1.0 / counts[i];
            if (chosen < 0 || need > best) {
                chosen = static_cast<int>(i);
                best = need;
            }
        }
        if (chosen < 0)
            break;
        ++counts[chosen];
    }

    std::vector<BevelBand> bands;
    for (std::size_t i = spans; i-- > 0;) {
        const fxm::bevel_curve::Span span = fxm::bevel_curve::span(points, i);
        auto parameter = [&](int k) {
            const double fraction = double(k) / counts[i];
            if (!profile.sample_even || k <= 0 || k >= counts[i])
                return fraction;
            const double target = fraction * lengths[i][kSteps];
            int step = 1;
            while (step < kSteps && lengths[i][step] < target)
                ++step;
            const double piece = lengths[i][step] - lengths[i][step - 1];
            const double part = piece > 1.0e-12
                ? (target - lengths[i][step - 1]) / piece : 0.0;
            return (step - 1 + part) / kSteps;
        };
        auto sample = [&](double t) {
            double x = 0.0, y = 0.0, dx = 0.0, dy = 0.0;
            span.evaluate(t, x, y);
            span.derivative(t, dx, dy);
            if (std::hypot(dx, dy) < 1.0e-6)
                span.derivative(std::clamp(t, 1.0e-3, 1.0 - 1.0e-3), dx, dy);
            BevelSample result;
            result.across = x;
            result.along = 1.0 - y;
            const double out = -profile.height * dy;
            const double depth = -profile.width * dx;
            const double length = std::hypot(out, depth);
            if (length > 1.0e-12) {
                result.normal_out = out / length;
                result.normal_depth = depth / length;
            }
            return result;
        };
        for (int k = counts[i]; k > 0; --k)
            bands.push_back({sample(parameter(k)), sample(parameter(k - 1))});
    }
    return bands;
}

} // namespace

std::vector<BevelBand> bevel_profile_bands(const BevelProfile &profile)
{
    if (!profile.chisel && !profile.curve.empty())
        return drawn_profile_bands(profile);
    const int count =
        profile.chisel ? 1 : std::clamp(profile.segments, 1, 16);
    std::vector<BevelBand> bands;
    for (int k = count; k > 0; --k)
        bands.push_back(
            {sample_bevel_profile(profile, double(k) / count),
             sample_bevel_profile(profile, double(k - 1) / count)});
    return bands;
}

std::vector<SideVertex> build_side_walls(const QPainterPath &outline,
                                         double depth, double sample_inset,
                                         const BevelProfile &requested)
{
    std::vector<SideVertex> vertices;
    if (outline.isEmpty() || !(depth > 0.0))
        return vertices;

    const auto polygons =
        (requested.active() ? outline.simplified() : outline)
            .toSubpathPolygons(
                QTransform::fromScale(kFlattenScale, kFlattenScale));
    std::vector<Contour> contours;
    for (const QPolygonF &polygon : polygons) {
        Contour contour;
        contour.points = clean_contour(polygon);
        const std::size_t count = contour.points.size();
        /* Path unions can leave degenerate slivers behind. */
        if (count < 3 || std::abs(signed_area(contour.points)) < 0.5)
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
        contour.smooth.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const QPointF &incoming = contour.edge_normals[(i + count - 1) % count];
            const QPointF &outgoing = contour.edge_normals[i];
            contour.corner_normals[i] = normalized(incoming + outgoing, outgoing);
            contour.smooth[i] = requested.shade == BevelProfile::Smooth ||
                dot(incoming, outgoing) > kSmoothCosine;
            const double facing = dot(contour.corner_normals[i], outgoing);
            contour.samples[i] = points[i] - contour.corner_normals[i] *
                (sample_inset / std::max(0.5, facing));
        }
        if (requested.shade == BevelProfile::Flat)
            assign_facet_normals(contour, requested.facet_angle);
        else
            contour.facet_normals = contour.edge_normals;
        contours.push_back(std::move(contour));
    }
    if (contours.empty())
        return vertices;

    if (!requested.active()) {
        for (const Contour &contour : contours) {
            const std::size_t count = contour.points.size();
            for (std::size_t i = 0; i < count; ++i) {
                auto vertex = [&](std::size_t index, double z) {
                    /* Shading normals stay hard at sharp turns. */
                    const QPointF &normal = requested.shade == BevelProfile::Flat
                        ? contour.facet_normals[i]
                        : contour.smooth[index] ? contour.corner_normals[index]
                                                : contour.edge_normals[i];
                    SideVertex v;
                    v.x = static_cast<float>(contour.points[index].x());
                    v.y = static_cast<float>(contour.points[index].y());
                    v.z = static_cast<float>(z);
                    v.normal_x = static_cast<float>(normal.x());
                    v.normal_y = static_cast<float>(normal.y());
                    v.sample_x = static_cast<float>(contour.samples[index].x());
                    v.sample_y = static_cast<float>(contour.samples[index].y());
                    return v;
                };
                const std::size_t j = (i + 1) % count;
                vertices.push_back(vertex(i, 0.0));
                vertices.push_back(vertex(j, 0.0));
                vertices.push_back(vertex(j, depth));
                vertices.push_back(vertex(i, 0.0));
                vertices.push_back(vertex(j, depth));
                vertices.push_back(vertex(i, depth));
            }
        }
        if (requested.shade == BevelProfile::Smooth)
            smooth_normals(vertices);
        return vertices;
    }

    /* A rounded or chamfered bevel keeps a flat face on most of the shape:
     * its width is limited by the mean half thickness of the solid, its area
     * over the length of its whole outline. Holes take area away and add
     * outline; they are not parts of their own, or a narrow counter such as
     * the one of a 0 would shrink the bevel of the whole glyph. A chisel is
     * meant to meet in a ridge, so it keeps the authored width. */
    BevelProfile bevel = requested;
    if (!bevel.chisel) {
        /* The flux of the position through the outline, with the outward
         * normals, is twice the enclosed area whichever contours are holes. */
        double twice_area = 0.0;
        double length = 0.0;
        for (const Contour &contour : contours) {
            const std::size_t count = contour.points.size();
            for (std::size_t i = 0; i < count; ++i) {
                const QPointF &a = contour.points[i];
                const QPointF &b = contour.points[(i + 1) % count];
                const double edge = std::hypot(b.x() - a.x(), b.y() - a.y());
                twice_area += dot((a + b) * 0.5 - contours.front().points.front(),
                                  contour.edge_normals[i]) * edge;
                length += edge;
            }
        }
        const double allowed =
            length > 1.0e-6 ? std::max(0.0, twice_area * 0.5) / length * 0.9 : 0.0;
        if (bevel.width > allowed) {
            const double scale = std::max(0.0, allowed) / bevel.width;
            /* Never drop below "active": the caller replaces the raster face
             * with these caps whenever the requested bevel is active. */
            bevel.width = std::max(1.0e-3, bevel.width * scale);
            bevel.height = std::max(1.0e-3, bevel.height * scale);
        }
    }
    emit_bevel_solid(contours, bevel, depth, sample_inset, vertices);
    if (bevel.shade == BevelProfile::Smooth)
        smooth_normals(vertices);
    return vertices;
}

IndexedMesh index_mesh(const std::vector<SideVertex> &triangles)
{
    /* Position and normal to 1/1024, the artwork sample to 1/64: finer
     * differences are rounding noise of neighbouring triangles. */
    using Key = std::array<std::int32_t, 8>;
    auto key_of = [](const SideVertex &v) {
        auto fixed = [](float value, float scale) {
            return static_cast<std::int32_t>(std::lround(value * scale));
        };
        return Key {fixed(v.x, 1024.0f), fixed(v.y, 1024.0f),
                    fixed(v.z, 1024.0f), fixed(v.normal_x, 1024.0f),
                    fixed(v.normal_y, 1024.0f), fixed(v.normal_z, 1024.0f),
                    fixed(v.sample_x, 64.0f), fixed(v.sample_y, 64.0f)};
    };
    IndexedMesh mesh;
    mesh.indices.reserve(triangles.size());
    mesh.vertices.reserve(triangles.size() / 3);
    std::size_t capacity = 16;
    while (capacity < triangles.size() * 2)
        capacity *= 2;
    /* Open addressing; a slot holds the vertex index plus one. */
    std::vector<std::uint32_t> table(capacity, 0u);
    std::vector<Key> keys;
    keys.reserve(triangles.size() / 3);
    for (const SideVertex &vertex : triangles) {
        const Key key = key_of(vertex);
        std::uint64_t hash = 1469598103934665603ull;
        for (const std::int32_t part : key)
            hash = (hash ^ static_cast<std::uint32_t>(part)) * 1099511628211ull;
        std::size_t slot = static_cast<std::size_t>(hash ^ (hash >> 32)) &
                           (capacity - 1);
        while (table[slot] != 0 && keys[table[slot] - 1] != key)
            slot = (slot + 1) & (capacity - 1);
        if (table[slot] == 0) {
            mesh.vertices.push_back(vertex);
            keys.push_back(key);
            table[slot] = static_cast<std::uint32_t>(mesh.vertices.size());
        }
        mesh.indices.push_back(table[slot] - 1);
    }
    return mesh;
}

} // namespace fxm::extrusion
