#pragma once

/* Scene Automations (formerly Scene Switcher): macros that act on their own, in the manner of OBS's
 * Advanced Scene Switcher. A macro has conditions (the window in front, the
 * time of day, how long the computer has been idle, the scene on the program
 * or in the preview, an output running, a media file's state) and actions
 * (switch scene, start or stop the stream or recording, control a media
 * file, mute a channel, show or hide a source, wait). When its conditions
 * come true its actions run once; with "switch back" the scene it left
 * returns when they stop being true.
 *
 * The macros are part of the scene collection (EngineController::switcherData);
 * the Switcher looks at them four times a second. SceneSwitcherWindow.qml
 * edits them. A macro is a map:
 *   {id, name, enabled, logic ("all"|"any"), revert, cooldown (s),
 *    conditions: [{type, not, hold (s), ...}], actions: [{type, ...}]}
 * with conditions of type
 *   window {field "title"|"exe", text (a regular expression)}
 *   time {from "HH:mm", to "HH:mm", days (bits 0..6: Monday first)}
 *   idle {seconds}
 *   scene {where "program"|"preview", scene}
 *   output {output "stream"|"record", on}
 *   media {source, state "ended"|"playing"|"paused"}
 * and actions of type
 *   scene {scene, target "program"|"preview"}
 *   output {output "stream"|"record", action "start"|"stop"|"toggle"}
 *   media {source, action "play"|"pause"|"restart"|"next"|"previous"}
 *   mute {channel, state "mute"|"unmute"|"toggle"}
 *   visible {scene, source, visible}
 *   wait {seconds} */

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class SceneSwitcher : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    /* The master switch: off, no macro acts. */
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QVariantList macros READ macros NOTIFY macrosChanged)
    /* The ids of the macros whose conditions are true now. */
    Q_PROPERTY(QVariantList active READ active NOTIFY activeChanged)
    /* "Name · when" of the macro that acted last. */
    Q_PROPERTY(QString lastRun READ lastRun NOTIFY activeChanged)
    Q_PROPERTY(QVariantList conditionTypes READ conditionTypes CONSTANT)
    Q_PROPERTY(QVariantList actionTypes READ actionTypes CONSTANT)

public:
    explicit SceneSwitcher(QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QVariantList macros() const { return m_macros; }
    QVariantList active() const;
    QString lastRun() const { return m_lastRun; }
    QVariantList conditionTypes() const;
    QVariantList actionTypes() const;

    /* Starts the look; the window calls it, and so does the main window. */
    Q_INVOKABLE void start();
    Q_INVOKABLE int addMacro();
    Q_INVOKABLE void removeMacro(int id);
    Q_INVOKABLE int duplicateMacro(int id);
    Q_INVOKABLE void moveMacro(int id, int by);
    /* Replaces the macro (its id stays). */
    Q_INVOKABLE void setMacro(int id, const QVariantMap &macro);
    /* The actions now, whatever the conditions say. */
    Q_INVOKABLE void runMacro(int id);
    /* A new condition or action of a type, with its starting values. */
    Q_INVOKABLE QVariantMap newCondition(const QString &type) const;
    Q_INVOKABLE QVariantMap newAction(const QString &type) const;
    /* The window in front: {title, exe}. */
    Q_INVOKABLE QVariantMap foreground() const;
    /* The channels a mute action can name: [{id, name}]. */
    Q_INVOKABLE QVariantList channelChoices() const;

signals:
    void enabledChanged();
    void macrosChanged();
    void activeChanged();

private:
    struct Runtime {
        bool state = false;
        bool seen = false;       /* evaluated at least once */
        qint64 lastRun = 0;      /* ms since the epoch */
        QHash<int, qint64> since; /* condition index -> when it became true */
        int returnTo = 0;        /* the scene to go back to, 0: none */
        int takenScene = 0;      /* the scene this macro put on the program */
        QVariantList script;     /* actions still to run */
        qint64 resumeAt = 0;     /* a wait ends */
    };

    void tick();
    bool evaluate(const QVariantMap &macro, Runtime &runtime, qint64 now);
    bool condition(const QVariantMap &condition, int index, Runtime &runtime, qint64 now);
    void fire(const QVariantMap &macro, Runtime &runtime, qint64 now);
    void runScript(Runtime &runtime, qint64 now);
    void perform(const QVariantMap &action, Runtime &runtime);
    void goToScene(int scene, Runtime *runtime);
    void load();
    void store();
    int indexOfMacro(int id) const;
    QVariantMap macroById(int id) const;

    bool m_enabled = true;
    QVariantList m_macros;
    int m_nextId = 1;
    QHash<int, Runtime> m_runtime;
    QTimer m_timer;
    QString m_lastRun;
    bool m_started = false;
    QVariantMap m_front; /* the window in front, this tick */
};
