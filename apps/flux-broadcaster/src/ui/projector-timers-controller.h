#pragma once

/* Projector timers: production timers drawn over the projectors, for the crew, never
 * on the program (the OBS Overtime plugin, built in). Its settings are the
 * app's (AppSettings, "timers..."); ProjectorWindow.qml draws `values`.
 * Which media files are timed is each source's own setting, "projectorTimer". */

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class ProjectorTimers : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    /* What the projectors show now: [{text, position, offset, warning (the
     * background while warning, else ""), italic}]. */
    Q_PROPERTY(QVariantList values READ values NOTIFY valuesChanged)
public:
    explicit ProjectorTimers(QObject *parent = nullptr);

    QVariantList values() const { return m_values; }
    /* "HH:MM:SS" and back; -1 for text that is not a time. */
    Q_INVOKABLE QString timeText(int seconds) const;
    Q_INVOKABLE int timeSeconds(const QString &text) const;

signals:
    void valuesChanged();

private:
    void refresh();

    QVariantList m_values;
    QTimer m_timer;
};
