#include "account-link.h"

#include "workspace.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <windows.h>

#include <dpapi.h>

#include <algorithm>
#include <cstdio>

namespace {

constexpr int kSignInSeconds = 600;
constexpr qint64 kMaxReply = 1 << 20;
/* Kick wants the redirect address exactly as registered: a port of its own. */
constexpr quint16 kKickPort = 17563;

QString accounts_dir() { return Workspace::dataRootPath() + QStringLiteral("/accounts"); }

QString file_of(const QString &name, const QString &suffix)
{
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
    if (!safe.match(name).hasMatch())
        return {};
    return accounts_dir() + QLatin1Char('/') + name + suffix;
}

bool write_sealed(const QString &path, const QJsonObject &value)
{
    if (path.isEmpty() || !QDir().mkpath(accounts_dir()))
        return false;
    QByteArray plain = QJsonDocument(value).toJson(QJsonDocument::Compact);
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE *>(plain.data())};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Flux Broadcaster account", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    QSaveFile file(path);
    const bool written = file.open(QIODevice::WriteOnly) &&
                         file.write(reinterpret_cast<const char *>(out.pbData), out.cbData) == qint64(out.cbData) &&
                         file.commit();
    LocalFree(out.pbData);
    return written;
}

QJsonObject read_sealed(const QString &path)
{
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return {};
    QByteArray sealed = file.read(kMaxReply);
    DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE *>(sealed.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    const QJsonObject value =
        QJsonDocument::fromJson(QByteArray(reinterpret_cast<const char *>(out.pbData), int(out.cbData))).object();
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return value;
}

QString random_text()
{
    QByteArray bytes(32, Qt::Uninitialized);
    for (char &c : bytes)
        c = char(QRandomGenerator::system()->bounded(256));
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QUrlQuery form(std::initializer_list<std::pair<const char *, QString>> fields)
{
    QUrlQuery query;
    for (const auto &[name, value] : fields)
        if (!value.isEmpty())
            query.addQueryItem(QLatin1String(name), QString::fromLatin1(QUrl::toPercentEncoding(value)));
    return query;
}

/* What the service said was wrong, without anything else of its answer. */
QString reason(int status, const QJsonObject &body)
{
    QString text = body.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
    for (const char *key : {"error_description", "message", "error"}) {
        if (text.isEmpty())
            text = body.value(QLatin1String(key)).toString();
    }
    if (text.isEmpty())
        text = status > 0 ? QStringLiteral("HTTP %1").arg(status) : AccountLink::tr("No answer from the service.");
    return text.left(300);
}

QJsonObject first(const QJsonObject &body, const char *list)
{
    return body.value(QLatin1String(list)).toArray().first().toObject();
}

} // namespace

AccountLink::AccountLink(QObject *parent) : QObject(parent)
{
    const QUrl test(qEnvironmentVariable("FLUX_ACCOUNTS_API"));
    if (test.scheme() == QLatin1String("http") && test.host() == QLatin1String("127.0.0.1"))
        m_test = test;
    /* Who is signed in from before. */
    const QStringList files = QDir(accounts_dir()).entryList({QStringLiteral("*.auth")}, QDir::Files);
    for (const QString &file : files) {
        const QString id = file.chopped(5);
        const QJsonObject auth = load(id);
        if (auth.isEmpty())
            continue;
        m_status.insert(id, QVariantMap{{QStringLiteral("state"), QStringLiteral("connected")},
                                        {QStringLiteral("provider"), auth.value(QStringLiteral("provider")).toString()},
                                        {QStringLiteral("name"), auth.value(QStringLiteral("name")).toString()},
                                        {QStringLiteral("login"), auth.value(QStringLiteral("login")).toString()}});
    }
}

QVariantMap AccountLink::apps() const
{
    QVariantMap apps;
    const QStringList files = QDir(accounts_dir()).entryList({QStringLiteral("*.app")}, QDir::Files);
    for (const QString &file : files)
        apps.insert(file.chopped(4), true);
    return apps;
}

QVariantMap AccountLink::provider(const QString &id) const
{
    auto make = [](bool secret, const char *registerUrl, const QString &redirect) {
        return QVariantMap{{QStringLiteral("secret"), secret},
                           {QStringLiteral("registerUrl"), QString::fromLatin1(registerUrl)},
                           {QStringLiteral("redirect"), redirect}};
    };
    if (id == QLatin1String("twitch"))
        return make(false, "https://dev.twitch.tv/console/apps/create", {});
    if (id == QLatin1String("youtube"))
        return make(true, "https://console.cloud.google.com/apis/credentials", {});
    if (id == QLatin1String("kick"))
        return make(true, "https://kick.com/settings/developer",
                    QStringLiteral("http://localhost:%1/callback").arg(kKickPort));
    return {};
}

QUrl AccountLink::url(const QString &host, const QString &path) const
{
    if (m_test.isEmpty())
        return QUrl(QStringLiteral("https://") + host + path);
    return QUrl(m_test.toString(QUrl::RemovePath) + QLatin1Char('/') + host + path);
}

void AccountLink::open(const QUrl &address) const
{
    if (!m_test.isEmpty()) {
        std::fprintf(stderr, "[accounts] open %s\n", address.toEncoded().constData());
        std::fflush(stderr);
        return;
    }
    QDesktopServices::openUrl(address);
}

void AccountLink::send(const QByteArray &verb, const QUrl &address, const QList<QPair<QByteArray, QByteArray>> &headers,
                       const QByteArray &body, const QByteArray &contentType, const Reply &reply)
{
    QNetworkRequest request(address);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    for (const auto &header : headers)
        request.setRawHeader(header.first, header.second);
    if (!contentType.isEmpty())
        request.setHeader(QNetworkRequest::ContentTypeHeader, contentType);
    QNetworkReply *answer = m_network.sendCustomRequest(request, verb, body);
    connect(answer, &QNetworkReply::finished, this, [answer, reply] {
        answer->deleteLater();
        const int status = answer->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply(status, QJsonDocument::fromJson(answer->read(kMaxReply)).object());
    });
}

void AccountLink::postForm(const QUrl &address, const QUrlQuery &fields, const Reply &reply)
{
    send("POST", address, {}, fields.toString(QUrl::FullyEncoded).toLatin1(), "application/x-www-form-urlencoded", reply);
}

void AccountLink::get(const QString &accountId, const QUrl &address, const Reply &reply)
{
    withToken(accountId, [this, address, reply](const QJsonObject &auth) {
        QList<QPair<QByteArray, QByteArray>> headers{
            {"Authorization", "Bearer " + auth.value(QStringLiteral("access")).toString().toUtf8()}};
        if (auth.value(QStringLiteral("provider")).toString() == QLatin1String("twitch"))
            headers.append({"Client-Id", auth.value(QStringLiteral("clientId")).toString().toUtf8()});
        send("GET", address, headers, {}, {}, reply);
    });
}

bool AccountLink::current(const QString &accountId, int serial) const
{
    const auto it = m_pending.constFind(accountId);
    return it != m_pending.constEnd() && it->serial == serial;
}

void AccountLink::finish(const QString &accountId)
{
    const Pending pending = m_pending.take(accountId);
    for (QTcpServer *server : {pending.ipv4.data(), pending.ipv6.data()}) {
        if (server) {
            server->close();
            server->deleteLater();
        }
    }
    if (pending.timer) {
        pending.timer->stop();
        pending.timer->deleteLater();
    }
}

void AccountLink::setStatus(const QString &accountId, const QVariantMap &values)
{
    QVariantMap entry = m_status.value(accountId).toMap();
    for (auto it = values.begin(); it != values.end(); ++it)
        entry.insert(it.key(), it.value());
    m_status.insert(accountId, entry);
    emit statusChanged();
}

void AccountLink::fail(const QString &accountId, const QString &error)
{
    finish(accountId);
    const bool signedInBefore = !load(accountId).isEmpty();
    setStatus(accountId, {{QStringLiteral("state"), signedInBefore ? QStringLiteral("connected") : QString()},
                          {QStringLiteral("error"), error},
                          {QStringLiteral("code"), QString()},
                          {QStringLiteral("url"), QString()},
                          {QStringLiteral("busy"), false}});
}

QJsonObject AccountLink::load(const QString &accountId) const
{
    return read_sealed(file_of(accountId, QStringLiteral(".auth")));
}

bool AccountLink::store(const QString &accountId, const QJsonObject &auth) const
{
    return write_sealed(file_of(accountId, QStringLiteral(".auth")), auth);
}

void AccountLink::connectAccount(const QString &accountId, const QString &id, const QString &clientId,
                                 const QString &clientSecret)
{
    const QVariantMap service = provider(id);
    if (service.isEmpty() || file_of(accountId, {}).isEmpty())
        return;
    finish(accountId);

    QString client = clientId.trimmed();
    QString secret = clientSecret.trimmed();
    const QString appFile = file_of(id, QStringLiteral(".app"));
    if (client.isEmpty()) {
        const QJsonObject app = read_sealed(appFile);
        client = app.value(QStringLiteral("clientId")).toString();
        secret = app.value(QStringLiteral("clientSecret")).toString();
    }
    if (client.isEmpty() || (service.value(QStringLiteral("secret")).toBool() && secret.isEmpty())) {
        fail(accountId, service.value(QStringLiteral("secret")).toBool() ? tr("Fill in the application’s client ID and secret first.")
                                                                         : tr("Fill in the application’s client ID first."));
        return;
    }

    Pending &pending = m_pending[accountId];
    pending.serial = ++m_serial;
    pending.provider = id;
    pending.clientId = client;
    pending.clientSecret = secret;
    setStatus(accountId, {{QStringLiteral("state"), QStringLiteral("connecting")},
                          {QStringLiteral("provider"), id},
                          {QStringLiteral("error"), QString()},
                          {QStringLiteral("code"), QString()},
                          {QStringLiteral("url"), QString()}});
    if (id == QLatin1String("twitch"))
        startDevice(accountId);
    else
        startLoopback(accountId);
}

void AccountLink::cancel(const QString &accountId)
{
    if (!m_pending.contains(accountId))
        return;
    fail(accountId, {});
}

void AccountLink::startDevice(const QString &accountId)
{
    const Pending &pending = m_pending[accountId];
    const int serial = pending.serial;
    postForm(url(QStringLiteral("id.twitch.tv"), QStringLiteral("/oauth2/device")),
             form({{"client_id", pending.clientId}, {"scopes", QStringLiteral("channel:read:stream_key")}}),
             [this, accountId, serial](int status, const QJsonObject &body) {
                 if (!current(accountId, serial))
                     return;
                 const QString device = body.value(QStringLiteral("device_code")).toString();
                 const QUrl page(body.value(QStringLiteral("verification_uri")).toString());
                 if (status != 200 || device.isEmpty() || page.scheme() != QLatin1String("https")) {
                     fail(accountId, reason(status, body));
                     return;
                 }
                 m_pending[accountId].device = device;
                 setStatus(accountId, {{QStringLiteral("code"), body.value(QStringLiteral("user_code")).toString()},
                                       {QStringLiteral("url"), page.toString()}});
                 open(page);
                 const int interval = std::clamp(body.value(QStringLiteral("interval")).toInt(5), 1, 30);
                 QTimer::singleShot(std::clamp(body.value(QStringLiteral("expires_in")).toInt(600), 30, 1800) * 1000, this,
                                    [this, accountId, serial] {
                                        if (current(accountId, serial))
                                            fail(accountId, tr("The sign-in was not finished in time."));
                                    });
                 pollDevice(accountId, serial, interval);
             });
}

void AccountLink::pollDevice(const QString &accountId, int serial, int interval)
{
    QTimer::singleShot(interval * 1000, this, [this, accountId, serial, interval] {
        if (!current(accountId, serial))
            return;
        const Pending &pending = m_pending[accountId];
        postForm(url(QStringLiteral("id.twitch.tv"), QStringLiteral("/oauth2/token")),
                 form({{"client_id", pending.clientId},
                       {"scopes", QStringLiteral("channel:read:stream_key")},
                       {"device_code", pending.device},
                       {"grant_type", QStringLiteral("urn:ietf:params:oauth:grant-type:device_code")}}),
                 [this, accountId, serial, interval](int status, const QJsonObject &body) {
                     if (!current(accountId, serial))
                         return;
                     if (status == 200) {
                         signedIn(accountId, body);
                         return;
                     }
                     const QString said = body.value(QStringLiteral("message")).toString();
                     if (said == QLatin1String("authorization_pending"))
                         pollDevice(accountId, serial, interval);
                     else if (said == QLatin1String("slow_down"))
                         pollDevice(accountId, serial, interval + 5);
                     else
                         fail(accountId, reason(status, body));
                 });
    });
}

void AccountLink::startLoopback(const QString &accountId)
{
    Pending &pending = m_pending[accountId];
    const bool kick = pending.provider == QLatin1String("kick");
    const int serial = pending.serial;

    auto *server = new QTcpServer(this);
    if (!server->listen(QHostAddress::LocalHost, kick ? kKickPort : 0)) {
        delete server;
        fail(accountId, tr("The local port for the sign-in’s answer is taken."));
        return;
    }
    pending.ipv4 = server;
    QList<QTcpServer *> servers{server};
    if (kick) {
        /* "localhost" may mean ::1 to the browser. */
        auto *other = new QTcpServer(this);
        if (other->listen(QHostAddress::LocalHostIPv6, kKickPort)) {
            pending.ipv6 = other;
            servers.append(other);
        } else {
            delete other;
        }
    }
    for (QTcpServer *listening : std::as_const(servers)) {
        connect(listening, &QTcpServer::newConnection, this, [this, accountId, serial, listening] {
            while (QTcpSocket *socket = listening->nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this,
                        [this, accountId, serial, socket] { answer(accountId, serial, socket); });
            }
        });
    }

    pending.verifier = random_text();
    pending.state = random_text();
    pending.redirect = kick ? QStringLiteral("http://localhost:%1/callback").arg(kKickPort)
                            : QStringLiteral("http://127.0.0.1:%1").arg(server->serverPort());
    const QString challenge = QString::fromLatin1(
        QCryptographicHash::hash(pending.verifier.toLatin1(), QCryptographicHash::Sha256)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    QUrlQuery query = form({{"client_id", pending.clientId},
                            {"response_type", QStringLiteral("code")},
                            {"redirect_uri", pending.redirect},
                            {"scope", kick ? QStringLiteral("user:read channel:read streamkey:read")
                                           : QStringLiteral("https://www.googleapis.com/auth/youtube")},
                            {"state", pending.state},
                            {"code_challenge", challenge},
                            {"code_challenge_method", QStringLiteral("S256")}});
    if (!kick) {
        query.addQueryItem(QStringLiteral("access_type"), QStringLiteral("offline"));
        query.addQueryItem(QStringLiteral("prompt"), QStringLiteral("consent"));
    }
    QUrl page = kick ? url(QStringLiteral("id.kick.com"), QStringLiteral("/oauth/authorize"))
                     : url(QStringLiteral("accounts.google.com"), QStringLiteral("/o/oauth2/v2/auth"));
    page.setQuery(query);
    setStatus(accountId, {{QStringLiteral("url"), page.toString(QUrl::FullyEncoded)}});
    open(page);

    QTimer::singleShot(kSignInSeconds * 1000, this, [this, accountId, serial] {
        if (current(accountId, serial))
            fail(accountId, tr("The sign-in was not finished in time."));
    });
}

void AccountLink::answer(const QString &accountId, int serial, QTcpSocket *socket)
{
    if (!current(accountId, serial) || !socket->canReadLine())
        return;
    const QList<QByteArray> line = socket->readLine(8192).split(' ');
    const QUrlQuery query(QUrl::fromEncoded(line.value(1)).query(QUrl::FullyEncoded));
    const QString state = query.queryItemValue(QStringLiteral("state"), QUrl::FullyDecoded);
    const QString code = query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded);
    const QString error = query.queryItemValue(QStringLiteral("error"), QUrl::FullyDecoded);
    /* Only the answer to this sign-in counts: its state is not guessed. */
    const bool ours = state == m_pending[accountId].state;
    const QString text = ours && !code.isEmpty() ? tr("Signed in. You can close this page and return to Flux Broadcaster.")
                                                 : tr("The sign-in did not succeed. Return to Flux Broadcaster.");
    const QByteArray page = "<!doctype html><meta charset=\"utf-8\"><title>Flux Broadcaster</title><p>" +
                            text.toHtmlEscaped().toUtf8() + "</p>";
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                  QByteArray::number(page.size()) + "\r\n\r\n" + page);
    socket->disconnectFromHost();
    if (!ours)
        return;
    if (code.isEmpty())
        fail(accountId, error.isEmpty() ? tr("The sign-in was refused.") : error.left(200));
    else
        exchange(accountId, serial, code);
}

void AccountLink::exchange(const QString &accountId, int serial, const QString &code)
{
    const Pending &pending = m_pending[accountId];
    const bool kick = pending.provider == QLatin1String("kick");
    const QUrl address = kick ? url(QStringLiteral("id.kick.com"), QStringLiteral("/oauth/token"))
                              : url(QStringLiteral("oauth2.googleapis.com"), QStringLiteral("/token"));
    postForm(address,
             form({{"grant_type", QStringLiteral("authorization_code")},
                   {"code", code},
                   {"client_id", pending.clientId},
                   {"client_secret", pending.clientSecret},
                   {"redirect_uri", pending.redirect},
                   {"code_verifier", pending.verifier}}),
             [this, accountId, serial](int status, const QJsonObject &body) {
                 if (!current(accountId, serial))
                     return;
                 if (status == 200)
                     signedIn(accountId, body);
                 else
                     fail(accountId, reason(status, body));
             });
}

void AccountLink::signedIn(const QString &accountId, const QJsonObject &token)
{
    const Pending pending = m_pending.value(accountId);
    const QString access = token.value(QStringLiteral("access_token")).toString();
    if (access.isEmpty()) {
        fail(accountId, tr("The service gave no token."));
        return;
    }
    QJsonObject auth{{QStringLiteral("provider"), pending.provider},
                     {QStringLiteral("clientId"), pending.clientId},
                     {QStringLiteral("clientSecret"), pending.clientSecret},
                     {QStringLiteral("access"), access},
                     {QStringLiteral("refresh"), token.value(QStringLiteral("refresh_token")).toString()},
                     {QStringLiteral("expires"),
                      double(QDateTime::currentSecsSinceEpoch() + qint64(token.value(QStringLiteral("expires_in")).toDouble(3600)))}};
    if (!store(accountId, auth)) {
        fail(accountId, tr("Could not keep the sign-in on this computer."));
        return;
    }
    /* The application worked: the next account of this service needs none. */
    write_sealed(file_of(pending.provider, QStringLiteral(".app")),
                 {{QStringLiteral("clientId"), pending.clientId}, {QStringLiteral("clientSecret"), pending.clientSecret}});
    emit appsChanged();

    QUrl who;
    if (pending.provider == QLatin1String("twitch"))
        who = url(QStringLiteral("api.twitch.tv"), QStringLiteral("/helix/users"));
    else if (pending.provider == QLatin1String("kick"))
        who = url(QStringLiteral("api.kick.com"), QStringLiteral("/public/v1/channels"));
    else
        who = url(QStringLiteral("www.googleapis.com"), QStringLiteral("/youtube/v3/channels?part=snippet&mine=true"));
    const int serial = pending.serial;
    get(accountId, who, [this, accountId, serial](int status, const QJsonObject &body) {
        if (!current(accountId, serial))
            return;
        QJsonObject kept = load(accountId);
        const QString service = kept.value(QStringLiteral("provider")).toString();
        QString login, name, userId;
        if (service == QLatin1String("twitch")) {
            const QJsonObject user = first(body, "data");
            login = user.value(QStringLiteral("login")).toString();
            name = user.value(QStringLiteral("display_name")).toString();
            userId = user.value(QStringLiteral("id")).toString();
        } else if (service == QLatin1String("kick")) {
            const QJsonObject channel = first(body, "data");
            login = channel.value(QStringLiteral("slug")).toString();
            name = login;
        } else {
            const QJsonObject channel = first(body, "items");
            const QJsonObject snippet = channel.value(QStringLiteral("snippet")).toObject();
            userId = channel.value(QStringLiteral("id")).toString();
            login = userId;
            name = snippet.value(QStringLiteral("title")).toString();
        }
        if (status != 200 || login.isEmpty()) {
            QFile::remove(file_of(accountId, QStringLiteral(".auth")));
            fail(accountId, service == QLatin1String("youtube") && status == 200 ? tr("This Google account has no YouTube channel.")
                                                                               : reason(status, body));
            return;
        }
        kept.insert(QStringLiteral("login"), login);
        kept.insert(QStringLiteral("name"), name);
        kept.insert(QStringLiteral("userId"), userId);
        store(accountId, kept);
        finish(accountId);
        setStatus(accountId, {{QStringLiteral("state"), QStringLiteral("connected")},
                              {QStringLiteral("name"), name},
                              {QStringLiteral("login"), login},
                              {QStringLiteral("error"), QString()},
                              {QStringLiteral("code"), QString()},
                              {QStringLiteral("url"), QString()}});
        emit connected(accountId, login, name);
    });
}

void AccountLink::withToken(const QString &accountId, const std::function<void(const QJsonObject &)> &use)
{
    const QJsonObject auth = load(accountId);
    if (auth.isEmpty()) {
        fail(accountId, tr("Sign in again."));
        return;
    }
    if (auth.value(QStringLiteral("expires")).toDouble() > double(QDateTime::currentSecsSinceEpoch() + 60)) {
        use(auth);
        return;
    }
    const QString service = auth.value(QStringLiteral("provider")).toString();
    const QUrl address = service == QLatin1String("twitch") ? url(QStringLiteral("id.twitch.tv"), QStringLiteral("/oauth2/token"))
                         : service == QLatin1String("kick")
                             ? url(QStringLiteral("id.kick.com"), QStringLiteral("/oauth/token"))
                             : url(QStringLiteral("oauth2.googleapis.com"), QStringLiteral("/token"));
    postForm(address,
             form({{"grant_type", QStringLiteral("refresh_token")},
                   {"refresh_token", auth.value(QStringLiteral("refresh")).toString()},
                   {"client_id", auth.value(QStringLiteral("clientId")).toString()},
                   {"client_secret", auth.value(QStringLiteral("clientSecret")).toString()}}),
             [this, accountId, auth, use](int status, const QJsonObject &body) {
                 /* Disconnected while this ran: nothing is written back. */
                 if (load(accountId).isEmpty())
                     return;
                 const QString access = body.value(QStringLiteral("access_token")).toString();
                 if (status != 200 || access.isEmpty()) {
                     /* A refused token is of no use; no answer is not a refusal. */
                     if (status == 400 || status == 401) {
                         QFile::remove(file_of(accountId, QStringLiteral(".auth")));
                         fail(accountId, tr("The sign-in has expired: sign in again."));
                     } else {
                         fail(accountId, reason(status, body));
                     }
                     return;
                 }
                 QJsonObject next = auth;
                 next.insert(QStringLiteral("access"), access);
                 const QString refresh = body.value(QStringLiteral("refresh_token")).toString();
                 if (!refresh.isEmpty())
                     next.insert(QStringLiteral("refresh"), refresh);
                 next.insert(QStringLiteral("expires"), double(QDateTime::currentSecsSinceEpoch() +
                                                               qint64(body.value(QStringLiteral("expires_in")).toDouble(3600))));
                 store(accountId, next);
                 use(next);
             });
}

void AccountLink::disconnectAccount(const QString &accountId)
{
    finish(accountId);
    const QJsonObject auth = load(accountId);
    if (!auth.isEmpty()) {
        const QString service = auth.value(QStringLiteral("provider")).toString();
        const QString access = auth.value(QStringLiteral("access")).toString();
        const Reply ignore = [](int, const QJsonObject &) {};
        if (service == QLatin1String("twitch")) {
            postForm(url(QStringLiteral("id.twitch.tv"), QStringLiteral("/oauth2/revoke")),
                     form({{"client_id", auth.value(QStringLiteral("clientId")).toString()}, {"token", access}}), ignore);
        } else if (service == QLatin1String("youtube")) {
            postForm(url(QStringLiteral("oauth2.googleapis.com"), QStringLiteral("/revoke")), form({{"token", access}}), ignore);
        } else {
            QUrl address = url(QStringLiteral("id.kick.com"), QStringLiteral("/oauth/revoke"));
            address.setQuery(form({{"token", access}, {"token_hint_type", QStringLiteral("access_token")}}));
            postForm(address, {}, ignore);
        }
        QFile::remove(file_of(accountId, QStringLiteral(".auth")));
    }
    m_status.remove(accountId);
    emit statusChanged();
}

void AccountLink::forgetApp(const QString &id)
{
    const QString path = file_of(id, QStringLiteral(".app"));
    if (!path.isEmpty() && QFile::remove(path))
        emit appsChanged();
}

void AccountLink::fetchStream(const QString &accountId)
{
    const QString service = load(accountId).value(QStringLiteral("provider")).toString();
    if (service.isEmpty() || m_status.value(accountId).toMap().value(QStringLiteral("busy")).toBool())
        return;
    setStatus(accountId, {{QStringLiteral("busy"), true}, {QStringLiteral("error"), QString()}});
    if (service == QLatin1String("twitch"))
        twitchStream(accountId);
    else if (service == QLatin1String("youtube"))
        youtubeStream(accountId);
    else
        kickStream(accountId);
}

void AccountLink::twitchStream(const QString &accountId)
{
    const QString userId = load(accountId).value(QStringLiteral("userId")).toString();
    QUrl address = url(QStringLiteral("api.twitch.tv"), QStringLiteral("/helix/streams/key"));
    address.setQuery(form({{"broadcaster_id", userId}}));
    get(accountId, address, [this, accountId](int status, const QJsonObject &body) {
        const QString key = first(body, "data").value(QStringLiteral("stream_key")).toString();
        if (status != 200 || key.isEmpty()) {
            fail(accountId, reason(status, body));
            return;
        }
        setStatus(accountId, {{QStringLiteral("busy"), false}});
        emit streamReady(accountId, {}, key, {});
    });
}

void AccountLink::youtubeStream(const QString &accountId)
{
    const QUrl list = url(QStringLiteral("www.googleapis.com"),
                          QStringLiteral("/youtube/v3/liveStreams?part=snippet,cdn&mine=true&maxResults=50"));
    auto take = [this, accountId](const QJsonObject &stream) {
        const QJsonObject info =
            stream.value(QStringLiteral("cdn")).toObject().value(QStringLiteral("ingestionInfo")).toObject();
        QString server = info.value(QStringLiteral("rtmpsIngestionAddress")).toString();
        if (server.isEmpty())
            server = info.value(QStringLiteral("ingestionAddress")).toString();
        const QString key = info.value(QStringLiteral("streamName")).toString();
        if (key.isEmpty() || !server.startsWith(QLatin1String("rtmp"))) {
            fail(accountId, tr("YouTube gave no stream key."));
            return;
        }
        youtubeBroadcast(accountId, server, key);
    };
    get(accountId, list, [this, accountId, take](int status, const QJsonObject &body) {
        if (status != 200) {
            fail(accountId, reason(status, body));
            return;
        }
        const QJsonArray items = body.value(QStringLiteral("items")).toArray();
        for (const QJsonValue &item : items) {
            const QJsonObject stream = item.toObject();
            if (stream.value(QStringLiteral("cdn")).toObject().value(QStringLiteral("ingestionType")).toString() ==
                QLatin1String("rtmp")) {
                take(stream);
                return;
            }
        }
        /* The channel has no stream key yet: one is made, to be used again. */
        const QJsonObject made{
            {QStringLiteral("snippet"), QJsonObject{{QStringLiteral("title"), QStringLiteral("Flux Broadcaster")}}},
            {QStringLiteral("cdn"), QJsonObject{{QStringLiteral("ingestionType"), QStringLiteral("rtmp")},
                                                {QStringLiteral("frameRate"), QStringLiteral("variable")},
                                                {QStringLiteral("resolution"), QStringLiteral("variable")}}},
            {QStringLiteral("contentDetails"), QJsonObject{{QStringLiteral("isReusable"), true}}}};
        withToken(accountId, [this, accountId, take, made](const QJsonObject &auth) {
            send("POST",
                 url(QStringLiteral("www.googleapis.com"),
                     QStringLiteral("/youtube/v3/liveStreams?part=snippet,cdn,contentDetails")),
                 {{"Authorization", "Bearer " + auth.value(QStringLiteral("access")).toString().toUtf8()}},
                 QJsonDocument(made).toJson(QJsonDocument::Compact), "application/json",
                 [this, accountId, take](int code, const QJsonObject &stream) {
                     if (code == 200)
                         take(stream);
                     else
                         fail(accountId, reason(code, stream));
                 });
        });
    });
}

/* The chat is one broadcast's: the one on air, else the next. None is not
 * an error. */
void AccountLink::youtubeBroadcast(const QString &accountId, const QString &server, const QString &key)
{
    const QUrl list = url(QStringLiteral("www.googleapis.com"),
                          QStringLiteral("/youtube/v3/liveBroadcasts?part=id,status&mine=true&maxResults=50"));
    get(accountId, list, [this, accountId, server, key](int, const QJsonObject &body) {
        QString video;
        const QJsonArray items = body.value(QStringLiteral("items")).toArray();
        for (const char *wanted : {"live", "testing", "ready", "created"}) {
            for (const QJsonValue &item : items) {
                const QJsonObject broadcast = item.toObject();
                if (video.isEmpty() && broadcast.value(QStringLiteral("status"))
                                               .toObject()
                                               .value(QStringLiteral("lifeCycleStatus"))
                                               .toString() == QLatin1String(wanted))
                    video = broadcast.value(QStringLiteral("id")).toString();
            }
        }
        setStatus(accountId, {{QStringLiteral("busy"), false}});
        emit streamReady(accountId, server, key, video);
    });
}

void AccountLink::kickStream(const QString &accountId)
{
    get(accountId, url(QStringLiteral("api.kick.com"), QStringLiteral("/public/v1/channels")),
        [this, accountId](int status, const QJsonObject &body) {
            const QJsonObject stream = first(body, "data").value(QStringLiteral("stream")).toObject();
            const QString key = stream.value(QStringLiteral("key")).toString();
            const QString server = stream.value(QStringLiteral("url")).toString();
            if (status != 200 || key.isEmpty() || !server.startsWith(QLatin1String("rtmp"))) {
                fail(accountId, status == 200 ? tr("Kick gave no stream key: check the application’s permissions.")
                                              : reason(status, body));
                return;
            }
            setStatus(accountId, {{QStringLiteral("busy"), false}});
            emit streamReady(accountId, server, key, {});
        });
}
