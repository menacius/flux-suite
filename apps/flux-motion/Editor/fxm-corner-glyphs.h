#pragma once

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QTransform>

#include <algorithm>
#include <cmath>

/* Painted glyphs for the corner and bevel-profile pickers. Both are drawn from
 * the value they stand for, so the corner icons can preview Corner Roundness
 * and the bevel icons show only the profile line instead of a whole shape. */
namespace fxm::ui {

/* corner: 0 top left, 1 top right, 2 bottom right, 3 bottom left.
 * roundness_percent: 100 round, 0 flat bevel, -100 inverted round. */
inline QPixmap corner_glyph_pixmap(int corner, double roundness_percent, const QColor &color,
                                   int extent = 14, qreal device_ratio = 2.0)
{
    const int side = std::max(1, static_cast<int>(std::lround(extent * device_ratio)));
    QPixmap pixmap(side, side);
    pixmap.setDevicePixelRatio(device_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const double size = extent;
    const double inset = 2.0;
    /* Work in the top-left corner and mirror for the others. */
    QTransform mirror;
    const bool right = corner == 1 || corner == 2;
    const bool bottom = corner == 2 || corner == 3;
    mirror.translate(right ? size : 0.0, bottom ? size : 0.0);
    mirror.scale(right ? -1.0 : 1.0, bottom ? -1.0 : 1.0);
    painter.setTransform(mirror);

    const double k = std::clamp(roundness_percent / 100.0, -1.0, 1.0);
    const double arm = size * 0.5;      /* where the curve leaves the straight arms */
    const double near = inset;          /* the sharp corner point */
    const QPointF a(near + arm, near);
    const QPointF b(near, near + arm);
    constexpr double kCircle = 0.5522847498;
    /* k = 0 puts the controls on the chord: a straight bevel. */
    const QPointF chord1 = a + (b - a) / 3.0;
    const QPointF chord2 = a + (b - a) * 2.0 / 3.0;
    QPointF c1 = chord1, c2 = chord2;
    if (k > 0.0) {
        const QPointF r1(near + arm * (1.0 - kCircle), near);
        const QPointF r2(near, near + arm * (1.0 - kCircle));
        c1 = chord1 + (r1 - chord1) * k;
        c2 = chord2 + (r2 - chord2) * k;
    } else if (k < 0.0) {
        const QPointF r1(near + arm, near + arm * kCircle);
        const QPointF r2(near + arm * kCircle, near + arm);
        c1 = chord1 + (r1 - chord1) * -k;
        c2 = chord2 + (r2 - chord2) * -k;
    }
    QPainterPath path;
    path.moveTo(size - inset, near);
    path.lineTo(a);
    path.cubicTo(c1, c2, b);
    path.lineTo(near, size - inset);
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    return pixmap;
}

inline QIcon corner_glyph_icon(int corner, double roundness_percent, const QColor &color)
{
    return QIcon(corner_glyph_pixmap(corner, roundness_percent, color));
}

/* id: 0 chamfer, 1 round, 2 cove, 3 chiseled, 4 custom. Draws the cross
 * section only: the face on top, the profile, then the wall going down. */
inline QPixmap bevel_profile_pixmap(int id, const QColor &color, int extent = 18,
                                    qreal device_ratio = 2.0)
{
    const int side = std::max(1, static_cast<int>(std::lround(extent * device_ratio)));
    QPixmap pixmap(side, side);
    pixmap.setDevicePixelRatio(device_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const double margin = 2.5;
    const double span = extent - 2.0 * margin;
    /* Profile space: x across 0..1, y height 1 (face level) .. 0 (wall). */
    auto at = [&](double x, double y) {
        return QPointF(margin + x * span, margin + (1.0 - y) * span);
    };
    QPainterPath path;
    constexpr double kCircle = 0.5522847498;
    switch (id) {
    case 1: /* round-over: leaves the face flat, arrives vertical */
        path.moveTo(at(0.0, 1.0));
        path.cubicTo(at(kCircle, 1.0), at(1.0, kCircle), at(1.0, 0.0));
        break;
    case 2: /* cove: the opposite bend */
        path.moveTo(at(0.0, 1.0));
        path.cubicTo(at(0.0, 1.0 - kCircle), at(1.0 - kCircle, 0.0), at(1.0, 0.0));
        break;
    case 3: /* chiselled: slopes rising to a ridge */
        path.moveTo(at(0.0, 0.0));
        path.lineTo(at(0.5, 1.0));
        path.lineTo(at(1.0, 0.0));
        break;
    case 4: /* hand-drawn: an S through two points */
        path.moveTo(at(0.0, 1.0));
        path.cubicTo(at(0.55, 1.0), at(0.45, 0.0), at(1.0, 0.0));
        break;
    case 0:
    default:
        path.moveTo(at(0.0, 1.0));
        path.lineTo(at(1.0, 0.0));
        break;
    }
    painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    if (id == 4) {
        painter.setBrush(color);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(at(0.0, 1.0), 1.7, 1.7);
        painter.drawEllipse(at(1.0, 0.0), 1.7, 1.7);
    }
    return pixmap;
}

inline QIcon bevel_profile_icon(int id, const QColor &normal, const QColor &checked)
{
    QIcon icon;
    icon.addPixmap(bevel_profile_pixmap(id, normal), QIcon::Normal, QIcon::Off);
    icon.addPixmap(bevel_profile_pixmap(id, checked), QIcon::Normal, QIcon::On);
    icon.addPixmap(bevel_profile_pixmap(id, normal), QIcon::Active, QIcon::Off);
    icon.addPixmap(bevel_profile_pixmap(id, checked), QIcon::Active, QIcon::On);
    return icon;
}

} // namespace fxm::ui
