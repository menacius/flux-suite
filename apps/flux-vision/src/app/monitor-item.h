#pragma once

/* A monitor: the player's newest picture, sampled where it was drawn. */

#include "player.h"

#include <QQuickRhiItem>
#include <QtQml/qqmlregistration.h>

namespace flux::vision {

class MonitorItem : public QQuickRhiItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(MonitorView)
    Q_PROPERTY(Show show READ show WRITE setShow NOTIFY showChanged)
public:
    enum Show { Program = Player::Program, Source = Player::Source, Cameras = Player::Cameras };
    Q_ENUM(Show)

    explicit MonitorItem(QQuickItem *parent = nullptr);
    Show show() const { return m_show; }
    void setShow(Show show);

signals:
    void showChanged();

protected:
    QQuickRhiItemRenderer *createRenderer() override;

private:
    Show m_show = Program;
};

} // namespace flux::vision
