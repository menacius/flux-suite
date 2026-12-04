#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

/* A hand-drawn bevel profile, shared by the model, the extrusion mesh and the
 * curve editor.
 *
 * The profile is a cross-section in a unit square: x runs from 0 at the edge of
 * the flat face to 1 where the bevel meets the straight wall, y from 1 at the
 * level of the face down to 0 at the start of the wall. The first point is
 * always (0, 1), the last (1, 0), and x never decreases along the path, so the
 * surface stays a single-valued function of the distance from the outline.
 *
 * A corner point joins its neighbours with straight lines. A smooth point
 * rounds the path through it; a smooth first point leaves along the face and a
 * smooth last point arrives along the wall. */
struct BevelCurvePoint {
    double x = 0.0;
    double y = 0.0;
    bool smooth = false;

    bool operator==(const BevelCurvePoint &other) const
    {
        return x == other.x && y == other.y && smooth == other.smooth;
    }
};

namespace fxm::bevel_curve {

constexpr std::size_t kMaximumPoints = 24;
/* Smallest horizontal distance between points; a step is a very steep line. */
constexpr double kMinimumGap = 0.01;

inline std::vector<BevelCurvePoint> straight()
{
    return {{0.0, 1.0, false}, {1.0, 0.0, false}};
}

/* Brings any authored or loaded list into the form described above. */
inline std::vector<BevelCurvePoint> sanitized(std::vector<BevelCurvePoint> points)
{
    if (points.size() < 2)
        return straight();
    const bool first_smooth = points.front().smooth;
    const bool last_smooth = points.back().smooth;
    std::vector<BevelCurvePoint> inner(points.begin() + 1, points.end() - 1);
    std::stable_sort(inner.begin(), inner.end(),
                     [](const BevelCurvePoint &a, const BevelCurvePoint &b) {
                         return a.x < b.x;
                     });
    std::vector<BevelCurvePoint> result {{0.0, 1.0, first_smooth}};
    for (BevelCurvePoint point : inner) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
            result.size() + 1 >= kMaximumPoints)
            continue;
        point.x = std::max(point.x, result.back().x + kMinimumGap);
        if (point.x > 1.0 - kMinimumGap)
            continue;
        point.y = std::clamp(point.y, 0.0, 1.0);
        result.push_back(point);
    }
    result.push_back({1.0, 0.0, last_smooth});
    return result;
}

/* Cubic Bezier controls of the span from point i to point i + 1. */
struct Span {
    double x[4];
    double y[4];

    void evaluate(double t, double &px, double &py) const
    {
        const double s = 1.0 - t;
        const double a = s * s * s, b = 3.0 * s * s * t;
        const double c = 3.0 * s * t * t, d = t * t * t;
        px = a * x[0] + b * x[1] + c * x[2] + d * x[3];
        py = a * y[0] + b * y[1] + c * y[2] + d * y[3];
    }

    void derivative(double t, double &dx, double &dy) const
    {
        const double s = 1.0 - t;
        const double a = 3.0 * s * s, b = 6.0 * s * t, c = 3.0 * t * t;
        dx = a * (x[1] - x[0]) + b * (x[2] - x[1]) + c * (x[3] - x[2]);
        dy = a * (y[1] - y[0]) + b * (y[2] - y[1]) + c * (y[3] - y[2]);
    }
};

inline bool span_is_curved(const std::vector<BevelCurvePoint> &points,
                           std::size_t i)
{
    return points[i].smooth || points[i + 1].smooth;
}

inline Span span(const std::vector<BevelCurvePoint> &points, std::size_t i)
{
    /* Length of a handle that turns a quarter circle. */
    constexpr double kCircle = 0.5522847498;
    const BevelCurvePoint &a = points[i];
    const BevelCurvePoint &b = points[i + 1];
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double length = std::hypot(dx, dy);
    Span result {{a.x, a.x + dx / 3.0, b.x - dx / 3.0, b.x},
                 {a.y, a.y + dy / 3.0, b.y - dy / 3.0, b.y}};
    auto through = [&](std::size_t at, double sign, int handle) {
        const BevelCurvePoint &before = points[at - 1];
        const BevelCurvePoint &after = points[at + 1];
        const double tx = after.x - before.x, ty = after.y - before.y;
        const double size = std::hypot(tx, ty);
        if (size < 1.0e-9)
            return;
        const BevelCurvePoint &point = points[at];
        result.x[handle] = point.x + sign * tx / size * length / 3.0;
        result.y[handle] = point.y + sign * ty / size * length / 3.0;
    };
    if (a.smooth) {
        if (i == 0) {
            result.x[1] = a.x + dx * kCircle;
            result.y[1] = a.y;
        } else {
            through(i, 1.0, 1);
        }
    }
    if (b.smooth) {
        if (i + 2 == points.size()) {
            result.x[2] = b.x;
            result.y[2] = b.y - dy * kCircle;
        } else {
            through(i + 1, -1.0, 2);
        }
    }
    /* Handles inside the span keep x monotonic and the path in the square. */
    for (int handle = 1; handle <= 2; ++handle) {
        result.x[handle] = std::clamp(result.x[handle], a.x, b.x);
        result.y[handle] = std::clamp(result.y[handle], 0.0, 1.0);
    }
    return result;
}

} // namespace fxm::bevel_curve
