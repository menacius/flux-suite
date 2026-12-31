#pragma once

/* The remote API: a WebSocket server that speaks the protocol of
 * obs-websocket 5 (RPC version 1), so Stream Deck, Bitfocus Companion,
 * Touch Portal and scripts that drive OBS drive Flux Broadcaster too.
 *
 * Op codes, authentication (SHA-256 challenge), event subscriptions,
 * request batches and status codes are those of obs-websocket; the
 * requests are the ones that map onto the Broadcaster (scenes, studio
 * mode, transitions, scene items, inputs and their audio, media, outputs,
 * stream, record, replay buffer), plus a few of its own named Flux*.
 * docs/architecture/FLUX_BROADCASTER_REMOTE_API.md lists them.
 *
 * Settings (AppSettings): remoteEnabled (off by default), remotePort
 * (4455), remoteAuth (on), remotePassword (made on first use). The
 * password is kept in settings.json as obs-websocket keeps its own.
 * FLUX_BROADCASTER_REMOTE="<port>[;<password>]" turns it on for tests,
 * whatever the settings say. */

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlEngine;
class QJSEngine;
class WebSocketServer;

class RemoteServer : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(int port READ port NOTIFY stateChanged)
    Q_PROPERTY(int clients READ clients NOTIFY stateChanged)
    /* Why it is not running when it should: the port is taken. */
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    /* This computer's IPv4 addresses, for the settings page. */
    Q_PROPERTY(QStringList addresses READ addresses CONSTANT)
    /* Set by FLUX_BROADCASTER_REMOTE: the settings page says so. */
    Q_PROPERTY(bool overridden READ overridden CONSTANT)

public:
    /* A request's outcome: obs-websocket's status code, a comment, data. */
    struct Result {
        int code = 100;
        QString comment;
        QJsonObject data;
    };

    static RemoteServer *instance();
    static RemoteServer *create(QQmlEngine *, QJSEngine *);

    /* Reads the settings and follows them from now on. Call once the
     * controllers exist (after the interface loads). */
    void start();
    /* Tells clients the app is closing (ExitStarted) and stops. */
    void shutdown();

    bool running() const;
    int port() const;
    int clients() const;
    QString error() const { return m_error; }
    QStringList addresses() const;
    bool overridden() const { return m_override; }

    /* A new random password, stored; returns it. */
    Q_INVOKABLE QString newPassword();

signals:
    void stateChanged();

private:
    explicit RemoteServer(QObject *parent = nullptr);

    struct Session {
        bool identified = false;
        quint32 events = 0;
        QByteArray challenge;
        QByteArray salt;
        quint64 incoming = 0;
        quint64 outgoing = 0;
    };
    struct Batch {
        quint64 session = 0;
        QString requestId;
        QJsonArray requests;
        int next = 0;
        bool haltOnFailure = false;
        int executionType = 0;
        QJsonArray results;
    };

    void applySettings();
    void onConnected(quint64 id);
    void onText(quint64 id, const QByteArray &text);
    void onDisconnected(quint64 id);
    void send(quint64 id, int op, const QJsonObject &d);
    void runBatch(std::shared_ptr<Batch> batch);
    Result handle(const QString &type, const QJsonObject &data, quint64 session);
    QStringList requestTypes() const;

    /* Events: a snapshot of what clients can watch, compared after every change. */
    struct Snapshot {
        QString program, preview;
        bool studio = false;
        QList<QPair<QString, QString>> scenes; /* uuid, name */
        QHash<QString, bool> itemEnabled;      /* "<scene uuid>/<item id>" */
        QHash<QString, bool> itemLocked;
        QHash<QString, QPair<bool, double>> audio; /* source id: muted, volume dB */
        bool streaming = false, recording = false, recordPaused = false, replay = false, virtualCamera = false;
        QHash<QString, QString> saved; /* replay output id: last saved file */
        int transitionMs = 0;
        QString transition; /* its name */
        bool transitioning = false;
        QString recordPath;
        QVariantList cameras; /* EngineController::cameras */
    };
    Snapshot snapshot() const;
    QString currentTransition() const;
    void scheduleDiff();
    void diff();
    void sendMeters();
    void emitEvent(const QString &type, quint32 intent, const QJsonObject &data);
    bool anyIdentified(quint32 intent) const;

    WebSocketServer *m_server = nullptr;
    QHash<quint64, Session> m_sessions;
    bool m_started = false;
    bool m_override = false;
    int m_overridePort = 0;
    QString m_overridePassword;
    QString m_error;
    int m_listeningPort = 0;
    /* TriggerStudioModeTransition cuts, whatever the interface's transition. */
    Snapshot m_last;
    bool m_haveLast = false;
    QTimer m_diffTimer;
    qint64 m_lastMeters = 0;
};
