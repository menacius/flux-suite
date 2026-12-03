#pragma once

#include "title-rich-text.h"

#include <QBrush>
#include <QColor>
#include <QConicalGradient>
#include <QEnterEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPushButton>
#include <QRadialGradient>
#include <QVariant>

#include <algorithm>
#include <cmath>

/* The one rendering of a fill/stroke paint on a swatch, shared by the
 * Appearance panel and the tool bar: every gradient stop with its position and
 * opacity, the angle, spread and centre, over a checkerboard. */
namespace fxm::ui {

inline constexpr const char *kSwatchBrushProperty = "fxmSwatchBrush";

inline QColor swatch_color(uint32_t argb, double opacity = 1.0)
{
    QColor color((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF,
                 (argb >> 24) & 0xFF);
    color.setAlphaF(static_cast<float>(
        std::clamp(color.alphaF() * opacity, 0.0, 1.0)));
    return color;
}

/* A brush in bounding-box coordinates, so it fits a swatch of any size. */
inline QBrush swatch_gradient_brush(const RichTextFill &fill)
{
    const double opacity = std::clamp<double>(fill.gradient_opacity, 0.0, 1.0);
    QGradientStops stops;
    const auto add = [&stops, opacity](float position, uint32_t argb, float stop_opacity) {
        stops.append(QGradientStop(
            std::clamp<double>(position, 0.0, 1.0),
            swatch_color(argb, std::clamp<double>(stop_opacity, 0.0, 1.0) * opacity)));
    };
    add(fill.gradient_start_pos, fill.gradient_start_color, fill.gradient_start_opacity);
    for (const GradientStop &stop : fill.gradient_stops)
        add(stop.position, stop.color, stop.opacity);
    add(fill.gradient_end_pos, fill.gradient_end_color, fill.gradient_end_opacity);
    std::stable_sort(stops.begin(), stops.end(),
                     [](const QGradientStop &a, const QGradientStop &b) {
                         return a.first < b.first;
                     });

    const auto finish = [&](QGradient &gradient) {
        gradient.setCoordinateMode(QGradient::ObjectMode);
        gradient.setSpread(fill.gradient_spread == 1   ? QGradient::ReflectSpread
                           : fill.gradient_spread == 2 ? QGradient::RepeatSpread
                                                       : QGradient::PadSpread);
        gradient.setStops(stops);
        return QBrush(gradient);
    };
    const QPointF center(std::clamp<double>(fill.gradient_center_x, 0.0, 1.0),
                         std::clamp<double>(fill.gradient_center_y, 0.0, 1.0));
    if (fill.gradient_type == 1) {
        QRadialGradient gradient(center,
                                 0.55 * std::max(0.05, double(fill.gradient_scale)));
        return finish(gradient);
    }
    if (fill.gradient_type == 2) {
        QConicalGradient gradient(center, -fill.gradient_angle);
        return finish(gradient);
    }
    const double radians = fill.gradient_angle * 3.14159265358979323846 / 180.0;
    const QPointF direction(std::cos(radians), std::sin(radians));
    /* Spans the box along the angle, so 0° runs exactly edge to edge. */
    const double half = 0.5 * (std::abs(direction.x()) + std::abs(direction.y()));
    QLinearGradient gradient(QPointF(0.5, 0.5) - direction * half,
                             QPointF(0.5, 0.5) + direction * half);
    return finish(gradient);
}

/* Checkerboard plus paint, clipped to a rounded chip. A fully transparent
 * solid colour is drawn as the usual "no paint" red diagonal. */
inline void paint_swatch_chip(QPainter &painter, const QRectF &area, double radius,
                              const QBrush &brush)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addRoundedRect(area, radius, radius);
    painter.setClipPath(clip);
    const bool none = brush.style() == Qt::SolidPattern && brush.color().alpha() == 0;
    if (none) {
        painter.fillRect(area, Qt::white);
        painter.setPen(QPen(QColor(0xe0, 0x33, 0x3d), 2.0));
        painter.drawLine(area.bottomLeft(), area.topRight());
    } else {
        painter.fillRect(area, QColor(0xd0, 0xd0, 0xd4));
        constexpr double cell = 5.0;
        for (int row = 0; row * cell < area.height(); ++row)
            for (int column = row % 2; column * cell < area.width(); column += 2)
                painter.fillRect(QRectF(area.left() + column * cell,
                                        area.top() + row * cell, cell, cell),
                                 QColor(0x8a, 0x8a, 0x92));
        painter.fillPath(clip, brush);
    }
    painter.restore();
}

/* A colour button. While the paint property is set it draws that paint;
 * without it (mixed values, scene mask) it is an ordinary styled button. */
class PaintSwatchButton final : public QPushButton {
public:
    using QPushButton::QPushButton;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        const QVariant value = property(kSwatchBrushProperty);
        if (!value.isValid()) {
            QPushButton::paintEvent(event);
            return;
        }
        QPainter painter(this);
        if (!isEnabled())
            painter.setOpacity(0.4);
        const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        paint_swatch_chip(painter, area, 5.0, value.value<QBrush>());
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(palette().color(underMouse() || hasFocus()
                                                ? QPalette::Highlight
                                                : QPalette::Mid), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(area, 5.0, 5.0);
    }

    void enterEvent(QEnterEvent *event) override
    {
        QPushButton::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent *event) override
    {
        QPushButton::leaveEvent(event);
        update();
    }
};

inline void set_swatch_brush(QPushButton *button, const QBrush &brush)
{
    button->setProperty(kSwatchBrushProperty, QVariant::fromValue(brush));
    button->update();
}

inline void clear_swatch_brush(QPushButton *button)
{
    button->setProperty(kSwatchBrushProperty, QVariant());
    button->update();
}

} // namespace fxm::ui
