#pragma once

/* A small picture of a media item, drawn when there is time for it. */

#include "editor.h"

#include <QPainter>
#include <QQuickPaintedItem>

namespace flux::vision {

class ThumbItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(Thumb)
    Q_PROPERTY(QString media MEMBER m_media NOTIFY changed)
    Q_PROPERTY(double seconds MEMBER m_seconds NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)

public:
    explicit ThumbItem(QQuickItem *parent = nullptr) : QQuickPaintedItem(parent)
    {
        connect(this, &ThumbItem::changed, this, [this] {
            m_image = {};
            update();
        });
        connect(Editor::instance(), &Editor::drawn, this, [this] {
            if (m_image.isNull())
                update();
        });
        connect(Editor::instance(), &Editor::mediaChanged, this, [this] {
            m_image = {};
            update();
        });
    }
    bool ready() const { return !m_image.isNull(); }

    void paint(QPainter *painter) override
    {
        if (m_image.isNull()) {
            m_image = Editor::instance()->thumbnail(m_media, m_seconds, height() > 80 ? 144 : 72);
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
    QString m_media;
    double m_seconds = 1;
    QImage m_image;
};

} // namespace flux::vision
