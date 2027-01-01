#pragma once

/* One recorded channel of a file, all of it small: which microphone it is can
 * be seen from when it speaks. */

#include "editor.h"

#include <QPainter>
#include <QQuickPaintedItem>

#include <algorithm>
#include <cmath>

namespace flux::vision {

class ChannelWave : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString media MEMBER m_media NOTIFY changed)
    Q_PROPERTY(QString channel MEMBER m_channel NOTIFY changed) /* "0.1", as in channel_map */
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY changed)

public:
    explicit ChannelWave(QQuickItem *parent = nullptr) : QQuickPaintedItem(parent)
    {
        connect(this, &ChannelWave::changed, this, [this] { update(); });
        connect(Editor::instance(), &Editor::drawn, this, [this] {
            if (isVisible())
                update();
        });
    }

    void paint(QPainter *p) override
    {
        const MediaItem *item = Editor::instance()->project().item(m_media);
        const ChannelMap map = channel_map(m_channel + QLatin1Char(';'));
        if (!item || item->kind != MediaKind::File || item->duration <= 0 || map.sides[0].isEmpty())
            return;
        const ChannelRef ref = map.sides[0].first();
        const SoundPtr sound = Editor::instance()->sounds().get(AudioCache::pairOf(item->path, ref.stream, ref.channel), true);
        if (!sound)
            return;
        const double per = item->duration * kSampleRate / kPeakFrames / width();
        p->setPen(Qt::NoPen);
        p->setBrush(m_color);
        for (double x = 0; x < width(); x += 2) {
            int low[2] = {}, high[2] = {};
            const auto from = std::int64_t(x * per), to = std::max(from + 1, std::int64_t((x + 2) * per));
            if (!sound->range(from, to, std::max<std::int64_t>(1, (to - from) / 64), low, high))
                break;
            const int c = ref.channel % 2;
            /* Speech is far below full level: the root brings it up. */
            const double tall = std::max(1.0, std::sqrt(std::max(high[c], -low[c]) / 32767.0) * height());
            p->drawRect(QRectF(x, (height() - tall) / 2, 1.3, tall));
        }
    }

signals:
    void changed();

private:
    QString m_media, m_channel;
    QColor m_color{Qt::gray};
};

} // namespace flux::vision
