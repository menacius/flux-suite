#include "ui/flux/flux-icons.h"

#include <QFile>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace flux::ui {
namespace {

QPixmap render(const QByteArray &svgTemplate, const QColor &color, int size, qreal dpr)
{
    QByteArray svg = svgTemplate;
    svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
    QSvgRenderer renderer(svg);
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter, QRectF(0, 0, size * dpr, size * dpr));
    painter.end();
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

} // namespace

QIcon fluxIcon(const QString &name, const QColor &normal)
{
    QFile file(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray svg = file.readAll();

    const QColor base = normal.isValid() ? normal : QColor(0xd8, 0xd8, 0xdd);
    const QColor active = normal.isValid() ? normal : QColor(0xf2, 0xf2, 0xf5);
    const QColor disabled = normal.isValid() ? normal.darker(160) : QColor(0x6c, 0x6c, 0x74);

    QIcon icon;
    for (const int size : {14, 16, 20, 24, 32}) {
        for (const qreal dpr : {1.0, 2.0}) {
            icon.addPixmap(render(svg, base, size, dpr), QIcon::Normal);
            icon.addPixmap(render(svg, active, size, dpr), QIcon::Active);
            icon.addPixmap(render(svg, disabled, size, dpr), QIcon::Disabled);
        }
    }
    return icon;
}

} // namespace flux::ui
