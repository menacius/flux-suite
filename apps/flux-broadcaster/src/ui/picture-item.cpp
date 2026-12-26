#include "picture-item.h"

#include <QQuickWindow>
#include <QSGImageNode>

PictureItem::PictureItem(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

double PictureItem::aspect() const
{
    return m_image.isNull() || m_image.height() == 0 ? 16.0 / 9.0 : double(m_image.width()) / m_image.height();
}

void PictureItem::setPicture(QImage image)
{
    if (image.isNull() && m_image.isNull())
        return;
    const bool had = hasPicture();
    const double before = aspect();
    m_image = std::move(image);
    m_changed = true;
    update();
    if (had != hasPicture() || before != aspect())
        emit pictureChanged();
}

void PictureItem::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickItem::geometryChange(now, before);
    update();
}

QSGNode *PictureItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGImageNode *>(old);
    if (m_image.isNull() || width() <= 0 || height() <= 0) {
        delete node;
        m_changed = true;
        return nullptr;
    }
    if (!node || m_changed) {
        QSGTexture *texture = window()->createTextureFromImage(m_image);
        if (!texture)
            return node;
        if (!node) {
            node = window()->createImageNode();
            node->setOwnsTexture(true);
            node->setFiltering(QSGTexture::Linear);
        }
        node->setTexture(texture); /* the old one goes with it */
        m_changed = false;
    }
    const QSizeF fitted = QSizeF(m_image.size()).scaled(size(), Qt::KeepAspectRatio);
    node->setRect(QRectF((width() - fitted.width()) / 2, (height() - fitted.height()) / 2, fitted.width(),
                         fitted.height()));
    return node;
}
