#pragma once

/* Sign-in to a streaming service through its own API (Settings → Accounts),
 * for the services whose API a desktop program can use: Twitch (the device
 * code flow), YouTube and Kick (authorisation code with PKCE, answered on a
 * loopback address). The sign-in itself is on the service's page, in the
 * user's web browser; the program only gets tokens, with which it reads the
 * account's name, its stream server and key, and the channel for the chat.
 *
 * Facebook and Instagram (Meta) are otherwise: Meta takes no loopback address,
 * and wants its application secret in no program. What it documents for
 * desktop programs is its page in a window of the program
 * (AccountSignInWindow.qml), whose last address carries the token, without a
 * secret and without a refresh token: when it ends, one signs in again. The
 * account is then one of the user's Pages, or the Instagram account linked to
 * one; every broadcast is made through the API with a key of its own, and its
 * state and comments are read while its dock (BroadcastDock.qml) is shown.
 *
 * Every service needs an application registered with it (a client id, and
 * for YouTube and Kick its secret; Facebook and Instagram share one). The connector's file may carry one
 * ("auth"); else the user types their own once per service.
 *
 * Tokens and typed applications are kept in <data>/accounts, sealed with
 * DPAPI for this Windows user. Nothing of them is logged.
 *
 * For trying it without the services: FLUX_ACCOUNTS_API=http://127.0.0.1:port
 * sends every request there (loopback only) and opens no browser. */

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QTcpServer;
class QTcpSocket;
class QTimer;

class AccountLink : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /* { accountId: { state ("connecting", "connected", "" ), provider, name,
     * login, code, url, error, busy } }; for Facebook and Instagram also
     * stopAt (the address where the sign-in's window ends), targets [{ id,
     * name }], target (the chosen one's id), until (when the sign-in ends, in
     * seconds since 1970; 0: not known to) */
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    /* The services of the applications the user has typed, { provider: true }. */
    Q_PROPERTY(QVariantMap apps READ apps NOTIFY appsChanged)
    /* { accountId: { id, state ("waiting", "ready", "live", "interrupted",
     * "ended"), viewers (-1: not told), url, comments [{ id, name, text, time
     * }] newest first, error, busy } }: the broadcasts made here. */
    Q_PROPERTY(QVariantMap broadcasts READ broadcasts NOTIFY broadcastsChanged)

public:
    explicit AccountLink(QObject *parent = nullptr);

    QVariantMap status() const { return m_status; }
    QVariantMap apps() const;
    QVariantMap broadcasts() const { return m_broadcasts; }

    /* {} for a service without such a sign-in; else { secret (it needs one),
     * registerUrl, redirect (the address to register, "" if none), window (the
     * sign-in's page is shown by the program), broadcasts (it has a
     * BroadcastDock) }. */
    Q_INVOKABLE QVariantMap provider(const QString &id) const;
    /* An empty clientId takes the application typed before. */
    Q_INVOKABLE void connectAccount(const QString &accountId, const QString &provider, const QString &clientId,
                                    const QString &clientSecret);
    Q_INVOKABLE void cancel(const QString &accountId);
    /* Also forgets the tokens, and asks the service to revoke them. */
    Q_INVOKABLE void disconnectAccount(const QString &accountId);
    Q_INVOKABLE void forgetApp(const QString &provider);
    /* Asks for the account's stream server and key: streamReady(). */
    Q_INVOKABLE void fetchStream(const QString &accountId, const QString &title = {});
    /* The address with which the sign-in's window ended. */
    Q_INVOKABLE void windowAnswer(const QString &accountId, const QString &address);
    /* The Page or Instagram account to broadcast to. */
    Q_INVOKABLE void chooseTarget(const QString &accountId, const QString &target);
    /* A dock that shows the broadcast: it is asked about while there is one. */
    Q_INVOKABLE void watchBroadcast(const QString &accountId, bool watch);
    /* Instagram starts only when told; both end when told. */
    Q_INVOKABLE void startBroadcast(const QString &accountId);
    Q_INVOKABLE void endBroadcast(const QString &accountId);

signals:
    void statusChanged();
    void appsChanged();
    void broadcastsChanged();
    /* Signed in: the channel's name in its pages' addresses. */
    void connected(const QString &accountId, const QString &login, const QString &name);
    /* server is "" when the connector's own is to be used; video is the
     * current broadcast's id (YouTube), else "". */
    void streamReady(const QString &accountId, const QString &server, const QString &key, const QString &video);

private:
    using Reply = std::function<void(int status, const QJsonObject &body)>;
    struct Pending {
        int serial = 0;
        QString provider, clientId, clientSecret, verifier, state, redirect, device;
        QPointer<QTcpServer> ipv4, ipv6;
        QPointer<QTimer> timer;
    };

    QUrl url(const QString &host, const QString &path) const;
    void send(const QByteArray &verb, const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
              const QByteArray &body, const QByteArray &contentType, const Reply &reply);
    void postForm(const QUrl &url, const QUrlQuery &form, const Reply &reply);
    void get(const QString &accountId, const QUrl &url, const Reply &reply);

    void startDevice(const QString &accountId);
    void pollDevice(const QString &accountId, int serial, int interval);
    void startLoopback(const QString &accountId);
    void answer(const QString &accountId, int serial, QTcpSocket *socket);
    void exchange(const QString &accountId, int serial, const QString &code);
    void signedIn(const QString &accountId, const QJsonObject &token);
    void withToken(const QString &accountId, const std::function<void(const QJsonObject &auth)> &use);
    void twitchStream(const QString &accountId);
    void youtubeStream(const QString &accountId);
    void youtubeBroadcast(const QString &accountId, const QString &server, const QString &key);
    void kickStream(const QString &accountId);

    void startWindow(const QString &accountId);
    void metaSignedIn(const QString &accountId, const QString &access, qint64 expires);
    void metaTargets(const QString &accountId, const QJsonObject &auth, const QJsonArray &found, const QString &after);
    void metaDone(const QString &accountId, QJsonObject auth, const QJsonArray &targets);
    void metaStream(const QString &accountId, const QString &title);
    void metaCreate(const QString &accountId, const QString &title);
    bool takeBroadcast(const QString &accountId, const QJsonObject &body);
    void metaCall(const QString &accountId, const QByteArray &verb, const QString &path, const QUrlQuery &fields,
                  const std::function<void(bool ok, const QJsonObject &body, const QString &error)> &reply);
    void pollBroadcast(const QString &accountId);
    void dropBroadcast(const QString &accountId);
    void setBroadcast(const QString &accountId, const QVariantMap &values);
    void broadcastAction(const QString &accountId, const QUrlQuery &fields, const QString &state);

    bool current(const QString &accountId, int serial) const;
    void finish(const QString &accountId);
    void setStatus(const QString &accountId, const QVariantMap &values);
    void fail(const QString &accountId, const QString &error);
    QJsonObject load(const QString &accountId) const;
    bool store(const QString &accountId, const QJsonObject &auth) const;
    void open(const QUrl &url) const;

    QNetworkAccessManager m_network;
    QVariantMap m_status;
    QHash<QString, Pending> m_pending;
    int m_serial = 0;
    QVariantMap m_broadcasts;
    struct Watch {
        int docks = 0;
        int wait = 0; /* seconds more than usual, when asked to slow down */
        bool asking = false;
        QPointer<QTimer> timer;
    };
    QHash<QString, Watch> m_watches;
    QUrl m_test;
};
