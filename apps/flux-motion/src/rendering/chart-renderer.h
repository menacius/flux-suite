#pragma once

#include "layer-model.h"

#include <QPainterPath>
#include <QRectF>

class QPainter;

namespace fxm::chart {

/* Shared vector-command renderer used by both the standalone software session
 * and the OBS/shared raster adapter. All chart layout and geometry lives here;
 * hosts only provide a QPainter target. */
void render(QPainter &painter, const Layer &layer, const QRectF &bounds,
            double local_time);

/* Union of the filled bars, slices, areas, strokes and markers exactly as
 * render() lays them out at local_time, in bounds coordinates. The GPU
 * extrusion path turns it into the walls of a 3D chart. */
QPainterPath solid_outline(const Layer &layer, const QRectF &bounds,
                           double local_time);

/* True while the built-in intro animation still changes the picture. */
bool intro_active(const Layer &layer, double local_time);

} // namespace fxm::chart
