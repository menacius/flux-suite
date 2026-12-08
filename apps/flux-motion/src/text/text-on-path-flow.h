#pragma once

#include "layer-model.h"
#include "text-on-path.h"
#include "title-text-layout.h"

#include <QPointF>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

/* How a shaped text layout flows along a path: shared by the raster that draws
 * the glyphs and by the editor overlay that draws the caret and selection, so
 * both always agree. All coordinates are in the text layer's local space. */
namespace fxm::text_path {

struct Flow {
    Polyline line;
    std::vector<double> line_origin_x; /* leftmost cluster x of each line */
    std::vector<double> line_shift;    /* arc offset of each chained line */
    double base = 0.0;                 /* arc distance of the first glyph */
    double stretch = 1.0;              /* "fit text to path" factor */
    double ascent = 0.0;
    bool valid = false;
};

inline Flow build_flow(const Layer &layer, const QPainterPath &path,
                       const TextLayoutData &layout)
{
    Flow flow;
    flow.line = build_polyline(path);
    if (layer.text_path_reverse && flow.line.valid())
        flow.line = reversed(flow.line);
    if (!flow.line.valid())
        return flow;

    const size_t line_count = layout.lines.size();
    flow.line_origin_x.assign(line_count, std::numeric_limits<double>::max());
    std::vector<double> line_end(line_count, std::numeric_limits<double>::lowest());
    for (const TextLayoutCluster &cluster : layout.clusters) {
        if (cluster.line_index >= line_count)
            continue;
        flow.line_origin_x[cluster.line_index] = std::min(
            flow.line_origin_x[cluster.line_index], static_cast<double>(cluster.x));
        line_end[cluster.line_index] = std::max(
            line_end[cluster.line_index],
            static_cast<double>(cluster.x + cluster.width));
    }
    /* Lines are chained end to end along the path. */
    flow.line_shift.assign(line_count, 0.0);
    double total = 0.0;
    for (size_t i = 0; i < line_count; ++i) {
        if (flow.line_origin_x[i] > line_end[i])
            continue;
        flow.line_shift[i] = total;
        total += line_end[i] - flow.line_origin_x[i];
    }
    const double first = layer.text_path_first_margin;
    const double available = std::max(
        1.0, flow.line.length - first - layer.text_path_last_margin);
    const double start = first + flow.line.length *
                         static_cast<double>(layer.text_path_start_offset) / 100.0;
    const bool force = layer.text_path_force_align || layer.align_h >= 3;
    if (force && total > 1.0e-6) {
        flow.stretch = available / total;
        flow.base = start;
    } else if (layer.align_h == 1) {
        flow.base = start + (available - total) * 0.5;
    } else if (layer.align_h == 2) {
        flow.base = start + available - total;
    } else {
        flow.base = start;
    }
    if (!layout.lines.empty())
        flow.ascent = layout.lines.front().ascent;
    flow.valid = true;
    return flow;
}

/* Arc distance for a layout x position on a line, counting the extra glyph
 * spacing of the glyphs before it. */
inline double distance_for(const Flow &flow, const Layer &layer,
                           const TextLayoutData &layout, size_t line_index,
                           double x)
{
    if (flow.line_origin_x.empty())
        return flow.base;
    line_index = std::min(line_index, flow.line_origin_x.size() - 1);
    size_t glyphs_before = 0;
    for (const TextLayoutGlyph &glyph : layout.glyphs)
        if (static_cast<double>(glyph.x) < x - 0.001)
            ++glyphs_before;
    const double along = flow.line_shift[line_index] +
        (x - flow.line_origin_x[line_index]) +
        static_cast<double>(layer.text_path_glyph_spacing) *
            static_cast<double>(glyphs_before);
    return flow.base + along * flow.stretch;
}

/* Inverse of distance_for() for hit testing; ignores glyph spacing. */
inline double x_for_distance(const Flow &flow, double distance)
{
    const double along = (distance - flow.base) / std::max(1.0e-6, flow.stretch);
    const double origin = flow.line_origin_x.empty() ? 0.0 : flow.line_origin_x.front();
    return origin + along;
}

struct Anchor {
    QPointF center;   /* point on the text baseline, including the offset */
    QPointF up;       /* unit vector away from the baseline */
    QPointF tangent;  /* unit vector along the text */
};

inline bool anchor_at(const Flow &flow, const Layer &layer, double distance,
                      Anchor &anchor)
{
    QPointF position;
    double angle = 0.0;
    if (!sample(flow.line, distance, layer.text_path_loop, position, angle))
        return false;
    const Effect effect = static_cast<Effect>(std::clamp(layer.text_path_effect, 0, 3));
    const double oriented = (effect == Effect::Rainbow || effect == Effect::Ribbon)
        ? angle : 0.0;
    anchor.tangent = QPointF(std::cos(oriented), std::sin(oriented));
    anchor.up = QPointF(std::sin(oriented), -std::cos(oriented));
    const double offset = static_cast<double>(layer.text_path_baseline_offset) -
                          (layer.text_path_below ? flow.ascent : 0.0);
    anchor.center = position + anchor.up * offset;
    return true;
}

/* Quad covering [ascent above, descent below] the baseline for the layout x
 * range, following the path (used for the caret and selection highlight). */
inline QPolygonF band_polygon(const Flow &flow, const Layer &layer,
                              const TextLayoutData &layout, size_t line_index,
                              double x0, double x1, double ascent, double descent,
                              double min_half_width = 0.0)
{
    QPolygonF top, bottom;
    const double d0 = distance_for(flow, layer, layout, line_index, x0);
    const double d1 = distance_for(flow, layer, layout, line_index, x1);
    const int steps = std::clamp(
        static_cast<int>(std::ceil(std::abs(d1 - d0) / 6.0)), 1, 256);
    for (int i = 0; i <= steps; ++i) {
        const double d = d0 + (d1 - d0) * (static_cast<double>(i) / steps);
        Anchor a;
        if (!anchor_at(flow, layer, d, a))
            continue;
        const QPointF widen = a.tangent * min_half_width;
        top.append(a.center + a.up * ascent - widen * (i == 0 ? 1.0 : -1.0));
        bottom.append(a.center - a.up * descent - widen * (i == 0 ? 1.0 : -1.0));
    }
    QPolygonF polygon = top;
    for (int i = bottom.size() - 1; i >= 0; --i)
        polygon.append(bottom[i]);
    return polygon;
}

/* Arc distance of the point on the polyline closest to p. */
inline double closest_distance(const Polyline &line, const QPointF &p,
                               double *out_distance_to_line = nullptr)
{
    double best = std::numeric_limits<double>::max();
    double best_arc = 0.0;
    for (size_t i = 1; i < line.points.size(); ++i) {
        const QPointF a = line.points[i - 1];
        const QPointF b = line.points[i];
        const QPointF ab = b - a;
        const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
        double t = len2 > 1.0e-12
            ? ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2 : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        const QPointF q = a + ab * t;
        const double dx = p.x() - q.x();
        const double dy = p.y() - q.y();
        const double dist = std::hypot(dx, dy);
        if (dist < best) {
            best = dist;
            best_arc = line.cumulative[i - 1] + std::sqrt(len2) * t;
        }
    }
    if (out_distance_to_line)
        *out_distance_to_line = best;
    return best_arc;
}

} // namespace fxm::text_path
