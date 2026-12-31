#include "remote-server.h"

#include "remote/websocket-server.h"
#include "engine/plugins/plugin-manager.h"
#include "ui/app-settings.h"
#include "ui/engine-controller.h"
#include "ui/output-controller.h"
#include "ui/workspace.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QStorageInfo>
#include <QUuid>
#include <QtQml/qqmlengine.h>

#include <algorithm>
#include <cmath>

#include <windows.h>
#include <psapi.h>

namespace {

RemoteServer *g_remote = nullptr;

constexpr int kRpcVersion = 1;
constexpr const char *kProtocolVersion = "5.5.0"; /* the obs-websocket protocol it follows */

/* Op codes. */
enum Op { Hello = 0, Identify = 1, Identified = 2, Reidentify = 3, Event = 5, Request = 6, RequestResponse = 7,
          RequestBatch = 8, RequestBatchResponse = 9 };

/* Event subscriptions. */
enum Intent : quint32 {
    General = 1u << 0, Config = 1u << 1, Scenes = 1u << 2, Inputs = 1u << 3, Transitions = 1u << 4,
    Filters = 1u << 5, Outputs = 1u << 6, SceneItems = 1u << 7, MediaInputs = 1u << 8, Vendors = 1u << 9,
    Ui = 1u << 10, AllLowVolume = (1u << 11) - 1, InputVolumeMeters = 1u << 16,
};

/* Request status codes. */
enum Code {
    Success = 100, UnknownRequestType = 204, GenericError = 205, UnsupportedBatchType = 206,
    MissingRequestField = 300, InvalidRequestField = 400, InvalidRequestFieldType = 401,
    RequestFieldOutOfRange = 402, RequestFieldEmpty = 403, OutputRunning = 500, OutputNotRunning = 501,
    OutputDisabled = 504, StudioModeNotActive = 506, ResourceNotFound = 600, ResourceAlreadyExists = 601,
    InvalidResourceState = 604, ResourceCreationFailed = 700, RequestProcessingFailed = 702,
};

/* Close codes. */
enum Close { MessageDecodeError = 4002, MissingDataField = 4003, InvalidDataFieldType = 4004,
             InvalidDataFieldValue = 4005, UnknownOpCode = 4006, NotIdentified = 4007, AlreadyIdentified = 4008,
             AuthenticationFailed = 4009, UnsupportedRpcVersion = 4010 };

QString uuid_for(const QString &what, const QString &id)
{
    static const QUuid ns(QStringLiteral("{6f1d2b8e-4a53-4c2a-9d7e-3b8f6c1a0e57}"));
    return QUuid::createUuidV5(ns, what + QLatin1Char(':') + id).toString(QUuid::WithoutBraces);
}
QString scene_uuid(const QVariantMap &scene) { return uuid_for(QStringLiteral("scene"), scene.value(QStringLiteral("id")).toString()); }
QString input_uuid(int source) { return uuid_for(QStringLiteral("source"), QString::number(source)); }

double db_to_mul(double db) { return db <= -100 ? 0.0 : std::pow(10.0, db / 20.0); }
double mul_to_db(double mul) { return mul <= 0 ? -100.0 : std::max(-100.0, 20.0 * std::log10(mul)); }

QString timecode(double seconds)
{
    const qint64 ms = qint64(std::max(0.0, seconds) * 1000.0 + 0.5);
    return QStringLiteral("%1:%2:%3.%4")
        .arg(ms / 3600000, 2, 10, QLatin1Char('0'))
        .arg((ms / 60000) % 60, 2, 10, QLatin1Char('0'))
        .arg((ms / 1000) % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

QString random_base64(int bytes)
{
    QByteArray data(bytes, Qt::Uninitialized);
    QRandomGenerator::system()->generate(data.begin(), data.end());
    return QString::fromLatin1(data.toBase64());
}

QByteArray sha256_base64(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toBase64();
}

RemoteServer::Result fail_result(int code, const QString &comment)
{
    RemoteServer::Result r;
    r.code = code;
    r.comment = comment;
    return r;
}

/* A transition's kind by its obs-websocket name. */
QString obs_transition_kind(const QString &kind)
{
    if (kind == QLatin1String("fade_color"))
        return QStringLiteral("fade_to_color_transition");
    if (kind == QLatin1String("luma_wipe"))
        return QStringLiteral("wipe_transition");
    if (kind == QLatin1String("stinger"))
        return QStringLiteral("obs_stinger_transition");
    return kind + QStringLiteral("_transition");
}

} // namespace

QString RemoteServer::currentTransition() const
{
    if (const EngineController *engine = EngineController::instance())
        for (const QVariant &entry : engine->transitions()) {
            const QVariantMap transition = entry.toMap();
            if (transition.value(QStringLiteral("id")).toInt() == engine->currentTransition())
                return transition.value(QStringLiteral("name")).toString();
        }
    return {};
}

/* ---- lifetime and settings ---- */

RemoteServer *RemoteServer::instance()
{
    if (!g_remote)
        g_remote = new RemoteServer;
    return g_remote;
}

RemoteServer *RemoteServer::create(QQmlEngine *, QJSEngine *)
{
    RemoteServer *server = instance();
    QJSEngine::setObjectOwnership(server, QJSEngine::CppOwnership);
    return server;
}

RemoteServer::RemoteServer(QObject *parent) : QObject(parent)
{
    const QStringList env = qEnvironmentVariable("FLUX_BROADCASTER_REMOTE").split(QLatin1Char(';'));
    if (!env.first().isEmpty()) {
        m_override = true;
        m_overridePort = env.first().toInt();
        m_overridePassword = env.size() > 1 ? env[1] : QString();
    }
    m_diffTimer.setSingleShot(true);
    m_diffTimer.setInterval(0);
    connect(&m_diffTimer, &QTimer::timeout, this, &RemoteServer::diff);
}

void RemoteServer::start()
{
    if (m_started)
        return;
    m_started = true;
    connect(AppSettings::instance(), &AppSettings::changed, this, &RemoteServer::applySettings);
    if (EngineController *engine = EngineController::instance()) {
        for (auto signal : {&EngineController::scenesChanged, &EngineController::layersChanged,
                            &EngineController::selectionChanged, &EngineController::studioModeChanged,
                            &EngineController::transitionChanged, &EngineController::transitionsChanged,
                            &EngineController::camerasChanged})
            connect(engine, signal, this, &RemoteServer::scheduleDiff);
    }
    /* Plugins' VendorEvents, from any thread. */
    flux::broadcaster::engine::PluginManager::instance().setVendorEventSink(
        [this](const std::string &vendor, const std::string &type, const std::string &json) {
            const QJsonObject data = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
            const QString v = QString::fromStdString(vendor), t = QString::fromStdString(type);
            QMetaObject::invokeMethod(this, [this, v, t, data] {
                emitEvent(QStringLiteral("VendorEvent"), Vendors,
                          QJsonObject{{QStringLiteral("vendorName"), v}, {QStringLiteral("eventType"), t},
                                      {QStringLiteral("eventData"), data}});
            }, Qt::QueuedConnection);
        });
    if (OutputController *outputs = OutputController::instance()) {
        connect(outputs, &OutputController::statusChanged, this, &RemoteServer::scheduleDiff);
        connect(outputs, &OutputController::channelsChanged, this, &RemoteServer::scheduleDiff);
        connect(outputs, &OutputController::levelsChanged, this, &RemoteServer::sendMeters);
    }
    applySettings();
}

void RemoteServer::shutdown()
{
    emitEvent(QStringLiteral("ExitStarted"), General, {});
    if (m_server)
        m_server->close();
}

void RemoteServer::applySettings()
{
    const QVariantMap values = AppSettings::instance()->values();
    const bool enabled = m_override || values.value(QStringLiteral("remoteEnabled")).toBool();
    const int port = m_override ? m_overridePort : values.value(QStringLiteral("remotePort"), 4455).toInt();
    if (enabled && !m_override && values.value(QStringLiteral("remoteAuth"), true).toBool() &&
        values.value(QStringLiteral("remotePassword")).toString().isEmpty())
        newPassword(); /* calls back here through AppSettings::changed */

    if (!enabled) {
        if (m_server) {
            m_server->close();
            delete m_server;
            m_server = nullptr;
            m_sessions.clear();
        }
        m_error.clear();
        m_listeningPort = 0;
        emit stateChanged();
        return;
    }
    if (m_server && m_server->listening() && m_listeningPort == port)
        return;
    if (!m_server) {
        m_server = new WebSocketServer(this);
        m_server->setSubprotocol("obswebsocket.json");
        connect(m_server, &WebSocketServer::clientConnected, this, &RemoteServer::onConnected);
        connect(m_server, &WebSocketServer::textReceived, this, &RemoteServer::onText);
        connect(m_server, &WebSocketServer::clientDisconnected, this, &RemoteServer::onDisconnected);
    }
    m_sessions.clear();
    QString error;
    if (port < 1 || port > 65535 || !m_server->listen(QHostAddress::Any, quint16(port), &error)) {
        m_error = tr("Port %1: %2").arg(port).arg(error.isEmpty() ? tr("not a port") : error);
        m_listeningPort = 0;
    } else {
        m_error.clear();
        m_listeningPort = port;
    }
    emit stateChanged();
}

bool RemoteServer::running() const
{
    return m_server && m_server->listening();
}

int RemoteServer::port() const
{
    return m_listeningPort;
}

int RemoteServer::clients() const
{
    return int(std::count_if(m_sessions.begin(), m_sessions.end(), [](const Session &s) { return s.identified; }));
}

QStringList RemoteServer::addresses() const
{
    QStringList list;
    for (const QHostAddress &address : QNetworkInterface::allAddresses())
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback() &&
            !address.isLinkLocal())
            list << address.toString();
    return list;
}

QString RemoteServer::newPassword()
{
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnpqrstuvwxyz23456789";
    QString password;
    for (int i = 0; i < 16; ++i)
        password += QLatin1Char(alphabet[QRandomGenerator::system()->bounded(int(sizeof(alphabet) - 1))]);
    AppSettings::instance()->setValue(QStringLiteral("remotePassword"), password);
    return password;
}

/* ---- sessions ---- */

void RemoteServer::send(quint64 id, int op, const QJsonObject &d)
{
    if (!m_server)
        return;
    auto found = m_sessions.find(id);
    if (found != m_sessions.end())
        ++found->outgoing;
    m_server->sendText(id, QJsonDocument(QJsonObject{{QStringLiteral("op"), op}, {QStringLiteral("d"), d}})
                               .toJson(QJsonDocument::Compact));
}

void RemoteServer::onConnected(quint64 id)
{
    Session session;
    QJsonObject hello{{QStringLiteral("obsWebSocketVersion"), QLatin1String(kProtocolVersion)},
                      {QStringLiteral("rpcVersion"), kRpcVersion},
                      {QStringLiteral("fluxBroadcasterVersion"), QCoreApplication::applicationVersion()}};
    const QVariantMap values = AppSettings::instance()->values();
    const bool auth = m_override ? !m_overridePassword.isEmpty() : values.value(QStringLiteral("remoteAuth"), true).toBool();
    if (auth) {
        session.challenge = random_base64(32).toLatin1();
        session.salt = random_base64(32).toLatin1();
        hello[QStringLiteral("authentication")] =
            QJsonObject{{QStringLiteral("challenge"), QString::fromLatin1(session.challenge)},
                        {QStringLiteral("salt"), QString::fromLatin1(session.salt)}};
    }
    m_sessions.insert(id, session);
    send(id, Hello, hello);
}

void RemoteServer::onDisconnected(quint64 id)
{
    const bool was = m_sessions.value(id).identified;
    m_sessions.remove(id);
    if (was)
        emit stateChanged();
}

void RemoteServer::onText(quint64 id, const QByteArray &text)
{
    auto found = m_sessions.find(id);
    if (found == m_sessions.end())
        return;
    ++found->incoming;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(text, &parseError);
    if (!doc.isObject()) {
        m_server->closeClient(id, MessageDecodeError, QStringLiteral("The message is not a JSON object."));
        return;
    }
    const QJsonObject message = doc.object();
    if (!message.value(QStringLiteral("op")).isDouble()) {
        m_server->closeClient(id, MissingDataField, QStringLiteral("Your request is missing an `op`."));
        return;
    }
    if (!message.value(QStringLiteral("d")).isObject()) {
        m_server->closeClient(id, MissingDataField, QStringLiteral("Your request is missing a `d`."));
        return;
    }
    const int op = message.value(QStringLiteral("op")).toInt();
    const QJsonObject d = message.value(QStringLiteral("d")).toObject();
    Session &session = *found;

    if (op == Identify) {
        if (session.identified) {
            m_server->closeClient(id, AlreadyIdentified, QStringLiteral("You are already identified."));
            return;
        }
        if (!d.value(QStringLiteral("rpcVersion")).isDouble()) {
            m_server->closeClient(id, MissingDataField, QStringLiteral("Your Identify is missing `rpcVersion`."));
            return;
        }
        if (d.value(QStringLiteral("rpcVersion")).toInt() != kRpcVersion) {
            m_server->closeClient(id, UnsupportedRpcVersion, QStringLiteral("RPC version 1 only."));
            return;
        }
        if (!session.challenge.isEmpty()) {
            const QString password = m_override ? m_overridePassword
                                                : AppSettings::instance()->value(QStringLiteral("remotePassword")).toString();
            const QByteArray secret = sha256_base64(password.toUtf8() + session.salt);
            const QByteArray expected = sha256_base64(secret + session.challenge);
            if (d.value(QStringLiteral("authentication")).toString().toLatin1() != expected) {
                m_server->closeClient(id, AuthenticationFailed, QStringLiteral("Authentication failed."));
                return;
            }
        }
        session.events = d.contains(QStringLiteral("eventSubscriptions"))
                             ? quint32(d.value(QStringLiteral("eventSubscriptions")).toInteger())
                             : quint32(AllLowVolume);
        session.identified = true;
        if (!m_haveLast) {
            m_last = snapshot();
            m_haveLast = true;
        }
        send(id, Identified, QJsonObject{{QStringLiteral("negotiatedRpcVersion"), kRpcVersion}});
        emit stateChanged();
        return;
    }
    if (!session.identified) {
        m_server->closeClient(id, NotIdentified, QStringLiteral("You must identify first."));
        return;
    }
    switch (op) {
    case Reidentify:
        if (d.contains(QStringLiteral("eventSubscriptions")))
            session.events = quint32(d.value(QStringLiteral("eventSubscriptions")).toInteger());
        send(id, Identified, QJsonObject{{QStringLiteral("negotiatedRpcVersion"), kRpcVersion}});
        return;
    case Request: {
        if (!d.value(QStringLiteral("requestType")).isString() || !d.contains(QStringLiteral("requestId"))) {
            m_server->closeClient(id, MissingDataField, QStringLiteral("Your request is missing `requestType` or `requestId`."));
            return;
        }
        const QString type = d.value(QStringLiteral("requestType")).toString();
        const Result r = handle(type, d.value(QStringLiteral("requestData")).toObject(), id);
        QJsonObject status{{QStringLiteral("result"), r.code == Success}, {QStringLiteral("code"), r.code}};
        if (!r.comment.isEmpty())
            status[QStringLiteral("comment")] = r.comment;
        QJsonObject response{{QStringLiteral("requestType"), type},
                             {QStringLiteral("requestId"), d.value(QStringLiteral("requestId"))},
                             {QStringLiteral("requestStatus"), status}};
        if (r.code == Success && !r.data.isEmpty())
            response[QStringLiteral("responseData")] = r.data;
        send(id, RequestResponse, response);
        return;
    }
    case RequestBatch: {
        if (!d.contains(QStringLiteral("requestId")) || !d.value(QStringLiteral("requests")).isArray()) {
            m_server->closeClient(id, MissingDataField, QStringLiteral("Your batch is missing `requestId` or `requests`."));
            return;
        }
        auto batch = std::make_shared<Batch>();
        batch->session = id;
        batch->requestId = d.value(QStringLiteral("requestId")).toVariant().toString();
        batch->requests = d.value(QStringLiteral("requests")).toArray();
        batch->haltOnFailure = d.value(QStringLiteral("haltOnFailure")).toBool(false);
        batch->executionType = d.value(QStringLiteral("executionType")).toInt(0);
        if (batch->executionType < 0 || batch->executionType > 2) {
            m_server->closeClient(id, InvalidDataFieldValue, QStringLiteral("Unknown `executionType`."));
            return;
        }
        runBatch(batch);
        return;
    }
    default:
        m_server->closeClient(id, UnknownOpCode, QStringLiteral("Unknown op %1.").arg(op));
    }
}

/* Requests in order; Sleep waits (milliseconds in SerialRealtime, frames
 * in SerialFrame) without holding the interface. */
void RemoteServer::runBatch(std::shared_ptr<Batch> batch)
{
    while (batch->next < batch->requests.size()) {
        if (!m_sessions.contains(batch->session))
            return;
        const QJsonObject request = batch->requests[batch->next++].toObject();
        const QString type = request.value(QStringLiteral("requestType")).toString();
        const QJsonObject data = request.value(QStringLiteral("requestData")).toObject();
        Result r;
        int waitMs = -1;
        if (type == QLatin1String("Sleep")) {
            if (batch->executionType == 0 && data.value(QStringLiteral("sleepMillis")).isDouble()) {
                const int ms = data.value(QStringLiteral("sleepMillis")).toInt();
                if (ms < 0 || ms > 50000)
                    r = fail_result(RequestFieldOutOfRange, QStringLiteral("sleepMillis is 0 to 50000."));
                else
                    waitMs = ms;
            } else if (batch->executionType == 1 && data.value(QStringLiteral("sleepFrames")).isDouble()) {
                const int frames = data.value(QStringLiteral("sleepFrames")).toInt();
                const int fps = std::max(1, EngineController::instance()->video().value(QStringLiteral("fps")).toInt());
                if (frames < 0 || frames > 10000)
                    r = fail_result(RequestFieldOutOfRange, QStringLiteral("sleepFrames is 0 to 10000."));
                else
                    waitMs = frames * 1000 / fps;
            } else if (batch->executionType == 2) {
                r = fail_result(UnsupportedBatchType, QStringLiteral("Sleep is not in parallel batches."));
            } else {
                r = fail_result(MissingRequestField, QStringLiteral("Sleep needs sleepMillis (realtime) or sleepFrames (frame)."));
            }
        } else if (type.isEmpty()) {
            r = fail_result(203, QStringLiteral("A request is missing `requestType`."));
        } else {
            r = handle(type, data, batch->session);
        }
        QJsonObject status{{QStringLiteral("result"), r.code == Success}, {QStringLiteral("code"), r.code}};
        if (!r.comment.isEmpty())
            status[QStringLiteral("comment")] = r.comment;
        QJsonObject result{{QStringLiteral("requestType"), type}, {QStringLiteral("requestStatus"), status}};
        if (request.contains(QStringLiteral("requestId")))
            result[QStringLiteral("requestId")] = request.value(QStringLiteral("requestId"));
        if (r.code == Success && !r.data.isEmpty())
            result[QStringLiteral("responseData")] = r.data;
        batch->results.append(result);
        if (r.code != Success && batch->haltOnFailure)
            break;
        if (waitMs > 0) {
            QTimer::singleShot(waitMs, this, [this, batch] { runBatch(batch); });
            return;
        }
    }
    send(batch->session, RequestBatchResponse,
         QJsonObject{{QStringLiteral("requestId"), batch->requestId}, {QStringLiteral("results"), batch->results}});
}

/* ---- requests ---- */

namespace {

struct Ctx {
    EngineController *engine;
    OutputController *outputs;
};

/* The scene named by sceneName or sceneUuid (or the given keys); -1 with
 * the failure in r. */
int find_scene(const QVariantList &scenes, const QJsonObject &d, RemoteServer::Result &r,
               const QString &nameKey = QStringLiteral("sceneName"),
               const QString &uuidKey = QStringLiteral("sceneUuid"))
{
    const bool byName = d.value(nameKey).isString();
    const bool byUuid = d.value(uuidKey).isString();
    if (!byName && !byUuid) {
        r = fail_result(MissingRequestField, QStringLiteral("Your request needs `%1` or `%2`.").arg(nameKey, uuidKey));
        return -1;
    }
    for (int i = 0; i < scenes.size(); ++i) {
        const QVariantMap scene = scenes[i].toMap();
        if ((byUuid && scene_uuid(scene) == d.value(uuidKey).toString()) ||
            (!byUuid && scene.value(QStringLiteral("name")).toString() == d.value(nameKey).toString()))
            return i;
    }
    r = fail_result(ResourceNotFound, QStringLiteral("No scene by that name or UUID."));
    return -1;
}

QVariantMap find_input(const QVariantList &sources, const QJsonObject &d, RemoteServer::Result &r,
                       const QString &nameKey = QStringLiteral("inputName"),
                       const QString &uuidKey = QStringLiteral("inputUuid"))
{
    const bool byName = d.value(nameKey).isString();
    const bool byUuid = d.value(uuidKey).isString();
    if (!byName && !byUuid) {
        r = fail_result(MissingRequestField, QStringLiteral("Your request needs `%1` or `%2`.").arg(nameKey, uuidKey));
        return {};
    }
    for (const QVariant &v : sources) {
        const QVariantMap source = v.toMap();
        if ((byUuid && input_uuid(source.value(QStringLiteral("source")).toInt()) == d.value(uuidKey).toString()) ||
            (!byUuid && source.value(QStringLiteral("name")).toString() == d.value(nameKey).toString()))
            return source;
    }
    r = fail_result(ResourceNotFound, QStringLiteral("No input by that name or UUID."));
    return {};
}

QJsonObject scene_ref(const QVariantMap &scene)
{
    return QJsonObject{{QStringLiteral("sceneName"), scene.value(QStringLiteral("name")).toString()},
                       {QStringLiteral("sceneUuid"), scene_uuid(scene)}};
}

QJsonObject input_ref(const QVariantMap &source)
{
    const int id = source.value(QStringLiteral("source")).toInt();
    return QJsonObject{{QStringLiteral("inputName"), source.value(QStringLiteral("name")).toString()},
                       {QStringLiteral("inputUuid"), input_uuid(id)}};
}

/* A virtual set camera as clients see it. */
QJsonObject camera_object(const QVariantMap &camera)
{
    const auto value = [&](const char *key) { return camera.value(QLatin1String(key)); };
    return QJsonObject{{QStringLiteral("inputName"), value("sourceName").toString()},
                       {QStringLiteral("inputUuid"), input_uuid(value("source").toInt())},
                       {QStringLiteral("cameraName"), value("name").toString()},
                       {QStringLiteral("cameraId"), value("camera").toString()},
                       {QStringLiteral("cameraLength"), value("length").toDouble()},
                       {QStringLiteral("cameraSelected"), value("selected").toBool()},
                       {QStringLiteral("cameraPreviewed"), value("previewed").toBool()},
                       {QStringLiteral("inProgram"), value("inProgram").toBool()},
                       {QStringLiteral("inPreview"), value("inPreview").toBool()},
                       {QStringLiteral("cameraPlaying"), value("playing").toBool()},
                       {QStringLiteral("cameraBackwards"), value("backwards").toBool()},
                       {QStringLiteral("cameraEnded"), value("ended").toBool()},
                       {QStringLiteral("cameraMode"), value("mode").toString().isEmpty() ? QStringLiteral("still")
                                                                                        : value("mode").toString()},
                       {QStringLiteral("cameraReverse"), value("reverse").toBool()},
                       {QStringLiteral("cameraSpeed"), value("speed").toDouble()},
                       {QStringLiteral("cameraAutoStart"), value("auto").toBool()},
                       {QStringLiteral("cameraAdjust"), QJsonObject::fromVariantMap(value("fields").toMap())}};
}

QVariantMap channel_of(OutputController *outputs, int source)
{
    for (const QVariant &v : outputs->allChannels()) {
        const QVariantMap channel = v.toMap();
        if (channel.value(QStringLiteral("source")).toInt() == source)
            return channel;
    }
    return {};
}

/* Totals over the outputs of a kind ("stream" means those set to Go Live). */
struct OutputTotals {
    bool active = false, reconnecting = false;
    double seconds = 0;
    qint64 bytes = 0, skipped = 0, frames = 0;
    QString lastSaved;
    QStringList ids;
};

OutputTotals totals(OutputController *outputs, const QString &kind)
{
    OutputTotals t;
    const QVariantMap status = outputs->status();
    for (const QVariant &v : outputs->outputs()) {
        const QVariantMap o = v.toMap();
        const bool match = kind == QLatin1String("stream") ? o.value(QStringLiteral("goLive")).toBool()
                                                           : o.value(QStringLiteral("kind")).toString() == kind;
        if (!match)
            continue;
        const QString id = o.value(QStringLiteral("id")).toString();
        t.ids << id;
        const QVariantMap s = status.value(id).toMap();
        if (!s.value(QStringLiteral("lastSaved")).toString().isEmpty() && t.lastSaved.isEmpty())
            t.lastSaved = QDir(o.value(QStringLiteral("folder")).toString()).filePath(s.value(QStringLiteral("lastSaved")).toString());
        if (!outputs->outputActive(id))
            continue;
        t.active = true;
        t.reconnecting |= s.value(QStringLiteral("state")).toString() == QLatin1String("reconnecting");
        t.seconds = std::max(t.seconds, s.value(QStringLiteral("seconds")).toDouble());
        t.bytes += qint64(s.value(QStringLiteral("megabytes")).toDouble() * 1024 * 1024);
        t.skipped += s.value(QStringLiteral("dropped")).toLongLong() +
                     s.value(QStringLiteral("repeated")).toLongLong();
        t.frames += s.value(QStringLiteral("frames")).toLongLong();
    }
    return t;
}

QJsonObject output_status(const OutputTotals &t)
{
    return QJsonObject{{QStringLiteral("outputActive"), t.active},
                       {QStringLiteral("outputReconnecting"), t.reconnecting},
                       {QStringLiteral("outputTimecode"), timecode(t.seconds)},
                       {QStringLiteral("outputDuration"), qint64(t.seconds * 1000)},
                       {QStringLiteral("outputCongestion"), 0.0},
                       {QStringLiteral("outputBytes"), t.bytes},
                       {QStringLiteral("outputSkippedFrames"), t.skipped},
                       {QStringLiteral("outputTotalFrames"), t.frames}};
}

/* Starts (or stops) every output of a kind; "" or why not. */
QString set_kind(OutputController *outputs, const OutputTotals &t, bool on)
{
    QString error;
    for (const QString &id : t.ids) {
        const QString e = outputs->setOutputActive(id, on);
        if (!e.isEmpty() && error.isEmpty())
            error = e;
    }
    return error;
}

} // namespace

QStringList RemoteServer::requestTypes() const
{
    return {
        /* General */ QStringLiteral("GetVersion"), QStringLiteral("GetStats"), QStringLiteral("BroadcastCustomEvent"),
        QStringLiteral("GetHotkeyList"), QStringLiteral("Sleep"), QStringLiteral("CallVendorRequest"),
        /* Config */ QStringLiteral("GetSceneCollectionList"), QStringLiteral("SetCurrentSceneCollection"),
        QStringLiteral("GetProfileList"), QStringLiteral("SetCurrentProfile"), QStringLiteral("GetVideoSettings"),
        /* Scenes */ QStringLiteral("GetSceneList"), QStringLiteral("GetCurrentProgramScene"),
        QStringLiteral("SetCurrentProgramScene"), QStringLiteral("GetCurrentPreviewScene"),
        QStringLiteral("SetCurrentPreviewScene"), QStringLiteral("CreateScene"), QStringLiteral("RemoveScene"),
        QStringLiteral("SetSceneName"),
        /* Inputs */ QStringLiteral("GetInputList"), QStringLiteral("GetInputKindList"),
        QStringLiteral("GetSpecialInputs"), QStringLiteral("SetInputName"), QStringLiteral("GetInputMute"),
        QStringLiteral("SetInputMute"), QStringLiteral("ToggleInputMute"), QStringLiteral("GetInputVolume"),
        QStringLiteral("SetInputVolume"), QStringLiteral("GetInputAudioBalance"),
        QStringLiteral("SetInputAudioBalance"), QStringLiteral("GetInputAudioSyncOffset"),
        QStringLiteral("SetInputAudioSyncOffset"), QStringLiteral("GetInputAudioMonitorType"),
        QStringLiteral("SetInputAudioMonitorType"), QStringLiteral("GetInputAudioTracks"),
        QStringLiteral("SetInputAudioTracks"),
        /* Transitions */ QStringLiteral("GetTransitionKindList"), QStringLiteral("GetSceneTransitionList"),
        QStringLiteral("GetCurrentSceneTransition"), QStringLiteral("SetCurrentSceneTransition"),
        QStringLiteral("SetCurrentSceneTransitionDuration"), QStringLiteral("TriggerStudioModeTransition"),
        /* Scene items */ QStringLiteral("GetSceneItemList"), QStringLiteral("GetSceneItemId"),
        QStringLiteral("GetSceneItemEnabled"), QStringLiteral("SetSceneItemEnabled"),
        QStringLiteral("GetSceneItemLocked"), QStringLiteral("SetSceneItemLocked"),
        QStringLiteral("GetSceneItemIndex"),
        /* Filters */ QStringLiteral("GetSourceFilterList"), QStringLiteral("SetSourceFilterEnabled"),
        /* Outputs */ QStringLiteral("GetOutputList"), QStringLiteral("GetOutputStatus"),
        QStringLiteral("StartOutput"), QStringLiteral("StopOutput"), QStringLiteral("ToggleOutput"),
        /* Stream */ QStringLiteral("GetStreamStatus"), QStringLiteral("StartStream"), QStringLiteral("StopStream"),
        QStringLiteral("ToggleStream"),
        /* Record */ QStringLiteral("GetRecordStatus"), QStringLiteral("StartRecord"), QStringLiteral("StopRecord"),
        QStringLiteral("ToggleRecord"), QStringLiteral("PauseRecord"), QStringLiteral("ResumeRecord"),
        QStringLiteral("ToggleRecordPause"),
        /* Virtual camera */ QStringLiteral("GetVirtualCamStatus"), QStringLiteral("StartVirtualCam"),
        QStringLiteral("StopVirtualCam"), QStringLiteral("ToggleVirtualCam"),
        /* Replay buffer */ QStringLiteral("GetReplayBufferStatus"), QStringLiteral("StartReplayBuffer"),
        QStringLiteral("StopReplayBuffer"), QStringLiteral("ToggleReplayBuffer"), QStringLiteral("SaveReplayBuffer"),
        QStringLiteral("GetLastReplayBufferReplay"),
        /* Media inputs */ QStringLiteral("GetMediaInputStatus"), QStringLiteral("SetMediaInputCursor"),
        QStringLiteral("OffsetMediaInputCursor"), QStringLiteral("TriggerMediaInputAction"),
        QStringLiteral("FluxSelectMediaInputItem"),
        /* UI */ QStringLiteral("GetStudioModeEnabled"), QStringLiteral("SetStudioModeEnabled"),
        /* Flux Broadcaster */ QStringLiteral("FluxGetTitleList"), QStringLiteral("FluxCueTitle"),
        QStringLiteral("FluxUncueTitle"), QStringLiteral("FluxGetCameraList"), QStringLiteral("FluxSelectCamera"),
        QStringLiteral("FluxShowSceneCamera"),
        QStringLiteral("FluxControlCamera"), QStringLiteral("FluxAdjustCamera"),
    };
}

RemoteServer::Result RemoteServer::handle(const QString &type, const QJsonObject &d, quint64 sessionId)
{
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    if (!engine || !outputs)
        return fail_result(207, QStringLiteral("Flux Broadcaster is starting."));
    Result r;
    const QVariantList scenes = engine->scenes();
    const auto sceneAt = [&](int i) { return scenes.value(i).toMap(); };
    const auto requireBool = [&](const QString &key, bool &value) {
        if (!d.value(key).isBool()) {
            r = fail_result(d.contains(key) ? InvalidRequestFieldType : MissingRequestField,
                            QStringLiteral("`%1` must be a boolean.").arg(key));
            return false;
        }
        value = d.value(key).toBool();
        return true;
    };
    const auto requireNumber = [&](const QString &key, double &value) {
        if (!d.value(key).isDouble()) {
            r = fail_result(d.contains(key) ? InvalidRequestFieldType : MissingRequestField,
                            QStringLiteral("`%1` must be a number.").arg(key));
            return false;
        }
        value = d.value(key).toDouble();
        return true;
    };
    const auto requireString = [&](const QString &key, QString &value) {
        if (!d.value(key).isString()) {
            r = fail_result(d.contains(key) ? InvalidRequestFieldType : MissingRequestField,
                            QStringLiteral("`%1` must be a string.").arg(key));
            return false;
        }
        value = d.value(key).toString();
        if (value.isEmpty()) {
            r = fail_result(RequestFieldEmpty, QStringLiteral("`%1` is empty.").arg(key));
            return false;
        }
        return true;
    };

    /* ---- General ---- */
    if (type == QLatin1String("GetVersion")) {
        QJsonArray requests;
        for (const QString &name : requestTypes())
            requests.append(name);
        r.data = QJsonObject{{QStringLiteral("obsVersion"), QCoreApplication::applicationVersion()},
                             {QStringLiteral("obsWebSocketVersion"), QLatin1String(kProtocolVersion)},
                             {QStringLiteral("rpcVersion"), kRpcVersion},
                             {QStringLiteral("availableRequests"), requests},
                             {QStringLiteral("supportedImageFormats"), QJsonArray{}},
                             {QStringLiteral("platform"), QStringLiteral("windows")},
                             {QStringLiteral("platformDescription"), QSysInfo::prettyProductName()},
                             {QStringLiteral("application"), QStringLiteral("Flux Broadcaster")},
                             {QStringLiteral("fluxBroadcasterVersion"), QCoreApplication::applicationVersion()}};
        return r;
    }
    if (type == QLatin1String("GetStats")) {
        const QVariantMap stats = engine->stats();
        PROCESS_MEMORY_COUNTERS memory{};
        GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
        const QStorageInfo disk(AppSettings::instance()->value(QStringLiteral("recordFolder")).toString());
        qint64 skipped = 0, frames = 0, repeated = 0;
        const QVariantMap status = outputs->status();
        for (auto it = status.begin(); it != status.end(); ++it) {
            skipped += it.value().toMap().value(QStringLiteral("dropped")).toLongLong();
            frames += it.value().toMap().value(QStringLiteral("frames")).toLongLong();
            /* A late tick is missed by every output: counted once. */
            repeated = std::max(repeated, it.value().toMap().value(QStringLiteral("repeated")).toLongLong());
        }
        skipped += repeated;
        const Session session = m_sessions.value(sessionId);
        r.data = QJsonObject{{QStringLiteral("cpuUsage"), 0.0},
                             {QStringLiteral("memoryUsage"), double(memory.WorkingSetSize) / (1024.0 * 1024.0)},
                             {QStringLiteral("availableDiskSpace"), double(disk.bytesAvailable()) / (1024.0 * 1024.0)},
                             {QStringLiteral("activeFps"), stats.value(QStringLiteral("fps")).toDouble()},
                             {QStringLiteral("averageFrameRenderTime"), stats.value(QStringLiteral("gpuMs")).toDouble()},
                             {QStringLiteral("renderSkippedFrames"), stats.value(QStringLiteral("lateFrames")).toLongLong()},
                             {QStringLiteral("renderTotalFrames"), stats.value(QStringLiteral("frames")).toLongLong()},
                             {QStringLiteral("outputSkippedFrames"), skipped},
                             {QStringLiteral("outputTotalFrames"), frames},
                             {QStringLiteral("webSocketSessionIncomingMessages"), qint64(session.incoming)},
                             {QStringLiteral("webSocketSessionOutgoingMessages"), qint64(session.outgoing)}};
        return r;
    }
    if (type == QLatin1String("BroadcastCustomEvent")) {
        if (!d.value(QStringLiteral("eventData")).isObject())
            return fail_result(MissingRequestField, QStringLiteral("`eventData` must be an object."));
        emitEvent(QStringLiteral("CustomEvent"), General, d.value(QStringLiteral("eventData")).toObject());
        return r;
    }
    if (type == QLatin1String("GetHotkeyList")) {
        r.data = QJsonObject{{QStringLiteral("hotkeys"), QJsonArray{}}};
        return r;
    }
    if (type == QLatin1String("Sleep"))
        return fail_result(UnsupportedBatchType, QStringLiteral("Sleep is for request batches."));
    if (type == QLatin1String("CallVendorRequest")) {
        QString vendor, request;
        if (!requireString(QStringLiteral("vendorName"), vendor) || !requireString(QStringLiteral("requestType"), request))
            return r;
        std::string response, comment;
        bool found = false;
        const QByteArray requestJson = QJsonDocument(d.value(QStringLiteral("requestData")).toObject()).toJson(QJsonDocument::Compact);
        const bool ok = flux::broadcaster::engine::PluginManager::instance().callVendor(
            vendor.toStdString(), request.toStdString(), requestJson.toStdString(), response, comment, found);
        if (!found)
            return fail_result(ResourceNotFound, QStringLiteral("No vendor %1: no plugin offers it.").arg(vendor));
        if (!ok)
            return fail_result(RequestProcessingFailed, comment.empty() ? QStringLiteral("The plugin refused the request.")
                                                                        : QString::fromStdString(comment));
        r.data = QJsonObject{{QStringLiteral("vendorName"), vendor},
                             {QStringLiteral("requestType"), request},
                             {QStringLiteral("responseData"), QJsonDocument::fromJson(QByteArray::fromStdString(response)).object()}};
        return r;
    }

    /* ---- Config ---- */
    if (type == QLatin1String("GetSceneCollectionList") || type == QLatin1String("GetProfileList")) {
        const bool collections = type == QLatin1String("GetSceneCollectionList");
        Workspace *w = Workspace::instance();
        QJsonArray names;
        for (const QString &name : collections ? w->collections() : w->profiles())
            names.append(name);
        if (collections)
            r.data = QJsonObject{{QStringLiteral("currentSceneCollectionName"), w->collection()},
                                 {QStringLiteral("sceneCollections"), names}};
        else
            r.data = QJsonObject{{QStringLiteral("currentProfileName"), w->profile()}, {QStringLiteral("profiles"), names}};
        return r;
    }
    if (type == QLatin1String("SetCurrentSceneCollection") || type == QLatin1String("SetCurrentProfile")) {
        const bool collection = type == QLatin1String("SetCurrentSceneCollection");
        QString name;
        if (!requireString(collection ? QStringLiteral("sceneCollectionName") : QStringLiteral("profileName"), name))
            return r;
        Workspace *w = Workspace::instance();
        if (!(collection ? w->collections() : w->profiles()).contains(name))
            return fail_result(ResourceNotFound, QStringLiteral("No such %1.").arg(collection ? QStringLiteral("scene collection") : QStringLiteral("profile")));
        if (outputs->anyActive())
            return fail_result(OutputRunning, QStringLiteral("Not while an output runs."));
        w->switchTo(collection ? QStringLiteral("collection") : QStringLiteral("profile"), name);
        return r;
    }
    if (type == QLatin1String("GetVideoSettings")) {
        const QVariantMap video = engine->video();
        r.data = QJsonObject{{QStringLiteral("fpsNumerator"), video.value(QStringLiteral("fps")).toInt()},
                             {QStringLiteral("fpsDenominator"), 1},
                             {QStringLiteral("baseWidth"), video.value(QStringLiteral("width")).toInt()},
                             {QStringLiteral("baseHeight"), video.value(QStringLiteral("height")).toInt()},
                             {QStringLiteral("outputWidth"), video.value(QStringLiteral("width")).toInt()},
                             {QStringLiteral("outputHeight"), video.value(QStringLiteral("height")).toInt()}};
        return r;
    }

    /* ---- Scenes ---- */
    if (type == QLatin1String("GetSceneList")) {
        /* As obs-websocket: the bottom of the list first, sceneIndex 0. */
        QJsonArray list;
        for (int i = int(scenes.size()) - 1; i >= 0; --i) {
            QJsonObject scene = scene_ref(sceneAt(i));
            scene[QStringLiteral("sceneIndex")] = int(scenes.size()) - 1 - i;
            list.append(scene);
        }
        const QVariantMap program = sceneAt(engine->programIndex());
        r.data = QJsonObject{{QStringLiteral("currentProgramSceneName"), program.value(QStringLiteral("name")).toString()},
                             {QStringLiteral("currentProgramSceneUuid"), scene_uuid(program)},
                             {QStringLiteral("scenes"), list}};
        if (engine->studioMode()) {
            const QVariantMap preview = sceneAt(engine->previewIndex());
            r.data[QStringLiteral("currentPreviewSceneName")] = preview.value(QStringLiteral("name")).toString();
            r.data[QStringLiteral("currentPreviewSceneUuid")] = scene_uuid(preview);
        } else {
            r.data[QStringLiteral("currentPreviewSceneName")] = QJsonValue::Null;
            r.data[QStringLiteral("currentPreviewSceneUuid")] = QJsonValue::Null;
        }
        return r;
    }
    if (type == QLatin1String("GetCurrentProgramScene") || type == QLatin1String("GetCurrentPreviewScene")) {
        const bool program = type == QLatin1String("GetCurrentProgramScene");
        if (!program && !engine->studioMode())
            return fail_result(StudioModeNotActive, QStringLiteral("Studio mode is off."));
        const QVariantMap scene = sceneAt(program ? engine->programIndex() : engine->previewIndex());
        r.data = scene_ref(scene);
        const QString prefix = program ? QStringLiteral("currentProgramScene") : QStringLiteral("currentPreviewScene");
        r.data[prefix + QStringLiteral("Name")] = scene.value(QStringLiteral("name")).toString();
        r.data[prefix + QStringLiteral("Uuid")] = scene_uuid(scene);
        return r;
    }
    if (type == QLatin1String("SetCurrentProgramScene")) {
        const int index = find_scene(scenes, d, r);
        if (index >= 0)
            engine->setProgramScene(index);
        return r;
    }
    if (type == QLatin1String("SetCurrentPreviewScene")) {
        if (!engine->studioMode())
            return fail_result(StudioModeNotActive, QStringLiteral("Studio mode is off."));
        const int index = find_scene(scenes, d, r);
        if (index >= 0)
            engine->setPreviewScene(index);
        return r;
    }
    if (type == QLatin1String("CreateScene")) {
        QString name;
        if (!requireString(QStringLiteral("sceneName"), name))
            return r;
        const int index = engine->createScene(name);
        if (index < 0)
            return fail_result(ResourceAlreadyExists, QStringLiteral("A scene or input has that name."));
        r.data = QJsonObject{{QStringLiteral("sceneUuid"), scene_uuid(engine->scenes().value(index).toMap())}};
        return r;
    }
    if (type == QLatin1String("RemoveScene")) {
        const int index = find_scene(scenes, d, r);
        if (index < 0)
            return r;
        if (scenes.size() <= 1)
            return fail_result(InvalidResourceState, QStringLiteral("The last scene stays."));
        engine->removeScene(index);
        return r;
    }
    if (type == QLatin1String("SetSceneName")) {
        const int index = find_scene(scenes, d, r);
        QString name;
        if (index < 0 || !requireString(QStringLiteral("newSceneName"), name))
            return r;
        if (!engine->renameScene(index, name))
            return fail_result(ResourceAlreadyExists, QStringLiteral("A scene or input has that name."));
        return r;
    }

    /* ---- Inputs ---- */
    const QVariantList sources = engine->allSources();
    if (type == QLatin1String("GetInputList")) {
        const QString kind = d.value(QStringLiteral("inputKind")).toString();
        QJsonArray list;
        for (const QVariant &v : sources) {
            const QVariantMap source = v.toMap();
            if (!kind.isEmpty() && source.value(QStringLiteral("kind")).toString() != kind)
                continue;
            QJsonObject input = input_ref(source);
            input[QStringLiteral("inputKind")] = source.value(QStringLiteral("kind")).toString();
            input[QStringLiteral("unversionedInputKind")] = source.value(QStringLiteral("kind")).toString();
            list.append(input);
        }
        r.data = QJsonObject{{QStringLiteral("inputs"), list}};
        return r;
    }
    if (type == QLatin1String("GetInputKindList")) {
        QJsonArray kinds;
        for (const char *kind : {"display", "window", "game_capture", "camera", "image", "color", "title", "audio_input",
                                 "audio_output", "audio_app", "media", "ndi", "browser", "whip", "plugin"})
            kinds.append(QLatin1String(kind));
        r.data = QJsonObject{{QStringLiteral("inputKinds"), kinds}};
        return r;
    }
    if (type == QLatin1String("GetSpecialInputs")) {
        QStringList desktop, mic;
        for (const QVariant &v : engine->globalAudio()) {
            const QVariantMap source = v.toMap();
            (source.value(QStringLiteral("kind")).toString() == QLatin1String("audio_output") ? desktop : mic)
                << source.value(QStringLiteral("name")).toString();
        }
        const auto at = [](const QStringList &list, int i) { return i < list.size() ? QJsonValue(list[i]) : QJsonValue(QJsonValue::Null); };
        r.data = QJsonObject{{QStringLiteral("desktop1"), at(desktop, 0)}, {QStringLiteral("desktop2"), at(desktop, 1)},
                             {QStringLiteral("mic1"), at(mic, 0)},         {QStringLiteral("mic2"), at(mic, 1)},
                             {QStringLiteral("mic3"), at(mic, 2)},         {QStringLiteral("mic4"), at(mic, 3)}};
        return r;
    }
    if (type == QLatin1String("SetInputName")) {
        const QVariantMap source = find_input(sources, d, r);
        QString name;
        if (source.isEmpty() || !requireString(QStringLiteral("newInputName"), name))
            return r;
        if (!engine->renameSource(source.value(QStringLiteral("source")).toInt(), name))
            return fail_result(ResourceAlreadyExists, QStringLiteral("A scene or input has that name."));
        return r;
    }
    if (type.startsWith(QLatin1String("GetInput")) || type.startsWith(QLatin1String("SetInput")) ||
        type == QLatin1String("ToggleInputMute")) {
        const QVariantMap source = find_input(sources, d, r);
        if (source.isEmpty())
            return r;
        const int sourceId = source.value(QStringLiteral("source")).toInt();
        const QString channelId = QString::number(sourceId);
        const QVariantMap channel = channel_of(outputs, sourceId);
        if (channel.isEmpty())
            return fail_result(InvalidResourceState, QStringLiteral("The input has no sound."));
        if (type == QLatin1String("GetInputMute")) {
            r.data = QJsonObject{{QStringLiteral("inputMuted"), channel.value(QStringLiteral("muted")).toBool()}};
        } else if (type == QLatin1String("SetInputMute")) {
            bool muted;
            if (requireBool(QStringLiteral("inputMuted"), muted))
                outputs->setChannelMuted(channelId, muted);
        } else if (type == QLatin1String("ToggleInputMute")) {
            const bool muted = !channel.value(QStringLiteral("muted")).toBool();
            outputs->setChannelMuted(channelId, muted);
            r.data = QJsonObject{{QStringLiteral("inputMuted"), muted}};
        } else if (type == QLatin1String("GetInputVolume")) {
            const double db = channel.value(QStringLiteral("volumeDb")).toDouble();
            r.data = QJsonObject{{QStringLiteral("inputVolumeMul"), db_to_mul(db)}, {QStringLiteral("inputVolumeDb"), db}};
        } else if (type == QLatin1String("SetInputVolume")) {
            double db = 0;
            if (d.value(QStringLiteral("inputVolumeMul")).isDouble()) {
                const double mul = d.value(QStringLiteral("inputVolumeMul")).toDouble();
                if (mul < 0 || mul > 20)
                    return fail_result(RequestFieldOutOfRange, QStringLiteral("inputVolumeMul is 0 to 20."));
                db = mul_to_db(mul);
            } else if (d.value(QStringLiteral("inputVolumeDb")).isDouble()) {
                db = d.value(QStringLiteral("inputVolumeDb")).toDouble();
                if (db < -100 || db > 26)
                    return fail_result(RequestFieldOutOfRange, QStringLiteral("inputVolumeDb is -100 to 26."));
            } else {
                return fail_result(MissingRequestField, QStringLiteral("Your request needs `inputVolumeMul` or `inputVolumeDb`."));
            }
            outputs->setChannelVolume(channelId, db);
        } else if (type == QLatin1String("GetInputAudioBalance")) {
            /* obs-websocket: 0 left, 0.5 centre, 1 right. */
            r.data = QJsonObject{{QStringLiteral("inputAudioBalance"), channel.value(QStringLiteral("pan")).toDouble() / 200.0 + 0.5}};
        } else if (type == QLatin1String("SetInputAudioBalance")) {
            double balance;
            if (!requireNumber(QStringLiteral("inputAudioBalance"), balance))
                return r;
            if (balance < 0 || balance > 1)
                return fail_result(RequestFieldOutOfRange, QStringLiteral("inputAudioBalance is 0 to 1."));
            outputs->setChannelPan(channelId, (balance - 0.5) * 200.0);
        } else if (type == QLatin1String("GetInputAudioSyncOffset")) {
            r.data = QJsonObject{{QStringLiteral("inputAudioSyncOffset"), qRound(channel.value(QStringLiteral("offsetMs")).toDouble())}};
        } else if (type == QLatin1String("SetInputAudioSyncOffset")) {
            double ms;
            if (!requireNumber(QStringLiteral("inputAudioSyncOffset"), ms))
                return r;
            if (ms < -950 || ms > 20000)
                return fail_result(RequestFieldOutOfRange, QStringLiteral("inputAudioSyncOffset is -950 to 20000."));
            outputs->setChannelOffset(channelId, ms);
        } else if (type == QLatin1String("GetInputAudioMonitorType")) {
            const QString monitor = channel.value(QStringLiteral("monitor")).toString();
            r.data = QJsonObject{{QStringLiteral("monitorType"),
                                  monitor == QLatin1String("only")   ? QStringLiteral("OBS_MONITORING_TYPE_MONITOR_ONLY")
                                  : monitor == QLatin1String("both") ? QStringLiteral("OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT")
                                                                     : QStringLiteral("OBS_MONITORING_TYPE_NONE")}};
        } else if (type == QLatin1String("SetInputAudioMonitorType")) {
            QString monitor;
            if (!requireString(QStringLiteral("monitorType"), monitor))
                return r;
            const QString mode = monitor == QLatin1String("OBS_MONITORING_TYPE_NONE")                 ? QStringLiteral("off")
                                 : monitor == QLatin1String("OBS_MONITORING_TYPE_MONITOR_ONLY")       ? QStringLiteral("only")
                                 : monitor == QLatin1String("OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT") ? QStringLiteral("both")
                                                                                                      : QString();
            if (mode.isEmpty())
                return fail_result(InvalidRequestField, QStringLiteral("Unknown monitorType."));
            outputs->setChannelMonitor(channelId, mode);
        } else if (type == QLatin1String("GetInputAudioTracks")) {
            const int mask = channel.value(QStringLiteral("tracks")).toInt();
            QJsonObject tracks;
            for (int i = 0; i < 6; ++i)
                tracks[QString::number(i + 1)] = (mask & (1 << i)) != 0;
            r.data = QJsonObject{{QStringLiteral("inputAudioTracks"), tracks}};
        } else if (type == QLatin1String("SetInputAudioTracks")) {
            if (!d.value(QStringLiteral("inputAudioTracks")).isObject())
                return fail_result(MissingRequestField, QStringLiteral("`inputAudioTracks` must be an object."));
            int mask = channel.value(QStringLiteral("tracks")).toInt();
            const QJsonObject tracks = d.value(QStringLiteral("inputAudioTracks")).toObject();
            for (auto it = tracks.begin(); it != tracks.end(); ++it) {
                const int track = it.key().toInt();
                if (track < 1 || track > 6 || !it.value().isBool())
                    return fail_result(InvalidRequestField, QStringLiteral("Tracks are \"1\" to \"6\", each true or false."));
                mask = it.value().toBool() ? (mask | (1 << (track - 1))) : (mask & ~(1 << (track - 1)));
            }
            outputs->setChannelTracks(channelId, mask);
        } else {
            return fail_result(UnknownRequestType, QStringLiteral("Flux Broadcaster does not do %1.").arg(type));
        }
        return r;
    }

    /* ---- Transitions ---- */
    const auto describe = [](const QVariantMap &t) {
        const QString name = t.value(QStringLiteral("name")).toString();
        return QJsonObject{
            {QStringLiteral("transitionName"), name},
            {QStringLiteral("transitionUuid"), uuid_for(QStringLiteral("transition"), name)},
            {QStringLiteral("transitionKind"), obs_transition_kind(t.value(QStringLiteral("kind")).toString())},
            {QStringLiteral("transitionFixed"), t.value(QStringLiteral("fixed")).toBool()},
            {QStringLiteral("transitionConfigurable"), !t.value(QStringLiteral("fixed")).toBool()}};
    };
    const auto current = [&]() -> QVariantMap {
        for (const QVariant &entry : engine->transitions())
            if (entry.toMap().value(QStringLiteral("id")).toInt() == engine->currentTransition())
                return entry.toMap();
        return {};
    };
    if (type == QLatin1String("GetTransitionKindList")) {
        QJsonArray kinds;
        for (const QVariant &entry : engine->transitionKinds())
            kinds.append(obs_transition_kind(entry.toMap().value(QStringLiteral("id")).toString()));
        r.data = QJsonObject{{QStringLiteral("transitionKinds"), kinds}};
        return r;
    }
    if (type == QLatin1String("GetSceneTransitionList")) {
        const QJsonObject now = describe(current());
        QJsonArray all;
        for (const QVariant &entry : engine->transitions())
            all.append(describe(entry.toMap()));
        r.data = QJsonObject{{QStringLiteral("currentSceneTransitionName"), now.value(QStringLiteral("transitionName"))},
                             {QStringLiteral("currentSceneTransitionUuid"), now.value(QStringLiteral("transitionUuid"))},
                             {QStringLiteral("currentSceneTransitionKind"), now.value(QStringLiteral("transitionKind"))},
                             {QStringLiteral("transitions"), all}};
        return r;
    }
    if (type == QLatin1String("GetCurrentSceneTransition")) {
        const QVariantMap now = current();
        r.data = describe(now);
        r.data[QStringLiteral("transitionDuration")] = now.value(QStringLiteral("hasDuration")).toBool()
                                                           ? QJsonValue(engine->transitionMs())
                                                           : QJsonValue(QJsonValue::Null);
        r.data[QStringLiteral("transitionSettings")] = QJsonValue::Null;
        return r;
    }
    if (type == QLatin1String("SetCurrentSceneTransition")) {
        QString name;
        if (!requireString(QStringLiteral("transitionName"), name))
            return r;
        const int id = engine->transitionByName(name);
        if (!id)
            return fail_result(ResourceNotFound,
                               QStringLiteral("No transition has that name (GetSceneTransitionList lists them)."));
        engine->setCurrentTransition(id);
        scheduleDiff();
        return r;
    }
    if (type == QLatin1String("SetCurrentSceneTransitionDuration")) {
        double ms;
        if (!requireNumber(QStringLiteral("transitionDuration"), ms))
            return r;
        if (ms < 0 || ms > 10000)
            return fail_result(RequestFieldOutOfRange, QStringLiteral("transitionDuration is 0 to 10000 ms."));
        engine->setTransitionMs(int(ms));
        return r;
    }
    if (type == QLatin1String("TriggerStudioModeTransition")) {
        if (!engine->studioMode())
            return fail_result(StudioModeNotActive, QStringLiteral("Studio mode is off."));
        engine->transition();
        return r;
    }

    /* ---- Scene items ---- */
    if (type.contains(QLatin1String("SceneItem"))) {
        const int index = find_scene(scenes, d, r);
        if (index < 0)
            return r;
        const QVariantList layers = engine->sceneLayers(index);
        const int count = int(layers.size());
        const auto item = [&](int i) {
            const QVariantMap layer = layers[i].toMap();
            return QJsonObject{{QStringLiteral("sceneItemId"), layer.value(QStringLiteral("id")).toLongLong()},
                               {QStringLiteral("sceneItemIndex"), count - 1 - i},
                               {QStringLiteral("sourceName"), layer.value(QStringLiteral("name")).toString()},
                               {QStringLiteral("sourceUuid"), input_uuid(layer.value(QStringLiteral("source")).toInt())},
                               {QStringLiteral("sourceType"), QStringLiteral("OBS_SOURCE_TYPE_INPUT")},
                               {QStringLiteral("inputKind"), layer.value(QStringLiteral("kind")).toString()},
                               {QStringLiteral("isGroup"), false},
                               {QStringLiteral("sceneItemEnabled"), layer.value(QStringLiteral("visible")).toBool()},
                               {QStringLiteral("sceneItemLocked"), layer.value(QStringLiteral("locked")).toBool()},
                               {QStringLiteral("sceneItemBlendMode"), QStringLiteral("OBS_BLEND_NORMAL")},
                               {QStringLiteral("sceneItemTransform"), QJsonObject{}}};
        };
        if (type == QLatin1String("GetSceneItemList")) {
            QJsonArray list;
            for (int i = count - 1; i >= 0; --i)
                list.append(item(i));
            r.data = QJsonObject{{QStringLiteral("sceneItems"), list}};
            return r;
        }
        if (type == QLatin1String("GetSceneItemId")) {
            QString name;
            if (!requireString(QStringLiteral("sourceName"), name))
                return r;
            const int offset = d.value(QStringLiteral("searchOffset")).toInt(0);
            QList<int> matches; /* bottom first, as sceneItemIndex counts */
            for (int i = count - 1; i >= 0; --i)
                if (layers[i].toMap().value(QStringLiteral("name")).toString() == name)
                    matches << i;
            const int pick = offset >= 0 ? offset : int(matches.size()) + offset;
            if (pick < 0 || pick >= matches.size())
                return fail_result(ResourceNotFound, QStringLiteral("No scene item shows that source."));
            r.data = QJsonObject{{QStringLiteral("sceneItemId"), layers[matches[pick]].toMap().value(QStringLiteral("id")).toLongLong()}};
            return r;
        }
        double idNumber;
        if (!requireNumber(QStringLiteral("sceneItemId"), idNumber))
            return r;
        const qint64 itemId = qint64(idNumber);
        int at = -1;
        for (int i = 0; i < count; ++i)
            if (layers[i].toMap().value(QStringLiteral("id")).toLongLong() == itemId)
                at = i;
        if (at < 0)
            return fail_result(ResourceNotFound, QStringLiteral("No scene item %1 in that scene.").arg(itemId));
        const QJsonObject found = item(at);
        if (type == QLatin1String("GetSceneItemEnabled")) {
            r.data = QJsonObject{{QStringLiteral("sceneItemEnabled"), found.value(QStringLiteral("sceneItemEnabled"))}};
        } else if (type == QLatin1String("GetSceneItemLocked")) {
            r.data = QJsonObject{{QStringLiteral("sceneItemLocked"), found.value(QStringLiteral("sceneItemLocked"))}};
        } else if (type == QLatin1String("GetSceneItemIndex")) {
            r.data = QJsonObject{{QStringLiteral("sceneItemIndex"), found.value(QStringLiteral("sceneItemIndex"))}};
        } else if (type == QLatin1String("SetSceneItemEnabled") || type == QLatin1String("SetSceneItemLocked")) {
            const bool enabled = type == QLatin1String("SetSceneItemEnabled");
            bool value;
            if (requireBool(enabled ? QStringLiteral("sceneItemEnabled") : QStringLiteral("sceneItemLocked"), value))
                engine->setSceneLayer(index, itemId, enabled ? QStringLiteral("visible") : QStringLiteral("locked"), value);
        } else {
            return fail_result(UnknownRequestType, QStringLiteral("Flux Broadcaster does not do %1.").arg(type));
        }
        return r;
    }

    /* ---- Filters ---- */
    if (type == QLatin1String("GetSourceFilterList") || type == QLatin1String("SetSourceFilterEnabled")) {
        /* A source is a scene or an input; an input may have video filters,
         * audio filters or both, listed together. */
        QStringList targets;
        Result ignored;
        const int scene = find_scene(scenes, d, ignored, QStringLiteral("sourceName"), QStringLiteral("sourceUuid"));
        if (scene >= 0) {
            targets << QStringLiteral("scene:%1").arg(scene);
        } else {
            const QVariantMap source = find_input(sources, d, r, QStringLiteral("sourceName"), QStringLiteral("sourceUuid"));
            if (source.isEmpty())
                return r;
            const int sourceId = source.value(QStringLiteral("source")).toInt();
            targets << QStringLiteral("source:%1").arg(sourceId) << QStringLiteral("audio:%1").arg(sourceId);
        }
        if (type == QLatin1String("GetSourceFilterList")) {
            QJsonArray list;
            for (const QString &target : targets)
                for (const QVariant &v : engine->filters(target)) {
                    const QVariantMap filter = v.toMap();
                    list.append(QJsonObject{
                        {QStringLiteral("filterName"), filter.value(QStringLiteral("name")).toString()},
                        {QStringLiteral("filterKind"), filter.value(QStringLiteral("kind")).toString()},
                        {QStringLiteral("filterIndex"), int(list.size())},
                        {QStringLiteral("filterEnabled"), filter.value(QStringLiteral("enabled")).toBool()},
                        {QStringLiteral("filterSettings"),
                         QJsonObject::fromVariantMap(filter.value(QStringLiteral("values")).toMap())}});
                }
            r.data = QJsonObject{{QStringLiteral("filters"), list}};
            return r;
        }
        QString name;
        bool on;
        if (!requireString(QStringLiteral("filterName"), name) || !requireBool(QStringLiteral("filterEnabled"), on))
            return r;
        for (const QString &target : targets) {
            QVariantList filters = engine->filters(target);
            for (QVariant &v : filters) {
                QVariantMap filter = v.toMap();
                if (filter.value(QStringLiteral("name")).toString() != name)
                    continue;
                filter[QStringLiteral("enabled")] = on;
                v = filter;
                engine->setFilters(target, filters);
                return r;
            }
        }
        return fail_result(ResourceNotFound, QStringLiteral("No filter by that name."));
    }

    /* ---- Outputs ---- */
    if (type == QLatin1String("GetOutputList")) {
        QJsonArray list;
        for (const QVariant &v : outputs->outputs()) {
            const QVariantMap o = v.toMap();
            const QString id = o.value(QStringLiteral("id")).toString();
            list.append(QJsonObject{{QStringLiteral("outputName"), o.value(QStringLiteral("name")).toString()},
                                    {QStringLiteral("outputId"), id},
                                    {QStringLiteral("outputKind"), o.value(QStringLiteral("kind")).toString()},
                                    {QStringLiteral("outputWidth"), o.value(QStringLiteral("width")).toInt()},
                                    {QStringLiteral("outputHeight"), o.value(QStringLiteral("height")).toInt()},
                                    {QStringLiteral("outputActive"), outputs->outputActive(id)},
                                    {QStringLiteral("outputFlags"), QJsonObject{}}});
        }
        r.data = QJsonObject{{QStringLiteral("outputs"), list}};
        return r;
    }
    if (type == QLatin1String("GetOutputStatus") || type == QLatin1String("StartOutput") ||
        type == QLatin1String("StopOutput") || type == QLatin1String("ToggleOutput")) {
        QString name;
        if (!requireString(QStringLiteral("outputName"), name))
            return r;
        QVariantMap output;
        for (const QVariant &v : outputs->outputs())
            if (v.toMap().value(QStringLiteral("id")).toString() == name || v.toMap().value(QStringLiteral("name")).toString() == name)
                output = v.toMap();
        if (output.isEmpty())
            return fail_result(ResourceNotFound, QStringLiteral("No output by that name or id."));
        const QString id = output.value(QStringLiteral("id")).toString();
        const bool active = outputs->outputActive(id);
        if (type == QLatin1String("GetOutputStatus")) {
            OutputTotals t;
            t.ids << id;
            const QVariantMap s = outputs->status().value(id).toMap();
            t.active = active;
            t.reconnecting = s.value(QStringLiteral("state")).toString() == QLatin1String("reconnecting");
            t.seconds = active ? s.value(QStringLiteral("seconds")).toDouble() : 0;
            t.bytes = qint64(s.value(QStringLiteral("megabytes")).toDouble() * 1024 * 1024);
            t.skipped = s.value(QStringLiteral("dropped")).toLongLong() +
                        s.value(QStringLiteral("repeated")).toLongLong();
            t.frames = s.value(QStringLiteral("frames")).toLongLong();
            r.data = output_status(t);
            return r;
        }
        bool on = !active;
        if (type == QLatin1String("StartOutput")) {
            if (active)
                return fail_result(OutputRunning, QStringLiteral("The output runs."));
            on = true;
        } else if (type == QLatin1String("StopOutput")) {
            if (!active)
                return fail_result(OutputNotRunning, QStringLiteral("The output is not running."));
            on = false;
        }
        const QString error = outputs->setOutputActive(id, on);
        if (!error.isEmpty())
            return fail_result(RequestProcessingFailed, error);
        if (type == QLatin1String("ToggleOutput"))
            r.data = QJsonObject{{QStringLiteral("outputActive"), on}};
        return r;
    }
    struct KindRequests {
        const char *kind;
        const char *get, *start, *stop, *toggle;
    };
    for (const KindRequests k : {KindRequests{"stream", "GetStreamStatus", "StartStream", "StopStream", "ToggleStream"},
                                 KindRequests{"record", "GetRecordStatus", "StartRecord", "StopRecord", "ToggleRecord"},
                                 KindRequests{"replay", "GetReplayBufferStatus", "StartReplayBuffer", "StopReplayBuffer",
                                              "ToggleReplayBuffer"}}) {
        const bool get = type == QLatin1String(k.get), start = type == QLatin1String(k.start),
                   stop = type == QLatin1String(k.stop), toggle = type == QLatin1String(k.toggle);
        if (!get && !start && !stop && !toggle)
            continue;
        const QString kind = QLatin1String(k.kind);
        const OutputTotals t = totals(outputs, kind);
        if (get) {
            if (kind == QLatin1String("replay")) {
                r.data = QJsonObject{{QStringLiteral("outputActive"), t.active}};
            } else {
                r.data = output_status(t);
                if (kind == QLatin1String("record"))
                    r.data[QStringLiteral("outputPaused")] = outputs->recordingPaused();
            }
            return r;
        }
        if (t.ids.isEmpty())
            return fail_result(OutputDisabled, kind == QLatin1String("stream")
                                                   ? QStringLiteral("No output is set to start with Go Live.")
                                                   : QStringLiteral("There is no %1 output.").arg(kind));
        if (start && t.active)
            return fail_result(OutputRunning, QStringLiteral("It runs."));
        if (stop && !t.active)
            return fail_result(OutputNotRunning, QStringLiteral("It is not running."));
        const bool on = start || (toggle && !t.active);
        const QString error = set_kind(outputs, t, on);
        if (!error.isEmpty())
            return fail_result(RequestProcessingFailed, error);
        if (toggle)
            r.data = QJsonObject{{QStringLiteral("outputActive"), on}};
        if (stop && kind == QLatin1String("record"))
            r.data = QJsonObject{{QStringLiteral("outputPath"), totals(outputs, kind).lastSaved}};
        return r;
    }
    if (type == QLatin1String("PauseRecord") || type == QLatin1String("ResumeRecord") ||
        type == QLatin1String("ToggleRecordPause")) {
        if (!outputs->recording())
            return fail_result(OutputNotRunning, QStringLiteral("It is not running."));
        const bool paused = outputs->recordingPaused();
        const bool pause = type == QLatin1String("PauseRecord") || (type == QLatin1String("ToggleRecordPause") && !paused);
        if (type == QLatin1String("PauseRecord") && paused)
            return fail_result(OutputRunning, QStringLiteral("It is paused already."));
        if (type == QLatin1String("ResumeRecord") && !paused)
            return fail_result(OutputRunning, QStringLiteral("It is not paused."));
        outputs->setRecordingPaused(pause);
        if (type == QLatin1String("ToggleRecordPause"))
            r.data = QJsonObject{{QStringLiteral("outputPaused"), pause}};
        return r;
    }
    if (type == QLatin1String("GetVirtualCamStatus")) {
        r.data = QJsonObject{{QStringLiteral("outputActive"), outputs->virtualCamera()}};
        return r;
    }
    if (type == QLatin1String("StartVirtualCam") || type == QLatin1String("StopVirtualCam") ||
        type == QLatin1String("ToggleVirtualCam")) {
        const bool running = outputs->virtualCamera();
        const bool on = type == QLatin1String("StartVirtualCam") ||
                        (type == QLatin1String("ToggleVirtualCam") && !running);
        if (type == QLatin1String("StartVirtualCam") && running)
            return fail_result(OutputRunning, QStringLiteral("It runs."));
        if (type == QLatin1String("StopVirtualCam") && !running)
            return fail_result(OutputNotRunning, QStringLiteral("It is not running."));
        outputs->setVirtualCamera(on);
        if (outputs->virtualCamera() != on)
            return fail_result(RequestProcessingFailed, outputs->lastError());
        if (type == QLatin1String("ToggleVirtualCam"))
            r.data = QJsonObject{{QStringLiteral("outputActive"), on}};
        return r;
    }
    if (type == QLatin1String("SaveReplayBuffer")) {
        const OutputTotals t = totals(outputs, QStringLiteral("replay"));
        if (!t.active)
            return fail_result(OutputNotRunning, QStringLiteral("No replay buffer runs."));
        for (const QString &id : t.ids)
            if (outputs->outputActive(id))
                outputs->saveReplay(id);
        return r;
    }
    if (type == QLatin1String("GetLastReplayBufferReplay")) {
        const OutputTotals t = totals(outputs, QStringLiteral("replay"));
        if (!t.active)
            return fail_result(OutputNotRunning, QStringLiteral("No replay buffer runs."));
        r.data = QJsonObject{{QStringLiteral("savedReplayPath"), t.lastSaved}};
        return r;
    }

    /* ---- Media inputs ---- */
    if (type.contains(QLatin1String("MediaInput"))) {
        const QVariantMap source = find_input(sources, d, r);
        if (source.isEmpty())
            return r;
        const int sourceId = source.value(QStringLiteral("source")).toInt();
        const QVariantMap state = engine->mediaState(sourceId);
        if (state.isEmpty())
            return fail_result(InvalidResourceState, QStringLiteral("The input is not a media source."));
        const double position = state.value(QStringLiteral("position")).toDouble();
        const double duration = state.value(QStringLiteral("duration")).toDouble();
        if (type == QLatin1String("GetMediaInputStatus")) {
            const QString mediaState = state.value(QStringLiteral("ended")).toBool()    ? QStringLiteral("OBS_MEDIA_STATE_ENDED")
                                       : state.value(QStringLiteral("waiting")).toBool() ? QStringLiteral("OBS_MEDIA_STATE_OPENING")
                                       : state.value(QStringLiteral("paused")).toBool() ? QStringLiteral("OBS_MEDIA_STATE_PAUSED")
                                                                                        : QStringLiteral("OBS_MEDIA_STATE_PLAYING");
            const bool live = state.value(QStringLiteral("live")).toBool();
            r.data = QJsonObject{{QStringLiteral("mediaState"), mediaState},
                                 {QStringLiteral("mediaDuration"), live || duration <= 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(qint64(duration * 1000))},
                                 {QStringLiteral("mediaCursor"), live ? QJsonValue(QJsonValue::Null) : QJsonValue(qint64(position * 1000))},
                                 /* Flux Broadcaster's: where in a playlist or slideshow. */
                                 {QStringLiteral("mediaItemIndex"), state.value(QStringLiteral("index")).toInt()},
                                 {QStringLiteral("mediaItemCount"), state.value(QStringLiteral("count")).toInt()}};
            return r;
        }
        if (type == QLatin1String("FluxSelectMediaInputItem")) {
            double item;
            if (!requireNumber(QStringLiteral("mediaItemIndex"), item))
                return r;
            if (item < 0 || item >= state.value(QStringLiteral("count")).toInt())
                return fail_result(RequestFieldOutOfRange, QStringLiteral("There is no such item."));
            engine->mediaControl(sourceId, QStringLiteral("item"), int(item));
            return r;
        }
        if (type == QLatin1String("SetMediaInputCursor") || type == QLatin1String("OffsetMediaInputCursor")) {
            const bool set = type == QLatin1String("SetMediaInputCursor");
            double ms;
            if (!requireNumber(set ? QStringLiteral("mediaCursor") : QStringLiteral("mediaCursorOffset"), ms))
                return r;
            if (set && ms < 0)
                return fail_result(RequestFieldOutOfRange, QStringLiteral("mediaCursor is 0 or more."));
            const double target = std::max(0.0, set ? ms / 1000.0 : position + ms / 1000.0);
            engine->mediaControl(sourceId, QStringLiteral("seek"), duration > 0 ? std::min(target, duration) : target);
            return r;
        }
        if (type == QLatin1String("TriggerMediaInputAction")) {
            QString action;
            if (!requireString(QStringLiteral("mediaAction"), action))
                return r;
            if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_PLAY"))
                engine->mediaControl(sourceId, QStringLiteral("play"));
            else if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_PAUSE"))
                engine->mediaControl(sourceId, QStringLiteral("pause"));
            else if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_RESTART"))
                engine->mediaControl(sourceId, QStringLiteral("restart"));
            else if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_NEXT"))
                engine->mediaControl(sourceId, QStringLiteral("next"));
            else if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_PREVIOUS"))
                engine->mediaControl(sourceId, QStringLiteral("previous"));
            else if (action == QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_STOP")) {
                engine->mediaControl(sourceId, QStringLiteral("pause"));
                engine->mediaControl(sourceId, QStringLiteral("seek"), 0);
            } else if (action != QLatin1String("OBS_WEBSOCKET_MEDIA_INPUT_ACTION_NONE"))
                return fail_result(InvalidRequestField, QStringLiteral("Media actions here: PLAY, PAUSE, RESTART, STOP, NEXT, PREVIOUS, NONE."));
            return r;
        }
    }

    /* ---- UI ---- */
    if (type == QLatin1String("GetStudioModeEnabled")) {
        r.data = QJsonObject{{QStringLiteral("studioModeEnabled"), engine->studioMode()}};
        return r;
    }
    if (type == QLatin1String("SetStudioModeEnabled")) {
        bool on;
        if (requireBool(QStringLiteral("studioModeEnabled"), on))
            engine->setStudioMode(on);
        return r;
    }

    /* ---- Flux Broadcaster's own ---- */
    if (type == QLatin1String("FluxGetTitleList")) {
        QJsonArray list;
        for (const QVariant &v : engine->titleCues()) {
            const QVariantMap cue = v.toMap();
            QJsonObject title = input_ref(cue);
            title[QStringLiteral("active")] = cue.value(QStringLiteral("active")).toBool();
            title[QStringLiteral("inProgram")] = cue.value(QStringLiteral("inProgram")).toBool();
            title[QStringLiteral("status")] = cue.value(QStringLiteral("status")).toString();
            list.append(title);
        }
        r.data = QJsonObject{{QStringLiteral("titles"), list}};
        return r;
    }
    if (type == QLatin1String("FluxCueTitle") || type == QLatin1String("FluxUncueTitle")) {
        const QVariantMap source = find_input(sources, d, r);
        if (source.isEmpty())
            return r;
        if (source.value(QStringLiteral("kind")).toString() != QLatin1String("title"))
            return fail_result(InvalidResourceState, QStringLiteral("The input is not a graphic."));
        const int sourceId = source.value(QStringLiteral("source")).toInt();
        if (type == QLatin1String("FluxUncueTitle"))
            engine->uncueTitle(sourceId);
        else if (d.value(QStringLiteral("row")).isDouble())
            engine->cueTitleRow(sourceId, d.value(QStringLiteral("row")).toInt());
        else
            engine->cueTitle(sourceId);
        return r;
    }

    if (type == QLatin1String("FluxGetCameraList")) {
        QVariantMap only;
        if (d.contains(QStringLiteral("inputName")) || d.contains(QStringLiteral("inputUuid"))) {
            only = find_input(sources, d, r);
            if (only.isEmpty())
                return r;
        }
        QJsonArray list, fields;
        for (const QVariant &v : engine->cameras()) {
            const QVariantMap camera = v.toMap();
            const int source = camera.value(QStringLiteral("source")).toInt();
            if (!only.isEmpty() && only.value(QStringLiteral("source")).toInt() != source)
                continue;
            QJsonObject object = camera_object(camera);
            object[QStringLiteral("cameraPosition")] =
                engine->cameraPosition(source, camera.value(QStringLiteral("camera")).toString());
            list.append(object);
        }
        for (const QVariant &v : engine->cameraFields()) {
            const QVariantMap field = v.toMap();
            QJsonObject object;
            for (const char *key : {"id", "label", "unit", "from", "to", "base", "step"})
                object[QLatin1String(key)] = QJsonValue::fromVariant(field.value(QLatin1String(key)));
            fields.append(object);
        }
        r.data = QJsonObject{{QStringLiteral("cameras"), list}, {QStringLiteral("cameraAdjustFields"), fields}};
        return r;
    }
    if (type == QLatin1String("FluxSelectCamera") || type == QLatin1String("FluxShowSceneCamera") ||
        type == QLatin1String("FluxControlCamera") || type == QLatin1String("FluxAdjustCamera")) {
        const QVariantMap source = find_input(sources, d, r);
        if (source.isEmpty())
            return r;
        const int sourceId = source.value(QStringLiteral("source")).toInt();
        /* By name or id; without one, the camera the input is on. */
        const QString wanted = d.value(QStringLiteral("cameraId")).toString(d.value(QStringLiteral("cameraName")).toString());
        QString camera;
        bool any = false;
        for (const QVariant &v : engine->cameras()) {
            const QVariantMap entry = v.toMap();
            if (entry.value(QStringLiteral("source")).toInt() != sourceId)
                continue;
            any = true;
            const QString id = entry.value(QStringLiteral("camera")).toString();
            if (camera.isEmpty() && !wanted.isEmpty() &&
                (id == wanted || entry.value(QStringLiteral("name")).toString() == wanted))
                camera = id;
        }
        if (!any)
            return fail_result(InvalidResourceState, QStringLiteral("The input has no cameras."));
        if (!wanted.isEmpty() && camera.isEmpty())
            return fail_result(ResourceNotFound, QStringLiteral("The input has no camera of that name."));

        if (type == QLatin1String("FluxSelectCamera")) {
            if (d.contains(QStringLiteral("sceneName")) || d.contains(QStringLiteral("sceneUuid"))) {
                const int index = find_scene(scenes, d, r);
                if (index < 0)
                    return r;
                if (!engine->setSceneCamera(sceneAt(index).value(QStringLiteral("id")).toInt(), sourceId, camera))
                    return fail_result(ResourceNotFound, QStringLiteral("The input is not in that scene."));
                return r;
            }
            /* As the interface: the preview in studio mode, else the program. */
            const QString target = d.value(QStringLiteral("cameraTarget")).toString();
            if (!target.isEmpty() && target != QLatin1String("preview") && target != QLatin1String("program"))
                return fail_result(InvalidRequestField, QStringLiteral("`cameraTarget` is preview or program."));
            if (target == QLatin1String("preview") && !engine->studioMode())
                return fail_result(StudioModeNotActive, QStringLiteral("Studio mode is off."));
            if (camera.isEmpty() && source.value(QStringLiteral("kind")).toString() != QLatin1String("title"))
                return fail_result(MissingRequestField, QStringLiteral("Your request needs `cameraName` or `cameraId`."));
            if (!engine->selectCamera(sourceId, camera, target))
                return fail_result(InvalidResourceState,
                                   QStringLiteral("Neither the preview nor the program shows the input."));
            return r;
        }
        if (type == QLatin1String("FluxShowSceneCamera")) {
            const int index = find_scene(scenes, d, r);
            if (index < 0)
                return r;
            if (camera.isEmpty())
                return fail_result(MissingRequestField, QStringLiteral("Your request needs `cameraName` or `cameraId`."));
            const QString target = d.value(QStringLiteral("cameraTarget")).toString();
            if (!target.isEmpty() && target != QLatin1String("preview") && target != QLatin1String("program"))
                return fail_result(InvalidRequestField, QStringLiteral("`cameraTarget` is preview or program."));
            if (target == QLatin1String("preview") && !engine->studioMode())
                return fail_result(StudioModeNotActive, QStringLiteral("Studio mode is off."));
            if (!engine->showSceneCamera(index, sourceId, camera, target))
                return fail_result(ResourceNotFound, QStringLiteral("The scene does not show the input."));
            return r;
        }
        if (type == QLatin1String("FluxControlCamera")) {
            QString action;
            if (!requireString(QStringLiteral("cameraAction"), action))
                return r;
            double position = 0;
            if (action == QLatin1String("seek") && !requireNumber(QStringLiteral("cameraPosition"), position))
                return r;
            static const QSet<QString> known{
                QStringLiteral("play"), QStringLiteral("forward"), QStringLiteral("reverse"), QStringLiteral("turn"),
                QStringLiteral("restart"), QStringLiteral("pause"), QStringLiteral("toggle"), QStringLiteral("end"),
                QStringLiteral("reset"), QStringLiteral("seek")};
            if (!known.contains(action))
                return fail_result(InvalidRequestField, QStringLiteral("Camera actions: play, forward, reverse, turn, "
                                                                       "restart, pause, toggle, end, reset, seek."));
            if (!engine->cameraControl(sourceId, camera, action, position))
                return fail_result(InvalidResourceState, QStringLiteral("The camera has no animation."));
            return r;
        }
        /* FluxAdjustCamera: everything is checked before anything changes. */
        QList<QPair<QString, QJsonValue>> changes;
        for (const auto &[field, key] : {std::pair{"cameraReverse", "reverse"}, std::pair{"cameraAutoStart", "auto"}})
            if (d.contains(QLatin1String(field))) {
                bool on;
                if (!requireBool(QLatin1String(field), on))
                    return r;
                changes.append({QLatin1String(key), on});
            }
        if (d.contains(QStringLiteral("cameraSpeed"))) {
            double speed;
            if (!requireNumber(QStringLiteral("cameraSpeed"), speed))
                return r;
            changes.append({QStringLiteral("speed"), speed});
        }
        if (d.contains(QStringLiteral("cameraMode"))) {
            const QString mode = d.value(QStringLiteral("cameraMode")).toString();
            if (mode != QLatin1String("still") && mode != QLatin1String("once") && mode != QLatin1String("loop") &&
                mode != QLatin1String("bounce"))
                return fail_result(InvalidRequestField, QStringLiteral("Camera modes: still, once, loop, bounce."));
            changes.append({QStringLiteral("mode"), mode});
        }
        const QJsonObject to = d.value(QStringLiteral("cameraAdjust")).toObject();
        const QJsonObject by = d.value(QStringLiteral("cameraAdjustBy")).toObject();
        QSet<QString> fields;
        for (const QVariant &v : engine->cameraFields())
            fields.insert(v.toMap().value(QStringLiteral("id")).toString());
        for (const QJsonObject *values : {&to, &by})
            for (auto it = values->begin(); it != values->end(); ++it)
                if (!fields.contains(it.key()) || !it->isDouble())
                    return fail_result(InvalidRequestField,
                                       QStringLiteral("`%1` is not a number of the camera.").arg(it.key()));
        const bool reset = d.value(QStringLiteral("cameraAdjustReset")).toBool();
        if (changes.isEmpty() && to.isEmpty() && by.isEmpty() && !reset)
            return fail_result(MissingRequestField, QStringLiteral("The request changes nothing."));
        if (reset)
            engine->resetCameraAdjust(sourceId, camera);
        for (const auto &[key, value] : changes)
            engine->setCameraSetting(sourceId, camera, key, value.toVariant());
        for (auto it = to.begin(); it != to.end(); ++it)
            engine->setCameraSetting(sourceId, camera, it.key(), it->toDouble());
        for (auto it = by.begin(); it != by.end(); ++it)
            engine->adjustCamera(sourceId, camera, it.key(), it->toDouble());
        return r;
    }

    return fail_result(UnknownRequestType, QStringLiteral("Your request type is not valid."));
}

/* ---- events ---- */

bool RemoteServer::anyIdentified(quint32 intent) const
{
    return std::any_of(m_sessions.begin(), m_sessions.end(),
                       [intent](const Session &s) { return s.identified && (s.events & intent); });
}

void RemoteServer::emitEvent(const QString &type, quint32 intent, const QJsonObject &data)
{
    QJsonObject d{{QStringLiteral("eventType"), type}, {QStringLiteral("eventIntent"), qint64(intent)}};
    if (!data.isEmpty())
        d[QStringLiteral("eventData")] = data;
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it)
        if (it->identified && (it->events & intent))
            send(it.key(), Event, d);
}

void RemoteServer::scheduleDiff()
{
    if (anyIdentified(AllLowVolume))
        m_diffTimer.start();
    else
        m_haveLast = false; /* a client that comes later starts from then */
}

RemoteServer::Snapshot RemoteServer::snapshot() const
{
    Snapshot s;
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    if (!engine || !outputs)
        return s;
    const QVariantList scenes = engine->scenes();
    for (int i = 0; i < scenes.size(); ++i) {
        const QVariantMap scene = scenes[i].toMap();
        const QString uuid = scene_uuid(scene);
        s.scenes.append({uuid, scene.value(QStringLiteral("name")).toString()});
        for (const QVariant &v : engine->sceneLayers(i)) {
            const QVariantMap layer = v.toMap();
            const QString key = uuid + QLatin1Char('/') + layer.value(QStringLiteral("id")).toString();
            s.itemEnabled.insert(key, layer.value(QStringLiteral("visible")).toBool());
            s.itemLocked.insert(key, layer.value(QStringLiteral("locked")).toBool());
        }
    }
    s.program = scene_uuid(scenes.value(engine->programIndex()).toMap());
    s.studio = engine->studioMode();
    if (s.studio)
        s.preview = scene_uuid(scenes.value(engine->previewIndex()).toMap());
    for (const QVariant &v : outputs->allChannels()) {
        const QVariantMap channel = v.toMap();
        s.audio.insert(channel.value(QStringLiteral("id")).toString(),
                       {channel.value(QStringLiteral("muted")).toBool(), channel.value(QStringLiteral("volumeDb")).toDouble()});
    }
    s.streaming = totals(outputs, QStringLiteral("stream")).active;
    const OutputTotals record = totals(outputs, QStringLiteral("record"));
    s.recording = record.active;
    s.recordPaused = outputs->recordingPaused();
    s.virtualCamera = outputs->virtualCamera();
    s.recordPath = record.lastSaved;
    s.replay = totals(outputs, QStringLiteral("replay")).active;
    const QVariantMap status = outputs->status();
    for (const QVariant &v : outputs->outputs()) {
        const QVariantMap o = v.toMap();
        if (o.value(QStringLiteral("kind")).toString() != QLatin1String("replay"))
            continue;
        const QString saved = status.value(o.value(QStringLiteral("id")).toString()).toMap().value(QStringLiteral("lastSaved")).toString();
        if (!saved.isEmpty())
            s.saved.insert(o.value(QStringLiteral("id")).toString(), QDir(o.value(QStringLiteral("folder")).toString()).filePath(saved));
    }
    s.transitionMs = engine->transitionMs();
    s.transition = currentTransition();
    s.transitioning = engine->transitioning();
    s.cameras = engine->cameras();
    return s;
}

void RemoteServer::diff()
{
    const Snapshot now = snapshot();
    if (!m_haveLast) {
        m_last = now;
        m_haveLast = true;
        return;
    }
    const Snapshot &was = m_last;
    EngineController *engine = EngineController::instance();
    const QVariantList sources = engine ? engine->allSources() : QVariantList{};
    const auto nameOf = [&](const QList<QPair<QString, QString>> &list, const QString &uuid) {
        for (const auto &[u, n] : list)
            if (u == uuid)
                return n;
        return QString();
    };
    const auto sceneEvent = [&](const QString &uuid) {
        return QJsonObject{{QStringLiteral("sceneName"), nameOf(now.scenes, uuid)}, {QStringLiteral("sceneUuid"), uuid}};
    };

    /* Scenes */
    bool listChanged = was.scenes.size() != now.scenes.size();
    for (const auto &[uuid, name] : now.scenes) {
        const QString old = nameOf(was.scenes, uuid);
        if (old.isNull() && !std::any_of(was.scenes.begin(), was.scenes.end(), [&](const auto &p) { return p.first == uuid; })) {
            emitEvent(QStringLiteral("SceneCreated"), Scenes,
                      QJsonObject{{QStringLiteral("sceneName"), name}, {QStringLiteral("sceneUuid"), uuid}, {QStringLiteral("isGroup"), false}});
            listChanged = true;
        } else if (old != name) {
            emitEvent(QStringLiteral("SceneNameChanged"), Scenes,
                      QJsonObject{{QStringLiteral("sceneUuid"), uuid}, {QStringLiteral("oldSceneName"), old}, {QStringLiteral("sceneName"), name}});
            listChanged = true;
        }
    }
    for (const auto &[uuid, name] : was.scenes)
        if (!std::any_of(now.scenes.begin(), now.scenes.end(), [&](const auto &p) { return p.first == uuid; })) {
            emitEvent(QStringLiteral("SceneRemoved"), Scenes,
                      QJsonObject{{QStringLiteral("sceneName"), name}, {QStringLiteral("sceneUuid"), uuid}, {QStringLiteral("isGroup"), false}});
            listChanged = true;
        }
    if (!listChanged)
        for (int i = 0; i < now.scenes.size(); ++i)
            listChanged |= now.scenes[i].first != was.scenes[i].first;
    if (listChanged) {
        QJsonArray list;
        for (int i = int(now.scenes.size()) - 1; i >= 0; --i)
            list.append(QJsonObject{{QStringLiteral("sceneName"), now.scenes[i].second},
                                    {QStringLiteral("sceneUuid"), now.scenes[i].first},
                                    {QStringLiteral("sceneIndex"), int(now.scenes.size()) - 1 - i}});
        emitEvent(QStringLiteral("SceneListChanged"), Scenes, QJsonObject{{QStringLiteral("scenes"), list}});
    }
    if (now.program != was.program)
        emitEvent(QStringLiteral("CurrentProgramSceneChanged"), Scenes, sceneEvent(now.program));
    if (now.studio != was.studio)
        emitEvent(QStringLiteral("StudioModeStateChanged"), Ui, QJsonObject{{QStringLiteral("studioModeEnabled"), now.studio}});
    if (now.studio && now.preview != was.preview)
        emitEvent(QStringLiteral("CurrentPreviewSceneChanged"), Scenes, sceneEvent(now.preview));
    if (now.transition != was.transition)
        emitEvent(QStringLiteral("CurrentSceneTransitionChanged"), Transitions,
                  QJsonObject{{QStringLiteral("transitionName"), now.transition},
                              {QStringLiteral("transitionUuid"), uuid_for(QStringLiteral("transition"), now.transition)}});
    if (now.transitioning != was.transitioning) {
        const QJsonObject which{{QStringLiteral("transitionName"), now.transition},
                                {QStringLiteral("transitionUuid"), uuid_for(QStringLiteral("transition"), now.transition)}};
        emitEvent(now.transitioning ? QStringLiteral("SceneTransitionStarted") : QStringLiteral("SceneTransitionEnded"),
                  Transitions, which);
    }
    if (now.transitionMs != was.transitionMs)
        emitEvent(QStringLiteral("CurrentSceneTransitionDurationChanged"), Transitions,
                  QJsonObject{{QStringLiteral("transitionDuration"), now.transitionMs}});

    /* Scene items */
    for (auto it = now.itemEnabled.begin(); it != now.itemEnabled.end(); ++it) {
        const auto old = was.itemEnabled.constFind(it.key());
        const QString scene = it.key().section(QLatin1Char('/'), 0, 0);
        const qint64 item = it.key().section(QLatin1Char('/'), 1).toLongLong();
        if (old != was.itemEnabled.constEnd() && *old != it.value()) {
            QJsonObject e = sceneEvent(scene);
            e[QStringLiteral("sceneItemId")] = item;
            e[QStringLiteral("sceneItemEnabled")] = it.value();
            emitEvent(QStringLiteral("SceneItemEnableStateChanged"), SceneItems, e);
        }
        const auto oldLock = was.itemLocked.constFind(it.key());
        if (oldLock != was.itemLocked.constEnd() && *oldLock != now.itemLocked.value(it.key())) {
            QJsonObject e = sceneEvent(scene);
            e[QStringLiteral("sceneItemId")] = item;
            e[QStringLiteral("sceneItemLocked")] = now.itemLocked.value(it.key());
            emitEvent(QStringLiteral("SceneItemLockStateChanged"), SceneItems, e);
        }
    }

    /* Inputs */
    const auto inputEvent = [&](const QString &id) {
        for (const QVariant &v : sources)
            if (v.toMap().value(QStringLiteral("source")).toString() == id)
                return input_ref(v.toMap());
        return QJsonObject{{QStringLiteral("inputName"), QString()}, {QStringLiteral("inputUuid"), input_uuid(id.toInt())}};
    };
    for (auto it = now.audio.begin(); it != now.audio.end(); ++it) {
        const auto old = was.audio.constFind(it.key());
        if (old == was.audio.constEnd())
            continue;
        if (old->first != it->first) {
            QJsonObject e = inputEvent(it.key());
            e[QStringLiteral("inputMuted")] = it->first;
            emitEvent(QStringLiteral("InputMuteStateChanged"), Inputs, e);
        }
        if (std::abs(old->second - it->second) > 1e-6) {
            QJsonObject e = inputEvent(it.key());
            e[QStringLiteral("inputVolumeDb")] = it->second;
            e[QStringLiteral("inputVolumeMul")] = db_to_mul(it->second);
            emitEvent(QStringLiteral("InputVolumeChanged"), Inputs, e);
        }
    }

    /* Cameras of virtual sets that changed, came or went on air. */
    if (now.cameras != was.cameras)
        for (const QVariant &v : now.cameras) {
            if (was.cameras.contains(v))
                continue;
            const QVariantMap camera = v.toMap();
            QJsonObject e = camera_object(camera);
            if (engine)
                e[QStringLiteral("cameraPosition")] = engine->cameraPosition(
                    camera.value(QStringLiteral("source")).toInt(), camera.value(QStringLiteral("camera")).toString());
            emitEvent(QStringLiteral("FluxCameraStateChanged"), Inputs, e);
        }

    /* Outputs */
    const auto outputEvent = [](bool active) {
        return QJsonObject{{QStringLiteral("outputActive"), active},
                           {QStringLiteral("outputState"), active ? QStringLiteral("OBS_WEBSOCKET_OUTPUT_STARTED")
                                                                  : QStringLiteral("OBS_WEBSOCKET_OUTPUT_STOPPED")}};
    };
    if (now.streaming != was.streaming)
        emitEvent(QStringLiteral("StreamStateChanged"), Outputs, outputEvent(now.streaming));
    if (now.recording != was.recording) {
        QJsonObject e = outputEvent(now.recording);
        e[QStringLiteral("outputPath")] = now.recording ? QJsonValue(QJsonValue::Null) : QJsonValue(now.recordPath);
        emitEvent(QStringLiteral("RecordStateChanged"), Outputs, e);
    } else if (now.recordPaused != was.recordPaused) {
        QJsonObject e = outputEvent(true);
        e[QStringLiteral("outputState")] = now.recordPaused ? QStringLiteral("OBS_WEBSOCKET_OUTPUT_PAUSED")
                                                            : QStringLiteral("OBS_WEBSOCKET_OUTPUT_RESUMED");
        e[QStringLiteral("outputPath")] = QJsonValue(QJsonValue::Null);
        emitEvent(QStringLiteral("RecordStateChanged"), Outputs, e);
    }
    if (now.virtualCamera != was.virtualCamera)
        emitEvent(QStringLiteral("VirtualcamStateChanged"), Outputs, outputEvent(now.virtualCamera));
    if (now.replay != was.replay)
        emitEvent(QStringLiteral("ReplayBufferStateChanged"), Outputs, outputEvent(now.replay));
    for (auto it = now.saved.begin(); it != now.saved.end(); ++it)
        if (was.saved.value(it.key()) != it.value())
            emitEvent(QStringLiteral("ReplayBufferSaved"), Outputs, QJsonObject{{QStringLiteral("savedReplayPath"), it.value()}});

    m_last = now;
}

/* InputVolumeMeters (high volume, asked for by bit 16): about every 50 ms,
 * the peak of each channel as [magnitude, peak, input peak] per audio
 * channel, as multipliers. */
void RemoteServer::sendMeters()
{
    if (!anyIdentified(InputVolumeMeters))
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastMeters < 45)
        return;
    m_lastMeters = now;
    OutputController *outputs = OutputController::instance();
    EngineController *engine = EngineController::instance();
    if (!outputs || !engine)
        return;
    const QVariantMap levels = outputs->levels();
    QJsonArray inputs;
    for (const QVariant &v : engine->allSources()) {
        const QVariantMap source = v.toMap();
        const QVariantList level = levels.value(source.value(QStringLiteral("source")).toString()).toList();
        if (level.isEmpty())
            continue;
        QJsonArray channels;
        for (const QVariant &db : level) {
            const double mul = db_to_mul(db.toDouble());
            channels.append(QJsonArray{mul, mul, mul});
        }
        QJsonObject input = input_ref(source);
        input[QStringLiteral("inputLevelsMul")] = channels;
        inputs.append(input);
    }
    emitEvent(QStringLiteral("InputVolumeMeters"), InputVolumeMeters, QJsonObject{{QStringLiteral("inputs"), inputs}});
}
