#pragma once

/* Sign-in to a streaming service through its own API (Settings → Accounts),
 * for the services whose API a desktop program can use: Twitch (the device
 * code flow), YouTube and Kick (authorisation code with PKCE, answered on a
 * loopback address). The sign-in itself is on the service's page, in the
 * user's web browser; the program only gets tokens, with which it reads the
 * account's name, its stream server and key, and the channel for the chat.
 *
 * Every service needs an application registered with it (a client id, and
 * for YouTube and Kick its secret). The connector's file may carry one
 * ("auth"); else the user types their own once per service.
 *
 * Tokens and typed applications are kept in <data>/accounts, sealed with
 * DPAPI for this Windows user. Nothing of them is logged.
 *
 * For trying it without the services: FLUX_ACCOUNTS_API=http://127.0.0.1:port
 * sends every request there (loopback only) and opens no browser. */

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
     * login, code, url, error, busy } } */
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    /* The services of the applications the user has typed, { provider: true }. */
    Q_PROPERTY(QVariantMap apps READ apps NOTIFY appsChanged)

public:
    explicit AccountLink(QObject *parent = nullptr);

    QVariantMap status() const { return m_status; }
    QVariantMap apps() const;

    /* {} for a service without such a sign-in; else { secret (it needs one),
     * registerUrl, redirect (the address to register, "" if none) }. */
    Q_INVOKABLE QVariantMap provider(const QString &id) const;
    /* An empty clientId takes the application typed before. */
    Q_INVOKABLE void connectAccount(const QString &accountId, const QString &provider, const QString &clientId,
                                    const QString &clientSecret);
    Q_INVOKABLE void cancel(const QString &accountId);
    /* Also forgets the tokens, and asks the service to revoke them. */
    Q_INVOKABLE void disconnectAccount(const QString &accountId);
    Q_INVOKABLE void forgetApp(const QString &provider);
    /* Asks for the account's stream server and key: streamReady(). */
    Q_INVOKABLE void fetchStream(const QString &accountId);

signals:
    void statusChanged();
    void appsChanged();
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
    QUrl m_test;
};
