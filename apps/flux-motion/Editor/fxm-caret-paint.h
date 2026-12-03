#pragma once

#include "title-assets.h"

#include <QPainter>
#include <QPixmapCache>
#include <QToolButton>
#include <algorithm>

namespace fxm::ui {
inline void initialize_caret_button(QToolButton &button)
{
    button.setAutoRaise(true);
    button.setCursor(Qt::PointingHandCursor);
    button.setFocusPolicy(Qt::NoFocus);
    button.setFixedSize(18, 20);
    button.setToolButtonStyle(Qt::ToolButtonIconOnly);
}

inline QPixmap caret_pixmap(bool open, const QColor &color, qreal ratio)
{
    const QString key = QStringLiteral("fxm-caret:%1:%2:%3")
        .arg(open).arg(color.rgba()).arg(ratio);
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        pixmap = fxm_icon(open ? "chevron-down.svg" : "chevron-right.svg", color)
                     .pixmap(QSize(14, 14), ratio);
        QPixmapCache::insert(key, pixmap);
    }
    return pixmap;
}

inline void draw_caret(QPainter &painter, const QRectF &rect, int state, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QPointF center = rect.center();
    painter.drawPixmap(
        QRectF(center.x() - 7.0, center.y() - 7.0, 14.0, 14.0).toAlignedRect(),
        caret_pixmap(state > 0, color, painter.device()->devicePixelRatioF()));
    painter.setPen(Qt::NoPen);
    if (state == 1) {
        QColor marker = color;
        marker.setAlpha(std::min(255, color.alpha() + 35));
        painter.setBrush(marker);
        painter.drawEllipse(QPointF(center.x() + 6.0, center.y() + 5.0), 1.45, 1.45);
    }
    painter.restore();
}

inline void paint_caret_button(QToolButton &button, int state)
{
    QPainter painter(&button);
    if (button.underMouse() && button.isEnabled()) {
        QColor hover = button.palette().color(QPalette::Button);
        hover.setAlpha(90);
        painter.fillRect(button.rect().adjusted(1, 1, -1, -1), hover);
    }
    QColor caret = button.palette().color(
        button.isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
    caret.setAlpha(button.isEnabled() ? 175 : 85);
    draw_caret(painter, button.rect(), state, caret);
}
} // namespace fxm::ui
