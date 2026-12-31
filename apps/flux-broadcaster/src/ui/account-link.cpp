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

/* Meta (Facebook, Instagram): the Graph API's version these calls are written
 * for, and the only address it gives a desktop program's token to. */
const QString kGraph = QStringLiteral("/v27.0");
const QString kMetaRedirectHost = QStringLiteral("www.facebook.com");
const QString kMetaRedirectPath = QStringLiteral("/connect/login_success.html");
constexpr int kPollSeconds = 10;

bool is_meta(const QString &provider)
{
    return provider == QLatin1String("facebook") || provider == QLatin1String("instagram");
}

/* Facebook and Instagram are one application. */
QString app_name(const QString &provider) { return is_meta(provider) ? QStringLiteral("meta") : provider; }

QStringList meta_scopes(const QString &provider)
{
    if (provider == QLatin1String("instagram"))
        return {QStringLiteral("pages_show_list"), QStringLiteral("pages_read_engagement"),
                QStringLiteral("instagram_basic"), QStringLiteral("instagram_content_publish"),
                QStringLiteral("business_management")};
    return {QStringLiteral("pages_show_list"), QStringLiteral("pages_read_engagement"),
            QStringLiteral("pages_manage_posts"), QStringLiteral("pages_read_user_content"),
            QStringLiteral("business_management")};
}

/* Without the others there are only no comments, or no Page of a portfolio. */
bool optional_scope(const QString &scope)
{
    return scope == QLatin1String("pages_read_user_content") || scope == QLatin1String("business_management");
}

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

int meta_code(const QJsonObject &body)
{
    return body.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt();
}

bool too_many(const QJsonObject &body)
{
    const int code = meta_code(body);
    return code == 4 || code == 17 || code == 32 || code == 613 || (code >= 80000 && code < 80100);
}

/* Meta's errors that the user can do something about, in the user's language. */
QString meta_reason(int status, const QJsonObject &body)
{
    const QJsonObject error = body.value(QStringLiteral("error")).toObject();
    const int code = meta_code(body);
    const int subcode = error.value(QStringLiteral("error_subcode")).toInt();
    const QString message = error.value(QStringLiteral("message")).toString();
    if (code == 190)
        return AccountLink::tr("The sign-in has expired: sign in again.");
    if (subcode == 1363120)
        return AccountLink::tr("Facebook lets an account go live 60 days after it was made.");
    if (subcode == 1363144)
        return AccountLink::tr("Facebook lets a Page go live from 100 followers on.");
    if (code == 10 && message.contains(QLatin1String("eligib")))
        return AccountLink::tr("Instagram does not let this account go live yet: see Account Status in the Instagram app.");
    if (code == 10 || (code >= 200 && code < 300))
        return AccountLink::tr("The application or the account has not the permission for this: %1").arg(message.left(200));
    if (too_many(body))
        return AccountLink::tr("Too many requests: the service asks to wait.");
    const QString user = error.value(QStringLiteral("error_user_msg")).toString();
    return user.isEmpty() ? reason(status, body) : user.left(300);
}

/* The Page's own token when Meta gives it: one from a long sign-in does not
 * expire with it. */
QJsonObject meta_target(const QJsonObject &auth)
{
    const QString chosen = auth.value(QStringLiteral("target")).toString();
    const QJsonArray targets = auth.value(QStringLiteral("targets")).toArray();
    for (const QJsonValue &value : targets)
        if (!chosen.isEmpty() && value.toObject().value(QStringLiteral("id")).toString() == chosen)
            return value.toObject();
    return {};
}

/* What the interface sees of it: no tokens. */
QVariantMap meta_status(const QJsonObject &auth)
{
    QVariantList targets;
    bool pages = true;
    for (const QJsonValue &value : auth.value(QStringLiteral("targets")).toArray()) {
        const QJsonObject target = value.toObject();
        targets.append(QVariantMap{{QStringLiteral("id"), target.value(QStringLiteral("id")).toString()},
                                   {QStringLiteral("name"), target.value(QStringLiteral("name")).toString()}});
        pages = pages && !target.value(QStringLiteral("token")).toString().isEmpty();
    }
    const bool lasts = pages && auth.value(QStringLiteral("long")).toBool();
    return {{QStringLiteral("targets"), targets},
            {QStringLiteral("target"), auth.value(QStringLiteral("target")).toString()},
            {QStringLiteral("until"), lasts ? 0.0 : auth.value(QStringLiteral("expires")).toDouble()}};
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
        if (is_meta(auth.value(QStringLiteral("provider")).toString())) {
            QVariantMap entry = m_status.value(id).toMap();
            entry.insert(meta_status(auth));
            m_status.insert(id, entry);
            const QString broadcast = auth.value(QStringLiteral("broadcast")).toString();
            if (!broadcast.isEmpty())
                m_broadcasts.insert(id, QVariantMap{{QStringLiteral("id"), broadcast},
                                                    {QStringLiteral("state"), QStringLiteral("waiting")},
                                                    {QStringLiteral("viewers"), -1}});
        }
    }
}

QVariantMap AccountLink::apps() const
{
    QVariantMap apps;
    const QStringList files = QDir(accounts_dir()).entryList({QStringLiteral("*.app")}, QDir::Files);
    for (const QString &file : files) {
        const QString name = file.chopped(4);
        if (name == QLatin1String("meta")) {
            apps.insert(QStringLiteral("facebook"), true);
            apps.insert(QStringLiteral("instagram"), true);
        } else {
            apps.insert(name, true);
        }
    }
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
    if (is_meta(id)) {
        /* Its redirect address is Meta's own, which the application's settings
         * neither need nor take ("This can't be a Facebook URL"). */
        QVariantMap meta = make(false, "https://developers.facebook.com/apps/", {});
        meta.insert(QStringLiteral("window"), true);
        meta.insert(QStringLiteral("broadcasts"), true);
        return meta;
    }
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
    const QString appFile = file_of(app_name(id), QStringLiteral(".app"));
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
    if (is_meta(id))
        startWindow(accountId);
    else if (id == QLatin1String("twitch"))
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
    dropBroadcast(accountId);
    if (!auth.isEmpty()) {
        const QString service = auth.value(QStringLiteral("provider")).toString();
        const QString access = auth.value(QStringLiteral("access")).toString();
        const Reply ignore = [](int, const QJsonObject &) {};
        if (is_meta(service)) {
            /* It takes the application's access away from the whole Facebook
             * user: not while another account here signs in with the same. */
            bool shared = false;
            const QStringList files = QDir(accounts_dir()).entryList({QStringLiteral("*.auth")}, QDir::Files);
            for (const QString &file : files) {
                const QJsonObject other = load(file.chopped(5));
                shared = shared || (file.chopped(5) != accountId &&
                                    is_meta(other.value(QStringLiteral("provider")).toString()) &&
                                    other.value(QStringLiteral("clientId")) == auth.value(QStringLiteral("clientId")) &&
                                    other.value(QStringLiteral("userId")) == auth.value(QStringLiteral("userId")));
            }
            if (!shared)
                send("DELETE", url(QStringLiteral("graph.facebook.com"), kGraph + QStringLiteral("/me/permissions")),
                     {{"Authorization", "Bearer " + access.toUtf8()}}, {}, {}, ignore);
        } else if (service == QLatin1String("twitch")) {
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
    const QString path = file_of(app_name(id), QStringLiteral(".app"));
    if (!path.isEmpty() && QFile::remove(path))
        emit appsChanged();
}

void AccountLink::fetchStream(const QString &accountId, const QString &title)
{
    const QString service = load(accountId).value(QStringLiteral("provider")).toString();
    if (service.isEmpty() || m_status.value(accountId).toMap().value(QStringLiteral("busy")).toBool())
        return;
    setStatus(accountId, {{QStringLiteral("busy"), true}, {QStringLiteral("error"), QString()}});
    if (is_meta(service))
        metaStream(accountId, title.trimmed());
    else if (service == QLatin1String("twitch"))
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

/* ---- Meta: Facebook Pages and Instagram ---- */

void AccountLink::startWindow(const QString &accountId)
{
    Pending &pending = m_pending[accountId];
    const int serial = pending.serial;
    const bool instagram = pending.provider == QLatin1String("instagram");
    pending.state = random_text();
    /* A secret typed or given for another service's kind of sign-in is not kept. */
    pending.clientSecret.clear();
    const QUrl redirect = url(kMetaRedirectHost, kMetaRedirectPath);
    pending.redirect = redirect.toString();
    QUrlQuery query = form({{"client_id", pending.clientId},
                            {"redirect_uri", pending.redirect},
                            {"response_type", QStringLiteral("token")},
                            {"display", instagram ? QStringLiteral("page") : QStringLiteral("popup")},
                            {"scope", meta_scopes(pending.provider).join(QLatin1Char(','))},
                            {"state", pending.state},
                            /* Asks again for what was refused before. */
                            {"auth_type", QStringLiteral("rerequest")}});
    if (instagram) /* also links the Instagram account to a Page, if it is not */
        query.addQueryItem(QStringLiteral("extras"),
                           QString::fromLatin1(QUrl::toPercentEncoding(
                               QStringLiteral("{\"setup\":{\"channel\":\"IG_API_ONBOARDING\"}}"))));
    QUrl page = url(kMetaRedirectHost, kGraph + QStringLiteral("/dialog/oauth"));
    page.setQuery(query);
    setStatus(accountId, {{QStringLiteral("stopAt"), pending.redirect},
                          {QStringLiteral("url"), page.toString(QUrl::FullyEncoded)}});
    QTimer::singleShot(kSignInSeconds * 1000, this, [this, accountId, serial] {
        if (current(accountId, serial))
            fail(accountId, tr("The sign-in was not finished in time."));
    });
}

void AccountLink::windowAnswer(const QString &accountId, const QString &address)
{
    const auto it = m_pending.constFind(accountId);
    if (it == m_pending.constEnd() || !is_meta(it->provider))
        return;
    /* A token is in the fragment, a refusal in the query. */
    const QUrl answer(address);
    const QUrlQuery query(answer.query(QUrl::FullyEncoded));
    const QUrlQuery fragment(answer.fragment(QUrl::FullyEncoded));
    const auto value = [&](const char *name) {
        const QString key = QString::fromLatin1(name);
        QString text = fragment.queryItemValue(key, QUrl::FullyDecoded);
        if (text.isEmpty())
            text = query.queryItemValue(key, QUrl::FullyDecoded);
        return text;
    };
    const QString access = value("access_token");
    if (access.isEmpty()) {
        QString said = value("error_message");
        if (said.isEmpty() && value("error_reason") != QLatin1String("user_denied"))
            said = value("error_description").replace(QLatin1Char('+'), QLatin1Char(' '));
        fail(accountId, said.isEmpty() ? tr("The sign-in was refused.") : said.left(300));
        return;
    }
    if (value("state") != it->state) {
        fail(accountId, tr("The sign-in did not succeed. Try again."));
        return;
    }
    setStatus(accountId, {{QStringLiteral("url"), QString()}, {QStringLiteral("stopAt"), QString()}});
    /* The long one (about 60 days) comes with some sign-ins; else it is a
     * matter of an hour or two. */
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const QString lasting = value("long_lived_token");
    if (!lasting.isEmpty())
        metaSignedIn(accountId, lasting, now + 60 * 86400);
    else
        metaSignedIn(accountId, access, now + std::max<qint64>(value("expires_in").toLongLong(), 0));
}

/* Nothing is kept until all of it is known. */
void AccountLink::metaSignedIn(const QString &accountId, const QString &access, qint64 expires)
{
    const Pending &pending = m_pending[accountId];
    const int serial = pending.serial;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const bool lasting = expires > now + 30 * 86400;
    const QJsonObject auth{{QStringLiteral("provider"), pending.provider},
                           {QStringLiteral("clientId"), pending.clientId},
                           {QStringLiteral("access"), access},
                           {QStringLiteral("long"), lasting},
                           {QStringLiteral("expires"), double(expires > now ? expires : now + 3600)}};
    QUrl address = url(QStringLiteral("graph.facebook.com"), kGraph + QStringLiteral("/me"));
    address.setQuery(form({{"fields", QStringLiteral("id,name,permissions")}}));
    send("GET", address, {{"Authorization", "Bearer " + access.toUtf8()}}, {}, {},
         [this, accountId, serial, auth](int status, const QJsonObject &body) {
             if (!current(accountId, serial))
                 return;
             const QString userId = body.value(QStringLiteral("id")).toString();
             if (status != 200 || userId.isEmpty()) {
                 fail(accountId, meta_reason(status, body));
                 return;
             }
             QStringList granted;
             const QJsonArray permissions = body.value(QStringLiteral("permissions")).toObject()
                                                .value(QStringLiteral("data")).toArray();
             for (const QJsonValue &value : permissions)
                 if (value.toObject().value(QStringLiteral("status")).toString() == QLatin1String("granted"))
                     granted.append(value.toObject().value(QStringLiteral("permission")).toString());
             QStringList missing;
             for (const QString &scope : meta_scopes(auth.value(QStringLiteral("provider")).toString()))
                 if (!granted.contains(scope) && !optional_scope(scope))
                     missing.append(scope);
             if (!missing.isEmpty()) {
                 fail(accountId, tr("These permissions were not given: %1. Connect again and allow them.")
                                     .arg(missing.join(QStringLiteral(", "))));
                 return;
             }
             QJsonObject next = auth;
             next.insert(QStringLiteral("userId"), userId);
             next.insert(QStringLiteral("login"), userId);
             next.insert(QStringLiteral("name"), body.value(QStringLiteral("name")).toString());
             metaTargets(accountId, next, {}, {});
         });
}

void AccountLink::metaTargets(const QString &accountId, const QJsonObject &auth, const QJsonArray &found,
                              const QString &after)
{
    const int serial = m_pending.value(accountId).serial;
    const bool instagram = auth.value(QStringLiteral("provider")).toString() == QLatin1String("instagram");
    QUrl address = url(QStringLiteral("graph.facebook.com"), kGraph + QStringLiteral("/me/accounts"));
    address.setQuery(form({{"fields", instagram ? QStringLiteral("id,name,access_token,instagram_business_account{id,username}")
                                                : QStringLiteral("id,name,access_token,tasks")},
                           {"limit", QStringLiteral("100")},
                           {"after", after}}));
    send("GET", address, {{"Authorization", "Bearer " + auth.value(QStringLiteral("access")).toString().toUtf8()}}, {}, {},
         [this, accountId, serial, auth, found, instagram](int status, const QJsonObject &body) {
             if (!current(accountId, serial))
                 return;
             if (status != 200) {
                 fail(accountId, meta_reason(status, body));
                 return;
             }
             QJsonArray targets = found;
             for (const QJsonValue &value : body.value(QStringLiteral("data")).toArray()) {
                 const QJsonObject page = value.toObject();
                 const QString token = page.value(QStringLiteral("access_token")).toString();
                 QString id = page.value(QStringLiteral("id")).toString();
                 QString name = page.value(QStringLiteral("name")).toString();
                 if (instagram) {
                     const QJsonObject account = page.value(QStringLiteral("instagram_business_account")).toObject();
                     id = account.value(QStringLiteral("id")).toString();
                     const QString user = account.value(QStringLiteral("username")).toString();
                     if (!user.isEmpty())
                         name = QLatin1Char('@') + user;
                 } else {
                     /* Only Pages where this user may publish. */
                     const QJsonValue tasks = page.value(QStringLiteral("tasks"));
                     if (token.isEmpty() ||
                         (tasks.isArray() && !tasks.toArray().contains(QStringLiteral("CREATE_CONTENT"))))
                         continue;
                 }
                 if (!id.isEmpty())
                     targets.append(QJsonObject{{QStringLiteral("id"), id},
                                                {QStringLiteral("name"), name},
                                                {QStringLiteral("token"), token}});
             }
             const QJsonObject paging = body.value(QStringLiteral("paging")).toObject();
             const QString next = paging.value(QStringLiteral("cursors")).toObject()
                                      .value(QStringLiteral("after")).toString();
             if (paging.contains(QStringLiteral("next")) && !next.isEmpty() && targets.size() < 1000)
                 metaTargets(accountId, auth, targets, next);
             else
                 metaDone(accountId, auth, targets);
         });
}

void AccountLink::metaDone(const QString &accountId, QJsonObject auth, const QJsonArray &targets)
{
    const QString service = auth.value(QStringLiteral("provider")).toString();
    if (targets.isEmpty()) {
        fail(accountId, service == QLatin1String("instagram")
                            ? tr("No Instagram professional account (business or creator) linked to a Facebook Page was found.")
                            : tr("No Facebook Page where you may publish was found."));
        return;
    }
    auth.insert(QStringLiteral("targets"), targets);
    if (!store(accountId, auth)) {
        fail(accountId, tr("Could not keep the sign-in on this computer."));
        return;
    }
    write_sealed(file_of(app_name(service), QStringLiteral(".app")),
                 {{QStringLiteral("clientId"), auth.value(QStringLiteral("clientId")).toString()}});
    emit appsChanged();
    finish(accountId);
    QVariantMap status = meta_status(auth);
    status.insert({{QStringLiteral("state"), QStringLiteral("connected")},
                   {QStringLiteral("name"), auth.value(QStringLiteral("name")).toString()},
                   {QStringLiteral("login"), auth.value(QStringLiteral("login")).toString()},
                   {QStringLiteral("error"), QString()},
                   {QStringLiteral("busy"), false}});
    setStatus(accountId, status);
    /* Several: the user picks. */
    if (targets.size() == 1)
        chooseTarget(accountId, targets.first().toObject().value(QStringLiteral("id")).toString());
}

void AccountLink::chooseTarget(const QString &accountId, const QString &target)
{
    QJsonObject auth = load(accountId);
    if (!is_meta(auth.value(QStringLiteral("provider")).toString()) ||
        auth.value(QStringLiteral("target")).toString() == target)
        return;
    auth.insert(QStringLiteral("target"), target);
    const QString name = meta_target(auth).value(QStringLiteral("name")).toString();
    if (name.isEmpty())
        return;
    /* The broadcast made for the one before is not this one's. */
    auth.remove(QStringLiteral("broadcast"));
    store(accountId, auth);
    dropBroadcast(accountId);
    setStatus(accountId, {{QStringLiteral("target"), target}, {QStringLiteral("error"), QString()}});
    emit connected(accountId, target, name);
}

/* A call for the chosen Page or account. A sign-in that Meta says has ended is
 * forgotten. */
void AccountLink::metaCall(const QString &accountId, const QByteArray &verb, const QString &path, const QUrlQuery &fields,
                           const std::function<void(bool, const QJsonObject &, const QString &)> &reply)
{
    const QJsonObject auth = load(accountId);
    QString token = meta_target(auth).value(QStringLiteral("token")).toString();
    if (token.isEmpty())
        token = auth.value(QStringLiteral("access")).toString();
    QUrl address = url(QStringLiteral("graph.facebook.com"), kGraph + path);
    const bool post = verb == "POST";
    if (!post)
        address.setQuery(fields);
    send(verb, address, {{"Authorization", "Bearer " + token.toUtf8()}},
         post ? fields.toString(QUrl::FullyEncoded).toLatin1() : QByteArray(),
         post ? QByteArray("application/x-www-form-urlencoded") : QByteArray(),
         [this, accountId, token, reply](int status, const QJsonObject &body) {
             /* Disconnected or signed in anew while this ran. */
             const QJsonObject now = load(accountId);
             if (now.isEmpty())
                 return;
             const bool ok = status >= 200 && status < 300 && !body.contains(QStringLiteral("error"));
             if (!ok && meta_code(body) == 190 &&
                 (meta_target(now).value(QStringLiteral("token")).toString() == token ||
                  now.value(QStringLiteral("access")).toString() == token)) {
                 QFile::remove(file_of(accountId, QStringLiteral(".auth")));
                 dropBroadcast(accountId);
                 fail(accountId, meta_reason(status, body));
                 return;
             }
             reply(ok, body, ok ? QString() : meta_reason(status, body));
         });
}

/* Every broadcast has a key of its own. One made before that has not ended is
 * used again: it may be the one on air. */
void AccountLink::metaStream(const QString &accountId, const QString &title)
{
    const QJsonObject auth = load(accountId);
    if (meta_target(auth).isEmpty()) {
        fail(accountId, tr("Choose where to broadcast first."));
        return;
    }
    const QString broadcast = auth.value(QStringLiteral("broadcast")).toString();
    if (broadcast.isEmpty()) {
        metaCreate(accountId, title);
        return;
    }
    const bool instagram = auth.value(QStringLiteral("provider")).toString() == QLatin1String("instagram");
    metaCall(accountId, "GET", QLatin1Char('/') + broadcast,
             form({{"fields", instagram ? QStringLiteral("id,live_status,ingest_url,ingest_key")
                                        : QStringLiteral("id,status,secure_stream_url")}}),
             [this, accountId, title, instagram](bool ok, const QJsonObject &body, const QString &) {
                 const QString state = body.value(instagram ? QStringLiteral("live_status") : QStringLiteral("status")).toString();
                 static const QStringList open{QStringLiteral("PREVIEW"), QStringLiteral("STARTED"), QStringLiteral("INTERRUPTED"),
                                               QStringLiteral("LIVE"), QStringLiteral("LIVE_NOW"), QStringLiteral("UNPUBLISHED")};
                 if (!ok || !open.contains(state) || !takeBroadcast(accountId, body))
                     metaCreate(accountId, title);
             });
}

void AccountLink::metaCreate(const QString &accountId, const QString &title)
{
    const QJsonObject auth = load(accountId);
    const QString target = meta_target(auth).value(QStringLiteral("id")).toString();
    const bool instagram = auth.value(QStringLiteral("provider")).toString() == QLatin1String("instagram");
    /* A Facebook broadcast is published by its first picture; an Instagram
     * one when it is told to start. */
    metaCall(accountId, "POST", QLatin1Char('/') + target + (instagram ? QStringLiteral("/live_media") : QStringLiteral("/live_videos")),
             instagram ? form({{"title", title}}) : form({{"status", QStringLiteral("LIVE_NOW")}, {"title", title}}),
             [this, accountId](bool ok, const QJsonObject &body, const QString &error) {
                 if (!ok)
                     fail(accountId, error);
                 else if (!takeBroadcast(accountId, body))
                     fail(accountId, tr("The service gave no stream key."));
             });
}

bool AccountLink::takeBroadcast(const QString &accountId, const QJsonObject &body)
{
    QString server = body.value(QStringLiteral("ingest_url")).toString();
    QString key = body.value(QStringLiteral("ingest_key")).toString();
    if (server.isEmpty()) {
        /* Facebook's is one address; the key is what follows /rtmp/. */
        const QString address = body.value(QStringLiteral("secure_stream_url")).toString();
        const qsizetype cut = address.indexOf(QLatin1String("/rtmp/"));
        if (cut > 0) {
            server = address.left(cut + 6);
            key = address.mid(cut + 6);
        }
    }
    const QString id = body.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || key.isEmpty() || !server.startsWith(QLatin1String("rtmps://")))
        return false;
    QJsonObject auth = load(accountId);
    if (auth.value(QStringLiteral("broadcast")).toString() != id) {
        auth.insert(QStringLiteral("broadcast"), id);
        store(accountId, auth);
        dropBroadcast(accountId);
        setBroadcast(accountId, {{QStringLiteral("id"), id},
                                 {QStringLiteral("state"), QStringLiteral("waiting")},
                                 {QStringLiteral("viewers"), -1}});
    }
    setStatus(accountId, {{QStringLiteral("busy"), false}});
    emit streamReady(accountId, server, key, {});
    pollBroadcast(accountId);
    return true;
}

void AccountLink::dropBroadcast(const QString &accountId)
{
    /* A question on its way about it gets no answer (metaCall). */
    const auto watch = m_watches.find(accountId);
    if (watch != m_watches.end())
        watch->asking = false;
    if (m_broadcasts.remove(accountId))
        emit broadcastsChanged();
}

void AccountLink::setBroadcast(const QString &accountId, const QVariantMap &values)
{
    QVariantMap entry = m_broadcasts.value(accountId).toMap();
    entry.insert(values);
    if (entry == m_broadcasts.value(accountId).toMap())
        return;
    m_broadcasts.insert(accountId, entry);
    emit broadcastsChanged();
}

void AccountLink::watchBroadcast(const QString &accountId, bool watch)
{
    Watch &entry = m_watches[accountId];
    entry.docks = std::max(0, entry.docks + (watch ? 1 : -1));
    if (entry.docks == 0) {
        if (entry.timer)
            entry.timer->stop();
        return;
    }
    if (!entry.timer) {
        entry.timer = new QTimer(this);
        entry.timer->setSingleShot(true);
        connect(entry.timer, &QTimer::timeout, this, [this, accountId] { pollBroadcast(accountId); });
    }
    pollBroadcast(accountId);
}

/* State and comments in one request, so as to stay well under the limits. */
void AccountLink::pollBroadcast(const QString &accountId)
{
    const auto it = m_watches.find(accountId);
    const QVariantMap shown = m_broadcasts.value(accountId).toMap();
    const QString id = shown.value(QStringLiteral("id")).toString();
    if (it == m_watches.end() || it->docks == 0 || it->asking || id.isEmpty() ||
        shown.value(QStringLiteral("state")).toString() == QLatin1String("ended"))
        return;
    it->asking = true;
    it->timer->stop();
    const bool instagram =
        m_status.value(accountId).toMap().value(QStringLiteral("provider")).toString() == QLatin1String("instagram");
    const QString fields = instagram
        ? QStringLiteral("live_status,current_live_viewer_count,live_url,ingest_is_ready_to_start,"
                         "comments.limit(50){id,text,username,timestamp}")
        : QStringLiteral("status,comments.order(reverse_chronological).limit(50){id,from{name},message,created_time}");
    metaCall(accountId, "GET", QLatin1Char('/') + id, form({{"fields", fields}}),
             [this, accountId, id, instagram](bool ok, const QJsonObject &body, const QString &error) {
                 Watch &watch = m_watches[accountId];
                 watch.asking = false;
                 watch.wait = too_many(body) ? std::min(600, std::max(60, watch.wait * 2)) : 0;
                 if (watch.docks > 0 && watch.timer)
                     watch.timer->start((kPollSeconds + watch.wait) * 1000);
                 if (m_broadcasts.value(accountId).toMap().value(QStringLiteral("id")).toString() != id)
                     return;
                 if (!ok) {
                     setBroadcast(accountId, {{QStringLiteral("error"), error}});
                     return;
                 }
                 const QString said = body.value(instagram ? QStringLiteral("live_status") : QStringLiteral("status")).toString();
                 QString state = QStringLiteral("waiting");
                 if (said == QLatin1String("STARTED") || said == QLatin1String("LIVE"))
                     state = QStringLiteral("live");
                 else if (said == QLatin1String("INTERRUPTED"))
                     state = QStringLiteral("interrupted");
                 else if (said == QLatin1String("STOPPED") || said == QLatin1String("EXPIRED") || said == QLatin1String("VOD") ||
                          said == QLatin1String("LIVE_STOPPED") || said == QLatin1String("PROCESSING"))
                     state = QStringLiteral("ended");
                 else if (body.value(QStringLiteral("ingest_is_ready_to_start")).toBool())
                     state = QStringLiteral("ready");
                 QVariantList comments;
                 for (const QJsonValue &value : body.value(QStringLiteral("comments")).toObject().value(QStringLiteral("data")).toArray()) {
                     const QJsonObject comment = value.toObject();
                     const QString when = comment.value(instagram ? QStringLiteral("timestamp") : QStringLiteral("created_time")).toString();
                     /* "+0000", which Qt's ISO dates do not read */
                     const QDateTime time = QDateTime::fromString(QString(when).replace(QLatin1String("+0000"), QLatin1String("Z")), Qt::ISODate);
                     comments.append(QVariantMap{
                         {QStringLiteral("id"), comment.value(QStringLiteral("id")).toString()},
                         {QStringLiteral("name"), instagram ? comment.value(QStringLiteral("username")).toString()
                                                            : comment.value(QStringLiteral("from")).toObject().value(QStringLiteral("name")).toString()},
                         {QStringLiteral("text"), comment.value(instagram ? QStringLiteral("text") : QStringLiteral("message")).toString()},
                         {QStringLiteral("time"), time.isValid() ? double(time.toMSecsSinceEpoch()) : 0.0}});
                 }
                 std::stable_sort(comments.begin(), comments.end(), [](const QVariant &a, const QVariant &b) {
                     return a.toMap().value(QStringLiteral("time")).toDouble() > b.toMap().value(QStringLiteral("time")).toDouble();
                 });
                 /* An address for the web browser: only of the network's own. */
                 const QUrl page(body.value(QStringLiteral("live_url")).toString());
                 const bool safe = page.scheme() == QLatin1String("https") && page.host().endsWith(QLatin1String("instagram.com"));
                 setBroadcast(accountId, {{QStringLiteral("state"), state},
                                          {QStringLiteral("viewers"), body.value(QStringLiteral("current_live_viewer_count")).toInt(-1)},
                                          {QStringLiteral("url"), safe ? page.toString() : QString()},
                                          {QStringLiteral("comments"), comments},
                                          {QStringLiteral("error"), QString()}});
             });
}

void AccountLink::broadcastAction(const QString &accountId, const QUrlQuery &fields, const QString &state)
{
    const QVariantMap shown = m_broadcasts.value(accountId).toMap();
    const QString id = shown.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || shown.value(QStringLiteral("busy")).toBool())
        return;
    setBroadcast(accountId, {{QStringLiteral("busy"), true}, {QStringLiteral("error"), QString()}});
    metaCall(accountId, "POST", QLatin1Char('/') + id, fields,
             [this, accountId, id, state](bool ok, const QJsonObject &, const QString &error) {
                 if (m_broadcasts.value(accountId).toMap().value(QStringLiteral("id")).toString() != id)
                     return;
                 setBroadcast(accountId, {{QStringLiteral("busy"), false}, {QStringLiteral("error"), error}});
                 if (!ok)
                     return;
                 setBroadcast(accountId, {{QStringLiteral("state"), state}});
                 if (state == QLatin1String("ended")) {
                     QJsonObject auth = load(accountId);
                     auth.remove(QStringLiteral("broadcast"));
                     store(accountId, auth);
                 }
             });
}

void AccountLink::startBroadcast(const QString &accountId)
{
    broadcastAction(accountId, form({{"status", QStringLiteral("started")}}), QStringLiteral("live"));
}

void AccountLink::endBroadcast(const QString &accountId)
{
    const bool instagram =
        m_status.value(accountId).toMap().value(QStringLiteral("provider")).toString() == QLatin1String("instagram");
    broadcastAction(accountId, instagram ? form({{"status", QStringLiteral("ended")}}) : form({{"end_live_video", QStringLiteral("true")}}),
                    QStringLiteral("ended"));
}
