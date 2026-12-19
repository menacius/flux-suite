#pragma once

/* A source on its own, as the Properties dock and a source's settings window
 * show it: the engine draws each source some item shows (Engine::
 * setSourcePreviews) a few dozen times a second and reads it back; this
 * paints the newest picture, whole, centred. Only while visible. */

#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class SourcePreviewItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    /* The source id (layer and sourceInfo give it); 0 shows nothing. */
    Q_PROPERTY(int source READ source WRITE setSource NOTIFY sourceChanged)
    /* False until a picture came (a stopped or waiting source has none). */
    Q_PROPERTY(bool hasPicture READ hasPicture NOTIFY pictureChanged)
    /* Width / height of the picture, 16:9 before one came. */
    Q_PROPERTY(double aspect READ aspect NOTIFY pictureChanged)

public:
    explicit SourcePreviewItem(QQuickItem *parent = nullptr);
    ~SourcePreviewItem() override;

    int source() const { return m_source; }
    void setSource(int source);
    bool hasPicture() const { return !m_image.isNull(); }
    double aspect() const;

    void paint(QPainter *painter) override;

signals:
    void sourceChanged();
    void pictureChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void poll();
    void updateRegistration();
    static void publish();

    int m_source = 0;
    bool m_registered = false;
    QImage m_image;
    std::uint64_t m_serial = 0;
    QTimer m_timer;
};
