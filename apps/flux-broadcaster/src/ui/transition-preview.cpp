#include "transition-preview.h"

#include "engine/wipe-patterns.h"

#include <QColor>
#include <QFont>
#include <QPainter>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace {

QImage picture(const QSize &size, const QColor &fill, const QString &letter)
{
    QImage image(size, QImage::Format_RGB32);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(image.rect(), fill);
    p.setPen(QPen(QColor(255, 255, 255, 200), std::max(2, size.height() / 40)));
    p.drawRect(image.rect().adjusted(size.height() / 30, size.height() / 30, -size.height() / 30, -size.height() / 30));
    QFont font;
    font.setBold(true);
    font.setPixelSize(size.height() * 6 / 10);
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(image.rect(), Qt::AlignCenter, letter);
    return image;
}

QRgb mix(QRgb a, QRgb b, float t)
{
    const auto channel = [t](int x, int y) { return int(x + (y - x) * t + 0.5f); };
    return qRgb(channel(qRed(a), qRed(b)), channel(qGreen(a), qGreen(b)), channel(qBlue(a), qBlue(b)));
}

} // namespace

QImage TransitionPreviewProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const int cut = id.indexOf(QLatin1Char('?'));
    const QString kind = cut < 0 ? id : id.left(cut);
    const QUrlQuery q(cut < 0 ? QString() : id.mid(cut + 1));
    const QSize wanted = requestedSize.isValid() && !requestedSize.isEmpty() ? requestedSize : QSize(320, 180);
    if (size)
        *size = wanted;

    const float t = std::clamp(q.queryItemValue(QStringLiteral("p")).toFloat() / 1000.0f, 0.0f, 1.0f);
    const int direction = q.queryItemValue(QStringLiteral("dir")).toInt();
    const bool swipeIn = q.queryItemValue(QStringLiteral("in")) == QLatin1String("1");
    const QColor through(QLatin1Char('#') + q.queryItemValue(QStringLiteral("c")));
    const float point = std::clamp(q.queryItemValue(QStringLiteral("cp")).toFloat() / 100.0f, 0.01f, 1.0f);
    const int pattern = q.queryItemValue(QStringLiteral("pat")).toInt();
    const float soft = std::max(0.001f, q.queryItemValue(QStringLiteral("soft")).toFloat() / 100.0f);
    const bool invert = q.queryItemValue(QStringLiteral("inv")) == QLatin1String("1");

    const QImage a = picture(wanted, QColor(0x25, 0x63, 0xc8), QStringLiteral("A"));
    const QImage b = picture(wanted, QColor(0xd9, 0x77, 0x06), QStringLiteral("B"));
    QImage out(wanted, QImage::Format_RGB32);
    const int w = wanted.width(), h = wanted.height();
    const float aspect = float(w) / float(h);
    const float stepX = direction == 0 ? 1.f : direction == 1 ? -1.f : 0.f;
    const float stepY = direction == 2 ? 1.f : direction == 3 ? -1.f : 0.f;
    const QRgb colorRgb = through.isValid() ? through.rgb() : qRgb(0, 0, 0);

    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        const float v = (y + 0.5f) / h;
        for (int x = 0; x < w; ++x) {
            const float u = (x + 0.5f) / w;
            QRgb px;
            const auto sample = [&](const QImage &img, float pu, float pv) {
                return img.pixel(std::clamp(int(pu * w), 0, w - 1), std::clamp(int(pv * h), 0, h - 1));
            };
            const auto inside = [](float pu, float pv) { return pu >= 0 && pu <= 1 && pv >= 0 && pv <= 1; };
            if (kind == QLatin1String("swipe")) {
                if (swipeIn) {
                    const float pu = u - stepX * (1 - t), pv = v - stepY * (1 - t);
                    px = inside(pu, pv) ? sample(b, pu, pv) : la[x];
                } else {
                    const float pu = u + stepX * t, pv = v + stepY * t;
                    px = inside(pu, pv) ? sample(a, pu, pv) : lb[x];
                }
            } else if (kind == QLatin1String("slide")) {
                const float pu = u + stepX * t, pv = v + stepY * t;
                px = inside(pu, pv) ? sample(a, pu, pv) : sample(b, pu - stepX, pv - stepY);
            } else if (kind == QLatin1String("fade_color")) {
                px = t < point ? mix(la[x], colorRgb, t / point)
                               : mix(colorRgb, lb[x], std::clamp((t - point) / std::max(1.0f - point, 0.01f), 0.f, 1.f));
            } else if (kind == QLatin1String("luma_wipe")) {
                float at = flux::broadcaster::engine::wipe_luma(u, v, pattern, aspect);
                if (invert)
                    at = 1.0f - at;
                px = mix(la[x], lb[x], std::clamp((t * (1.0f + soft) - at) / soft, 0.f, 1.f));
            } else {
                px = mix(la[x], lb[x], t);
            }
            line[x] = px;
        }
    }
    return out;
}
