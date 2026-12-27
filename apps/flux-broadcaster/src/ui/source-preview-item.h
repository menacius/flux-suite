#pragma once

/* A source on its own, as the Properties dock, a source's settings window and
 * Add Source show it: the engine draws each source some item shows
 * (Engine::setSourcePreviews) and reads it back; this shows each picture as
 * it arrives. Only while visible. */

#include "picture-item.h"

#include <QTimer>
#include <QtQml/qqmlregistration.h>

class SourcePreviewItem : public PictureItem {
    Q_OBJECT
    QML_ELEMENT
    /* The source id (layer and sourceInfo give it); 0 shows nothing. */
    Q_PROPERTY(int source READ source WRITE setSource NOTIFY sourceChanged)
    /* Off: the source's picture as it was when it was asked for, or when
     * this went off, standing still. */
    Q_PROPERTY(bool live READ live WRITE setLive NOTIFY liveChanged)

public:
    explicit SourcePreviewItem(QQuickItem *parent = nullptr);
    ~SourcePreviewItem() override;

    int source() const { return m_source; }
    void setSource(int source);
    bool live() const { return m_live; }
    void setLive(bool live);

signals:
    void sourceChanged();
    void liveChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void poll();
    void updateRegistration();
    static void publish();
    static void pollAll();

    int m_source = 0;
    bool m_live = true;
    std::uint64_t m_serial = 0;
    QTimer m_timer; /* notices a source that is gone */
};
