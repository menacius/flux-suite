#include "screen-picker.h"

#include <QCursor>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>

bool ScreenPicker::capture()
{
    m_shots.clear();
    for (QScreen *screen : QGuiApplication::screens()) {
        const QImage image = screen->grabWindow(0).toImage();
        if (!image.isNull())
            m_shots.push_back({screen->geometry(), image.convertToFormat(QImage::Format_ARGB32)});
    }
    return !m_shots.empty();
}

QVariant ScreenPicker::colorAt(qreal x, qreal y) const
{
    for (const Shot &shot : m_shots) {
        if (!shot.geometry.contains(QPointF(x, y).toPoint()))
            continue;
        const qreal ratio = shot.geometry.width() > 0 ? qreal(shot.image.width()) / shot.geometry.width() : 1.0;
        const int px = qBound(0, int((x - shot.geometry.x()) * ratio), shot.image.width() - 1);
        const int py = qBound(0, int((y - shot.geometry.y()) * ratio), shot.image.height() - 1);
        QColor color = shot.image.pixelColor(px, py);
        color.setAlpha(255);
        return color;
    }
    return {};
}

QPointF ScreenPicker::cursorPosition() const
{
    return QCursor::pos();
}

void ScreenPicker::release()
{
    m_shots.clear();
}
