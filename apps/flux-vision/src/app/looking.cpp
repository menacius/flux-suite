#include "looking.h"

#include "theme-manager.h"

#include <QPainter>

#include <array>
#include <cmath>

namespace flux::vision {

namespace {

/* Who looks: the player asks once, whatever the number of scopes. */
QList<ScopeItem *> &lookers()
{
    static QList<ScopeItem *> all;
    return all;
}

constexpr int kTall = 256;

} // namespace

ScopeItem::ScopeItem(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    connect(this, &ScopeItem::kindChanged, this, [this] { draw(); });
    connect(this, &QQuickItem::widthChanged, this, [this] { update(); });
}

ScopeItem::~ScopeItem()
{
    lookers().removeAll(this);
    if (lookers().isEmpty() && Editor::instance())
        Editor::instance()->player().setLook({});
}

void ScopeItem::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickPaintedItem::itemChange(change, data);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange)
        look();
}

void ScopeItem::look()
{
    const bool now = isVisible() && window();
    if (now == m_looking)
        return;
    m_looking = now;
    lookers().removeAll(this);
    if (now)
        lookers().append(this);
    if (!Editor::instance())
        return;
    if (lookers().isEmpty()) {
        Editor::instance()->player().setLook({});
        return;
    }
    Editor::instance()->player().setLook([](QImage image) {
        /* A few hundred points across say as much as all of them. */
        const int step = std::max(1, image.width() / 480);
        QImage points(image.width() / step, image.height() / step, QImage::Format_RGBX8888);
        for (int y = 0; y < points.height(); ++y) {
            const auto *from = reinterpret_cast<const quint32 *>(image.constScanLine(y * step));
            auto *to = reinterpret_cast<quint32 *>(points.scanLine(y));
            for (int x = 0; x < points.width(); ++x)
                to[x] = from[x * step];
        }
        QMetaObject::invokeMethod(qApp, [points] {
            for (ScopeItem *scope : std::as_const(lookers())) {
                scope->m_picture = points;
                scope->draw();
            }
        }, Qt::QueuedConnection);
    });
}

void ScopeItem::draw()
{
    if (m_picture.isNull())
        return;
    const int w = m_picture.width(), h = m_picture.height();
    const bool parade = m_kind == QLatin1String("parade"), vector = m_kind == QLatin1String("vectorscope"),
               histogram = m_kind == QLatin1String("histogram");
    const int across = vector ? kTall : histogram ? kTall : parade ? w / 3 * 3 : w;
    std::vector<std::array<float, 3>> sum(std::size_t(across) * kTall, {0, 0, 0});
    std::array<std::array<float, kTall>, 3> bins{};
    const float gain = vector ? 9000.0f / float(w * h) * 4 : 26.0f / float(std::max(1, h)) * (parade ? 1.0f : 1.6f);
    for (int y = 0; y < h; ++y) {
        const uchar *line = m_picture.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const int r = line[x * 4], g = line[x * 4 + 1], b = line[x * 4 + 2];
            if (histogram) {
                ++bins[0][std::size_t(r)];
                ++bins[1][std::size_t(g)];
                ++bins[2][std::size_t(b)];
            } else if (vector) {
                /* BT.709, as the signal is. */
                const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                const int u = int(std::lround(128 + (b - luma) / 1.8556)), v = int(std::lround(128 - (r - luma) / 1.5748));
                if (u >= 0 && u < kTall && v >= 0 && v < kTall) {
                    auto &at = sum[std::size_t(v) * kTall + std::size_t(u)];
                    at[0] += 0.3f + r / 255.0f;
                    at[1] += 0.3f + g / 255.0f;
                    at[2] += 0.3f + b / 255.0f;
                }
            } else if (parade) {
                const int values[3] = {r, g, b};
                for (int c = 0; c < 3; ++c) {
                    auto &at = sum[std::size_t(255 - values[c]) * std::size_t(across) + std::size_t(c * (across / 3) + std::min(x / 3, across / 3 - 1))];
                    at[std::size_t(c)] += 1;
                    at[std::size_t((c + 1) % 3)] += 0.25f;
                    at[std::size_t((c + 2) % 3)] += 0.25f;
                }
            } else {
                const int luma = int(std::lround(0.2126 * r + 0.7152 * g + 0.0722 * b));
                auto &at = sum[std::size_t(255 - luma) * std::size_t(across) + std::size_t(x)];
                at[0] += 0.35f;
                at[1] += 1.0f;
                at[2] += 0.5f;
            }
        }
    }
    QImage trace(across, kTall, QImage::Format_ARGB32_Premultiplied);
    trace.fill(Qt::transparent);
    if (histogram) {
        float most = 1;
        for (const auto &of : bins)
            for (std::size_t i = 1; i < 255; ++i)
                most = std::max(most, of[i]);
        QPainter p(&trace);
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        const QColor colors[3] = {QColor(200, 50, 50), QColor(50, 170, 70), QColor(60, 90, 220)};
        for (std::size_t c = 0; c < 3; ++c)
            for (int i = 0; i < kTall; ++i) {
                const int tall = int(std::min(1.0, std::sqrt(double(bins[c][std::size_t(i)] / most))) * (kTall - 4));
                p.fillRect(i, kTall - tall, 1, tall, colors[c]);
            }
    } else {
        for (int y = 0; y < kTall; ++y) {
            auto *to = reinterpret_cast<QRgb *>(trace.scanLine(y));
            for (int x = 0; x < across; ++x) {
                const auto &at = sum[std::size_t(y) * std::size_t(across) + std::size_t(x)];
                const auto tone = [&](float v) { return int(255 * (1 - std::exp(-v * gain))); };
                const int r = tone(at[0]), g = tone(at[1]), b = tone(at[2]);
                to[x] = qRgba(r, g, b, std::max({r, g, b}));
            }
        }
    }
    m_trace = trace;
    update();
}

void ScopeItem::paint(QPainter *painter)
{
    QPainter &p = *painter;
    const auto color = [](const char *name) { return QColor(ThemeManager::instance()->tokens().value(QLatin1String(name)).toString()); };
    p.fillRect(QRectF(0, 0, width(), height()), QColor(14, 14, 17));
    const bool vector = m_kind == QLatin1String("vectorscope"), histogram = m_kind == QLatin1String("histogram");
    QFont font(ThemeManager::instance()->tokens().value(QStringLiteral("monoFamily")).toString());
    font.setPixelSize(10);
    p.setFont(font);
    QRectF box(vector ? 0 : 28, 8, width() - (vector ? 0 : 34), height() - 16);
    if (vector) {
        const double side = std::min(width(), height()) - 16;
        box = QRectF((width() - side) / 2, (height() - side) / 2, side, side);
    }
    if (box.width() < 20 || box.height() < 20)
        return;
    const QColor line(255, 255, 255, 40), words = color("muted");
    p.setRenderHint(QPainter::Antialiasing);
    if (vector) {
        p.setPen(line);
        p.drawEllipse(box.adjusted(box.width() * 0.06, box.height() * 0.06, -box.width() * 0.06, -box.height() * 0.06));
        p.drawLine(QPointF(box.center().x(), box.top()), QPointF(box.center().x(), box.bottom()));
        p.drawLine(QPointF(box.left(), box.center().y()), QPointF(box.right(), box.center().y()));
        /* Where skin falls, whatever its tone. */
        const double turn = 123.0 * 3.14159265 / 180;
        p.setPen(QPen(QColor(255, 200, 160, 110), 1));
        p.drawLine(box.center(), box.center() + QPointF(std::cos(turn), -std::sin(turn)) * box.width() * 0.44);
        /* The colours of 75% bars. */
        const struct { const char *name; int r, g, b; } marks[] = {{"R", 191, 0, 0}, {"Y", 191, 191, 0}, {"G", 0, 191, 0},
                                                                   {"C", 0, 191, 191}, {"B", 0, 0, 191}, {"M", 191, 0, 191}};
        for (const auto &m : marks) {
            const double luma = 0.2126 * m.r + 0.7152 * m.g + 0.0722 * m.b;
            const QPointF at(box.left() + (128 + (m.b - luma) / 1.8556) / 256 * box.width(), box.top() + (128 - (m.r - luma) / 1.5748) / 256 * box.height());
            p.setPen(QColor(m.r + 40, m.g + 40, m.b + 40, 200));
            p.drawRect(QRectF(at.x() - 5, at.y() - 5, 10, 10));
            p.drawText(QRectF(at.x() - 20, at.y() - 19, 40, 12), Qt::AlignCenter, QLatin1String(m.name));
        }
    } else if (histogram) {
        p.setPen(line);
        for (int i = 0; i <= 4; ++i)
            p.drawLine(QPointF(box.left() + box.width() * i / 4, box.top()), QPointF(box.left() + box.width() * i / 4, box.bottom()));
    } else {
        for (int i = 0; i <= 4; ++i) {
            const double y = box.top() + box.height() * i / 4;
            p.setPen(line);
            p.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
            p.setPen(words);
            p.drawText(QRectF(0, y - 7, 24, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(100 - i * 25));
        }
    }
    if (!m_trace.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        p.drawImage(box, m_trace);
    }
}

void ReferenceItem::paint(QPainter *painter)
{
    const QImage image = Editor::instance()->reference();
    if (image.isNull())
        return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(QRectF(0, 0, width(), height()), image);
}

} // namespace flux::vision
