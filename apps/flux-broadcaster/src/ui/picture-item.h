#pragma once

/* A picture that changes many times a second, whole and centred in the item:
 * drawn by the scene graph from a texture, so that the interface only hands
 * the newest one over. */

#include <QImage>
#include <QQuickItem>

class PictureItem : public QQuickItem {
    Q_OBJECT
    /* False until a picture came. */
    Q_PROPERTY(bool hasPicture READ hasPicture NOTIFY pictureChanged)
    /* Width / height of the picture, 16:9 before one came. */
    Q_PROPERTY(double aspect READ aspect NOTIFY pictureChanged)

public:
    explicit PictureItem(QQuickItem *parent = nullptr);

    bool hasPicture() const { return !m_image.isNull(); }
    double aspect() const;

signals:
    void pictureChanged(); /* one came or went, or its shape changed */

protected:
    void setPicture(QImage image);
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    QImage m_image;
    bool m_changed = false;
};
