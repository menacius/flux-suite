#pragma once

/* The colour selector's eyedropper: grabs every screen once, then answers
 * the colour under any point of the desktop from those pictures
 * (ScreenPickerOverlay.qml shows them to the user). Global coordinates are
 * the logical ones of QScreen::geometry(). */

#include <QColor>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <vector>

class ScreenPicker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ScreenPicker(QObject *parent = nullptr) : QObject(parent) {}

    /* Takes the pictures; false when none could be taken. */
    Q_INVOKABLE bool capture();
    /* The colour under a global point; empty outside every screen. */
    Q_INVOKABLE QVariant colorAt(qreal x, qreal y) const;
    /* Where the mouse pointer is. */
    Q_INVOKABLE QPointF cursorPosition() const;
    /* Drops the pictures. */
    Q_INVOKABLE void release();

private:
    struct Shot {
        QRect geometry;
        QImage image;
    };
    std::vector<Shot> m_shots;
};
