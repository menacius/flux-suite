#pragma once

/* Scene Automations (formerly Scene Switcher): macros that act on their own, in the manner of OBS's
 * Advanced Scene Switcher. A macro has conditions and actions; when its
 * conditions come true its actions run once, and with "switch back" the scene
 * it left returns when they stop being true.
 *
 * The macros are part of the scene collection (EngineController::switcherData);
 * the Switcher looks at them four times a second. SceneSwitcherWindow.qml
 * edits them. A macro is a map:
 *   {id, name, enabled, logic ("all"|"any"), revert, cooldown (s),
 *    conditions: [{type, not, hold (s), ...}], actions: [{type, ...}]}
 * What else a condition or action holds, per type, is described once, by
 * fields(): the window draws its controls from it, and a new entry starts with
 * its defaults. The types of plugins (register_automation of the SDK) are
 * "plugin:<DLL>/<id>". Variables (the "variable" condition and action, and ${name}
 * in texts) last as long as the app runs. */

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <map>

class QNetworkAccessManager;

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
    ~SceneSwitcher() override;
    /* The interface's, once it has made it; else null. */
    static SceneSwitcher *instance() { return s_instance; }

    /* Looks at the conditions now, not at the next quarter of a second: what
     * a plugin's condition is about has changed. */
    void look();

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
    /* The controls of a condition (list "conditions") or an action, as it is
     * now: [{key, kind ("choice", "number", "text", "color", "days", "front", "note": only a text), label,
     * def, options [{id, label, value}], missing, icon, placeholder, suffix, width,
     * from, to}]. */
    Q_INVOKABLE QVariantList fields(const QString &list, const QVariantMap &entry) const;
    /* The window in front: {title, exe}. */
    Q_INVOKABLE QVariantMap foreground() const;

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
        QHash<int, QVariant> memory; /* condition index -> what it saw last */
        int returnTo = 0;        /* the scene to go back to, 0: none */
        int takenScene = 0;      /* the scene this macro put on the program */
        QVariantList script;     /* actions still to run */
        qint64 resumeAt = 0;     /* a wait ends */
    };
    /* A channel's volume on its way. */
    struct Fade {
        double from = 0, to = 0;
        qint64 start = 0, ms = 0;
    };

    static SceneSwitcher *s_instance;

    void tick();
    void lookAtMacros();
    bool evaluate(const QVariantMap &macro, Runtime &runtime, qint64 now);
    bool condition(const QVariantMap &condition, int index, Runtime &runtime, qint64 now);
    void fire(const QVariantMap &macro, Runtime &runtime, qint64 now);
    void runScript(Runtime &runtime, qint64 now);
    void perform(const QVariantMap &action, Runtime &runtime);
    void performSet(const QVariantMap &action); /* the virtual set ones */
    void goToScene(int scene, Runtime *runtime, int transition = 0, int ms = 0);
    void fadeStep();
    /* ${name} replaced by the variable's value. */
    QString expanded(QString text) const;
    QStringList processes();
    void load();
    void store();
    int indexOfMacro(int id) const;
    QVariantMap macroById(int id) const;

    bool m_enabled = true;
    QVariantList m_macros;
    int m_nextId = 1;
    /* std::map: a macro running another keeps its own Runtime in place. */
    std::map<int, Runtime> m_runtime;
    std::map<QString, Fade> m_fades; /* by channel id */
    QHash<QString, QString> m_variables;
    QTimer m_fadeTimer;
    QNetworkAccessManager *m_network = nullptr;
    int m_scene = 0, m_sceneBefore = 0; /* the program, and what it was */
    bool m_sceneMoved = false;          /* it changed since the last look */
    QStringList m_processes;            /* this tick's, when asked for */
    bool m_processesKnown = false;
    QTimer m_timer;
    QString m_lastRun;
    bool m_started = false;
    bool m_looking = false, m_lookAgain = false; /* inside tick(); look() came meanwhile */
    QVariantMap m_front; /* the window in front, this tick */
};
