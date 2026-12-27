#pragma once

/* Window layouts and hotkeys, kept in layouts.json next to outputs.json:
 *   { "current": <layout>, "profiles": { <name>: <layout> }, "profile": <name>,
 *     "hotkeys": { <command>: <key sequence> } }
 * A layout lists the docks of each area, the hidden docks and their sizes
 * (qml/DockManager.qml). QML owns the format; this only reads and writes it.
 * FLUX_BROADCASTER_LAYOUTS points at another file (tests). */

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class LayoutStore : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit LayoutStore(QObject *parent = nullptr);

    /* The whole file as JSON text; "{}" when it is missing or unreadable.
     * (Text, not maps: nested JavaScript objects do not survive the trip
     * through QVariantMap.) */
    Q_INVOKABLE QString load() const;
    /* Writes atomically if the text is a JSON object; false (and a message
     * on stderr) otherwise. */
    Q_INVOKABLE bool save(const QString &json) const;
    Q_INVOKABLE QString path() const { return m_path; }

private:
    QString m_path;
};
