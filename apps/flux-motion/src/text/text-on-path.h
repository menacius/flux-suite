#pragma once

#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <vector>

/* Geometry for placing shaped glyph outlines along a Bezier path. Header-only
 * and renderer neutral: the compatibility raster feeds it glyph outlines in
 * glyph-local space (origin at the glyph centre on the baseline) and receives
 * outlines in the coordinate space of the supplied path. */
namespace fxm::text_path {

struct Polyline {
    std::vector<QPointF> points;
    std::vector<double> cumulative; /* cumulative[i] = length up to points[i] */
    bool closed = false;
    double length = 0.0;

    bool valid() const { return points.size() >= 2 && length > 1.0e-6; }
};

/* Uses the longest contour of the path. */
inline Polyline build_polyline(const QPainterPath &path)
{
    Polyline best;
    const QList<QPolygonF> polygons = path.toSubpathPolygons();
    for (const QPolygonF &polygon : polygons) {
        Polyline candidate;
        candidate.points.reserve(static_cast<size_t>(polygon.size()));
        for (const QPointF &point : polygon) {
            if (!candidate.points.empty()) {
                const QPointF delta = point - candidate.points.back();
                if (std::hypot(delta.x(), delta.y()) < 1.0e-9)
                    continue;
            }
            candidate.points.push_back(point);
        }
        if (candidate.points.size() < 2)
            continue;
        candidate.closed = polygon.isClosed() ||
            std::hypot(candidate.points.front().x() - candidate.points.back().x(),
                       candidate.points.front().y() - candidate.points.back().y()) < 1.0e-6;
        if (candidate.closed && candidate.points.size() > 2 &&
            std::hypot(candidate.points.front().x() - candidate.points.back().x(),
                       candidate.points.front().y() - candidate.points.back().y()) < 1.0e-6)
            candidate.points.pop_back();
        if (candidate.closed)
            candidate.points.push_back(candidate.points.front());
        candidate.cumulative.assign(candidate.points.size(), 0.0);
        for (size_t i = 1; i < candidate.points.size(); ++i) {
            const QPointF delta = candidate.points[i] - candidate.points[i - 1];
            candidate.cumulative[i] = candidate.cumulative[i - 1] +
                                      std::hypot(delta.x(), delta.y());
        }
        candidate.length = candidate.cumulative.back();
        if (candidate.length > best.length)
            best = std::move(candidate);
    }
    return best;
}

/* Position and tangent angle (radians) at arc length d. Closed contours wrap
 * when loop is true; otherwise d outside [0,length] returns false. */
inline bool sample(const Polyline &line, double d, bool loop,
                   QPointF &position, double &angle)
{
    if (!line.valid())
        return false;
    if (line.closed && loop) {
        d = std::fmod(d, line.length);
        if (d < 0.0)
            d += line.length;
    } else if (d < 0.0 || d > line.length) {
        return false;
    }
    auto it = std::upper_bound(line.cumulative.begin(), line.cumulative.end(), d);
    size_t index = static_cast<size_t>(it - line.cumulative.begin());
    if (index == 0)
        index = 1;
    if (index >= line.points.size())
        index = line.points.size() - 1;
    const QPointF a = line.points[index - 1];
    const QPointF b = line.points[index];
    const double span = line.cumulative[index] - line.cumulative[index - 1];
    const double t = span > 1.0e-12 ? (d - line.cumulative[index - 1]) / span : 0.0;
    position = a + (b - a) * std::clamp(t, 0.0, 1.0);
    angle = std::atan2(b.y() - a.y(), b.x() - a.x());
    return true;
}

/* Reverse a polyline so that arc length runs from the other end. */
inline Polyline reversed(const Polyline &line)
{
    Polyline out = line;
    std::reverse(out.points.begin(), out.points.end());
    out.cumulative.assign(out.points.size(), 0.0);
    for (size_t i = 1; i < out.points.size(); ++i) {
        const QPointF delta = out.points[i] - out.points[i - 1];
        out.cumulative[i] = out.cumulative[i - 1] + std::hypot(delta.x(), delta.y());
    }
    out.length = out.cumulative.empty() ? 0.0 : out.cumulative.back();
    return out;
}

enum class Effect { Rainbow = 0, Skew = 1, Stair = 2, Ribbon = 3 };

struct Placement {
    double distance = 0.0;      /* arc length of the glyph centre */
    double baseline_offset = 0.0; /* px, positive moves away from the path */
    Effect effect = Effect::Rainbow;
    bool loop = false;
};

/* Subdivide edges so the ribbon warp bends straight glyph edges too. */
inline QPolygonF subdivided(const QPolygonF &polygon, double max_step)
{
    QPolygonF out;
    if (polygon.size() < 2)
        return polygon;
    for (int i = 0; i < polygon.size(); ++i) {
        const QPointF a = polygon[i];
        const QPointF b = polygon[(i + 1) % polygon.size()];
        out.append(a);
        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
        const int steps = std::min(256, static_cast<int>(std::floor(length / max_step)));
        for (int s = 1; s <= steps; ++s)
            out.append(a + (b - a) * (static_cast<double>(s) / (steps + 1)));
    }
    return out;
}

/* Place a glyph outline (origin at its centre on the baseline, y down) on the
 * path. Returns false when the glyph falls off an open path. */
inline bool place_glyph(const Polyline &line, const QPainterPath &glyph,
                        const Placement &placement, QPainterPath &out)
{
    QPointF position;
    double angle = 0.0;
    if (!sample(line, placement.distance, placement.loop, position, angle))
        return false;
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    /* Unit vector pointing away from the path on the text side. */
    const QPointF up(sine, -cosine);

    switch (placement.effect) {
    case Effect::Rainbow: {
        QTransform transform;
        transform.translate(position.x() + up.x() * placement.baseline_offset,
                            position.y() + up.y() * placement.baseline_offset);
        transform.rotateRadians(angle);
        out = transform.map(glyph);
        return true;
    }
    case Effect::Stair: {
        QTransform transform;
        transform.translate(position.x(), position.y() - placement.baseline_offset);
        out = transform.map(glyph);
        return true;
    }
    case Effect::Skew: {
        const double slope = std::clamp(std::tan(angle), -8.0, 8.0);
        QTransform transform(1.0, slope, 0.0, 1.0, 0.0, 0.0);
        QTransform place;
        place.translate(position.x(), position.y() - placement.baseline_offset);
        out = place.map(transform.map(glyph));
        return true;
    }
    case Effect::Ribbon: {
        QPainterPath warped;
        warped.setFillRule(glyph.fillRule());
        for (const QPolygonF &source : glyph.toFillPolygons()) {
            const QPolygonF polygon = subdivided(source, 2.0);
            QPolygonF mapped;
            mapped.reserve(polygon.size());
            for (const QPointF &point : polygon) {
                QPointF p;
                double a = 0.0;
                if (!sample(line, placement.distance + point.x(),
                            placement.loop, p, a))
                    continue;
                const double height = -point.y() + placement.baseline_offset;
                mapped.append(QPointF(p.x() + std::sin(a) * height,
                                      p.y() - std::cos(a) * height));
            }
            if (mapped.size() >= 3) {
                mapped.append(mapped.front());
                warped.addPolygon(mapped);
                warped.closeSubpath();
            }
        }
        if (warped.isEmpty())
            return false;
        out = warped;
        return true;
    }
    }
    return false;
}

} // namespace fxm::text_path
