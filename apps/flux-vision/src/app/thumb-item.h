#pragma once

/* A small picture of a media item, drawn when there is time for it. */

#include "editor.h"

#include <QPainter>
#include <QQuickPaintedItem>
#include <QQuickWindow>

namespace flux::vision {

class ThumbItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(Thumb)
    Q_PROPERTY(QString media MEMBER m_media NOTIFY changed)
    Q_PROPERTY(double seconds MEMBER m_seconds NOTIFY changed)
    /* The mouse moves along it: what it shows stays until the next one is here. */
    Q_PROPERTY(bool scrubbing MEMBER m_scrubbing NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)

public:
    explicit ThumbItem(QQuickItem *parent = nullptr) : QQuickPaintedItem(parent)
    {
        connect(this, &ThumbItem::changed, this, [this] {
            if (m_shown != m_media)
                m_image = {};
            m_old = true;
            update();
        });
        connect(Editor::instance(), &Editor::drawn, this, [this] {
            if (m_old)
                update();
        });
        connect(Editor::instance(), &Editor::pictureStale, this, [this](const QString &media) {
            if (media == m_media) {
                m_old = true;
                update();
            }
        });
        connect(Editor::instance(), &Editor::mediaChanged, this, [this] {
            m_old = true;
            update();
        });
    }
    bool ready() const { return !m_image.isNull(); }

    void paint(QPainter *painter) override
    {
        if (m_old) {
            const double lines = height() * (window() ? window()->effectiveDevicePixelRatio() : 1.0);
            const int tall = lines > 160 ? 288 : lines > 80 ? 144 : 72;
            const QImage image = m_scrubbing ? Editor::instance()->scrub(m_media, m_seconds, tall)
                                             : Editor::instance()->thumbnail(m_media, m_seconds, tall);
            if (!image.isNull()) {
                m_image = image;
                m_shown = m_media;
                m_old = false;
            }
            QMetaObject::invokeMethod(this, &ThumbItem::readyChanged, Qt::QueuedConnection);
        }
        if (m_image.isNull())
            return;
        const QSizeF size = QSizeF(m_image.size()).scaled(QSizeF(width(), height()), Qt::KeepAspectRatio);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size), m_image);
    }

signals:
    void changed();
    void readyChanged();

private:
    QString m_media, m_shown;
    double m_seconds = 1;
    QImage m_image;
    bool m_scrubbing = false, m_old = true;
};

} // namespace flux::vision
