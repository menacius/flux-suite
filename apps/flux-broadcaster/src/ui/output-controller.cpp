#include "output-controller.h"

#include "../engine/motion/titles-audio.h"

#include "engine-controller.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

#include <windows.h>

#include <dpapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace flux::broadcaster;
using media::OutputKind;

namespace {

QString protect(const QString &text)
{
    if (text.isEmpty())
        return {};
    QByteArray plain = text.toUtf8();
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE *>(plain.data())};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Flux Broadcaster stream key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    const QByteArray sealed(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return QString::fromLatin1(sealed.toBase64());
}

QString unprotect(const QString &base64)
{
    if (base64.isEmpty())
        return {};
    QByteArray sealed = QByteArray::fromBase64(base64.toLatin1());
    DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE *>(sealed.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    const QString text = QString::fromUtf8(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return text;
}

QString clock_text(double seconds)
{
    const qint64 total = qint64(std::max(0.0, seconds));
    return QStringLiteral("%1:%2:%3")
        .arg(total / 3600, 2, 10, QLatin1Char('0'))
        .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(total % 60, 2, 10, QLatin1Char('0'));
}

double to_db(float linear)
{
    return linear > 0.0000316f ? 20.0 * std::log10(double(linear)) : -90.0;
}

QString kind_label(const QString &kind)
{
    if (kind == QLatin1String("desktop"))
        return OutputController::tr("Desktop audio");
    if (kind == QLatin1String("tone"))
        return OutputController::tr("Test tone");
    if (kind == QLatin1String("titles"))
        return OutputController::tr("Flux Motion titles");
    return OutputController::tr("Microphone");
}

OutputKind output_kind(const QString &kind)
{
    if (kind == QLatin1String("record"))
        return OutputKind::Record;
    if (kind == QLatin1String("replay"))
        return OutputKind::Replay;
    return OutputKind::Stream;
}

media::VideoFeed parse_feed(const QString &text)
{
    media::VideoFeed feed;
    const QStringList parts = text.split(QLatin1Char(':'));
    if (parts.size() == 2) {
        feed.kind = parts[0] == QLatin1String("source") ? media::VideoFeed::Kind::Source
                                                         : media::VideoFeed::Kind::Canvas;
        feed.id = parts[1].toULongLong();
    }
    return feed;
}

QString encode_letter(int index)
{
    return index >= 0 && index < 26 ? QString(QChar(u'A' + index)) : QString::number(index + 1);
}

} // namespace

OutputController *OutputController::create(QQmlEngine *, QJSEngine *)
{
    return new OutputController();
}

OutputController::OutputController(QObject *parent) : QObject(parent)
{
    std::string problem;
    m_encoderAvailable = media::NvencEncoder::available(&problem);
    m_encoderProblem = QString::fromStdString(problem);
    m_manager = std::make_unique<media::OutputManager>(*EngineController::engine());

    m_defaultFolder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    load();
    applyChannels();

    m_statusTimer.setInterval(250);
    connect(&m_statusTimer, &QTimer::timeout, this, &OutputController::pollStatus);
    m_statusTimer.start();

    m_levelTimer.setInterval(33);
    connect(&m_levelTimer, &QTimer::timeout, this, &OutputController::updateLevels);
    m_levelTimer.start();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(500);
    connect(&m_saveTimer, &QTimer::timeout, this, &OutputController::save);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (m_saveTimer.isActive())
            save();
        m_manager->stopAll();
    });

    /* Development hooks.
     * FLUX_BROADCASTER_TEST_OUTPUT="<what>;<start s>;<length s>[;quit]" starts
     * outputs, stops them after the length and optionally quits; <what> is a
     * comma list of output ids or kinds (stream, record, replay), or "all".
     * FLUX_BROADCASTER_TEST_REPLAY_SAVE_AT=<s> saves every replay buffer then. */
    const QStringList test = qEnvironmentVariable("FLUX_BROADCASTER_TEST_OUTPUT").split(QLatin1Char(';'));
    if (test.size() >= 3) {
        const QStringList what = test[0].split(QLatin1Char(','));
        const int start = int(test[1].toDouble() * 1000);
        const int length = int(test[2].toDouble() * 1000);
        const bool quit = test.size() >= 4 && test[3] == QLatin1String("quit");
        QTimer::singleShot(start, this, [this, what] {
            for (Output &output : m_outputs)
                if (what.contains(QLatin1String("all")) || what.contains(output.id) || what.contains(output.kind))
                    if (!m_manager->active(output.id.toStdString()))
                        startOutput(output);
            emit statusChanged();
        });
        QTimer::singleShot(start + length, this, [this, quit] {
            stopAll();
            if (quit)
                QCoreApplication::quit();
        });
    }
    bool ok = false;
    const double replayAt = qEnvironmentVariable("FLUX_BROADCASTER_TEST_REPLAY_SAVE_AT").toDouble(&ok);
    if (ok)
        QTimer::singleShot(int(replayAt * 1000), this, [this] {
            for (const Output &output : m_outputs)
                if (output.kind == QLatin1String("replay"))
                    saveReplay(output.id);
        });
}

OutputController::~OutputController()
{
    /* FLUX_BROADCASTER_AUDIO_STATS=1: timing of each audio input, for tests. */
    if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_AUDIO_STATS") == 1) {
        for (const Channel &channel : m_channels) {
            if (!channel.input)
                continue;
            const media::AudioInputStats st = channel.input->stats();
            const double span = st.lastTime - st.firstTime;
            const double ppm = span > 0 ? 1e6 * (double(st.inserted) - double(st.removed)) / (span * media::kAudioRate) : 0;
            std::fprintf(stderr,
                         "[audio] %s: %llu samples over %.1f s (%.1f Hz), +%llu/-%llu corrections (%.0f ppm), %llu resyncs, max error %.1f ms, status %s\n",
                         qPrintable(channel.name), (unsigned long long)st.frames, span, span > 0 ? st.frames / span : 0.0,
                         (unsigned long long)st.inserted, (unsigned long long)st.removed, ppm,
                         (unsigned long long)st.resyncs, st.maxError * 1000.0, channel.input->status().c_str());
        }
    }
    if (m_saveTimer.isActive())
        save();
    m_manager.reset();
}

/* ---- settings file ---- */

QString OutputController::settingsPath() const
{
    const QString override = qEnvironmentVariable("FLUX_BROADCASTER_OUTPUTS");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/outputs.json");
}

OutputController::Output OutputController::makeOutput(const QString &kind)
{
    Output output;
    output.id = QStringLiteral("out%1").arg(m_nextOutput++);
    output.kind = kind;
    output.folder = m_defaultFolder;
    if (kind == QLatin1String("record")) {
        output.name = tr("Recording");
        output.goLive = false;
    } else if (kind == QLatin1String("replay")) {
        output.name = tr("Replay buffer");
        output.goLive = false;
    } else {
        output.kind = QStringLiteral("stream");
        output.name = tr("Stream");
    }
    return output;
}

void OutputController::loadVersion1(const QJsonObject &root)
{
    /* One stream and one recording sharing the encoder settings. */
    const QJsonObject video = root.value(QStringLiteral("video")).toObject();
    const QJsonObject audio = root.value(QStringLiteral("audio")).toObject();
    const auto apply = [&](Output &output) {
        output.codec = video.value(QStringLiteral("codec")).toString(output.codec);
        output.rateControl = video.value(QStringLiteral("rateControl")).toString(output.rateControl);
        output.bitrate = video.value(QStringLiteral("bitrate")).toInt(output.bitrate);
        output.cq = video.value(QStringLiteral("cq")).toInt(output.cq);
        output.preset = video.value(QStringLiteral("preset")).toInt(output.preset);
        output.keyframeSeconds = video.value(QStringLiteral("keyframeSeconds")).toDouble(output.keyframeSeconds);
        output.audioBitrate = audio.value(QStringLiteral("bitrate")).toInt(output.audioBitrate);
    };
    Output stream = makeOutput(QStringLiteral("stream"));
    const QJsonObject s = root.value(QStringLiteral("stream")).toObject();
    stream.server = s.value(QStringLiteral("server")).toString();
    stream.secret = unprotect(s.value(QStringLiteral("keyProtected")).toString());
    if (stream.secret.isEmpty())
        stream.secret = s.value(QStringLiteral("key")).toString();
    stream.protocol = stream.server.startsWith(QLatin1String("srt://")) ? QStringLiteral("srt") : QStringLiteral("rtmp");
    apply(stream);
    Output record = makeOutput(QStringLiteral("record"));
    const QJsonObject r = root.value(QStringLiteral("record")).toObject();
    record.folder = r.value(QStringLiteral("folder")).toString(record.folder);
    record.format = r.value(QStringLiteral("format")).toString(record.format);
    apply(record);
    m_outputs = {stream, record};
}

void OutputController::load()
{
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly)) {
        /* First run: what a streamer usually wants. */
        m_outputs.push_back(makeOutput(QStringLiteral("stream")));
        m_outputs.push_back(makeOutput(QStringLiteral("record")));
        m_channels.push_back({QStringLiteral("ch%1").arg(m_nextChannel++), QStringLiteral("desktop"), {}, kind_label(QStringLiteral("desktop"))});
        m_channels.push_back({QStringLiteral("ch%1").arg(m_nextChannel++), QStringLiteral("input"), {}, kind_label(QStringLiteral("input"))});
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("format")).toInt(1) < 2) {
        loadVersion1(root);
    } else {
        for (const QJsonValue &value : root.value(QStringLiteral("outputs")).toArray()) {
            const QJsonObject o = value.toObject();
            Output output = makeOutput(o.value(QStringLiteral("kind")).toString());
            const QString id = o.value(QStringLiteral("id")).toString();
            if (!id.isEmpty() && !find(id))
                output.id = id;
            output.name = o.value(QStringLiteral("name")).toString(output.name);
            output.goLive = o.value(QStringLiteral("goLive")).toBool(output.goLive);
            output.protocol = o.value(QStringLiteral("protocol")).toString(output.protocol);
            output.server = o.value(QStringLiteral("server")).toString();
            output.secret = unprotect(o.value(QStringLiteral("keyProtected")).toString());
            if (output.secret.isEmpty())
                output.secret = o.value(QStringLiteral("key")).toString(); /* plain, for test setups */
            output.folder = o.value(QStringLiteral("folder")).toString(output.folder);
            output.format = o.value(QStringLiteral("format")).toString(output.format);
            output.replaySeconds = o.value(QStringLiteral("replaySeconds")).toDouble(output.replaySeconds);
            output.feed = o.value(QStringLiteral("feed")).toString(output.feed);
            output.width = o.value(QStringLiteral("width")).toInt(0);
            output.height = o.value(QStringLiteral("height")).toInt(0);
            output.codec = o.value(QStringLiteral("codec")).toString(output.codec);
            output.color = o.value(QStringLiteral("color")).toString(output.color);
            output.rateControl = o.value(QStringLiteral("rateControl")).toString(output.rateControl);
            output.bitrate = o.value(QStringLiteral("bitrate")).toInt(output.bitrate);
            output.cq = o.value(QStringLiteral("cq")).toInt(output.cq);
            output.preset = o.value(QStringLiteral("preset")).toInt(output.preset);
            output.keyframeSeconds = o.value(QStringLiteral("keyframeSeconds")).toDouble(output.keyframeSeconds);
            output.audioBitrate = o.value(QStringLiteral("audioBitrate")).toInt(output.audioBitrate);
            m_outputs.push_back(std::move(output));
        }
    }
    for (const Output &output : m_outputs)
        if (output.id.startsWith(QLatin1String("out")))
            m_nextOutput = std::max(m_nextOutput, output.id.mid(3).toInt() + 1);

    const QJsonObject audio = root.value(QStringLiteral("audio")).toObject();
    for (const QJsonValue &value : audio.value(QStringLiteral("channels")).toArray()) {
        const QJsonObject object = value.toObject();
        Channel channel;
        channel.id = QStringLiteral("ch%1").arg(m_nextChannel++);
        channel.kind = object.value(QStringLiteral("kind")).toString(QStringLiteral("input"));
        channel.device = object.value(QStringLiteral("device")).toString();
        channel.name = object.value(QStringLiteral("name")).toString(kind_label(channel.kind));
        channel.volumeDb = object.value(QStringLiteral("volumeDb")).toDouble(0);
        channel.muted = object.value(QStringLiteral("muted")).toBool(false);
        m_channels.push_back(std::move(channel));
    }
}

void OutputController::save()
{
    QJsonArray outputs;
    for (const Output &o : m_outputs) {
        outputs.append(QJsonObject{
            {QStringLiteral("id"), o.id},
            {QStringLiteral("name"), o.name},
            {QStringLiteral("kind"), o.kind},
            {QStringLiteral("goLive"), o.goLive},
            {QStringLiteral("protocol"), o.protocol},
            {QStringLiteral("server"), o.server},
            {QStringLiteral("keyProtected"), protect(o.secret)},
            {QStringLiteral("folder"), o.folder},
            {QStringLiteral("format"), o.format},
            {QStringLiteral("replaySeconds"), o.replaySeconds},
            {QStringLiteral("feed"), o.feed},
            {QStringLiteral("width"), o.width},
            {QStringLiteral("height"), o.height},
            {QStringLiteral("codec"), o.codec},
            {QStringLiteral("color"), o.color},
            {QStringLiteral("rateControl"), o.rateControl},
            {QStringLiteral("bitrate"), o.bitrate},
            {QStringLiteral("cq"), o.cq},
            {QStringLiteral("preset"), o.preset},
            {QStringLiteral("keyframeSeconds"), o.keyframeSeconds},
            {QStringLiteral("audioBitrate"), o.audioBitrate},
        });
    }
    QJsonArray channels;
    for (const Channel &channel : m_channels)
        channels.append(QJsonObject{{QStringLiteral("kind"), channel.kind},
                                    {QStringLiteral("device"), channel.device},
                                    {QStringLiteral("name"), channel.name},
                                    {QStringLiteral("volumeDb"), channel.volumeDb},
                                    {QStringLiteral("muted"), channel.muted}});
    const QJsonObject root{
        {QStringLiteral("format"), 2},
        {QStringLiteral("outputs"), outputs},
        {QStringLiteral("audio"), QJsonObject{{QStringLiteral("channels"), channels}}},
    };

    const QString path = settingsPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

void OutputController::scheduleSave()
{
    m_saveTimer.start();
}

void OutputController::setError(const QString &error)
{
    /* Also on stderr, so unattended test runs show why an output failed. */
    if (!error.isEmpty())
        std::fprintf(stderr, "[outputs] %s\n", error.toUtf8().constData());
    m_lastError = error;
    emit lastErrorChanged();
}

/* ---- outputs ---- */

OutputController::Output *OutputController::find(const QString &id)
{
    for (Output &output : m_outputs)
        if (output.id == id)
            return &output;
    return nullptr;
}

const OutputController::Output *OutputController::find(const QString &id) const
{
    for (const Output &output : m_outputs)
        if (output.id == id)
            return &output;
    return nullptr;
}

QString OutputController::targetText(const Output &o) const
{
    if (o.kind == QLatin1String("stream"))
        return o.server.isEmpty() ? tr("No server set") : o.server; /* never the key */
    if (o.kind == QLatin1String("record") && !o.path.isEmpty() && m_manager->active(o.id.toStdString()))
        return QFileInfo(o.path).fileName();
    return QDir::toNativeSeparators(o.folder);
}

QVariantList OutputController::outputs() const
{
    EngineController *engine = EngineController::instance();
    QVariantList list;
    for (const Output &o : m_outputs) {
        list.append(QVariantMap{
            {QStringLiteral("id"), o.id},
            {QStringLiteral("name"), o.name},
            {QStringLiteral("kind"), o.kind},
            {QStringLiteral("goLive"), o.goLive},
            {QStringLiteral("protocol"), o.protocol},
            {QStringLiteral("server"), o.server},
            {QStringLiteral("hasKey"), !o.secret.isEmpty()},
            {QStringLiteral("folder"), o.folder},
            {QStringLiteral("format"), o.format},
            {QStringLiteral("replaySeconds"), o.replaySeconds},
            {QStringLiteral("feed"), o.feed},
            {QStringLiteral("feedLabel"), engine ? engine->feedLabel(o.feed) : o.feed},
            {QStringLiteral("width"), o.width},
            {QStringLiteral("height"), o.height},
            {QStringLiteral("codec"), o.codec},
            {QStringLiteral("color"), o.color},
            {QStringLiteral("rateControl"), o.rateControl},
            {QStringLiteral("bitrate"), o.bitrate},
            {QStringLiteral("cq"), o.cq},
            {QStringLiteral("preset"), o.preset},
            {QStringLiteral("keyframeSeconds"), o.keyframeSeconds},
            {QStringLiteral("audioBitrate"), o.audioBitrate},
            {QStringLiteral("target"), targetText(o)},
        });
    }
    return list;
}

QString OutputController::stateName(const media::OutputStatus &status) const
{
    if (!status.active)
        return QStringLiteral("off");
    switch (status.stats.state) {
    case media::MuxerState::Connecting: return QStringLiteral("connecting");
    case media::MuxerState::Active: return QStringLiteral("live");
    case media::MuxerState::Reconnecting: return QStringLiteral("reconnecting");
    case media::MuxerState::Failed: return QStringLiteral("failed");
    case media::MuxerState::Stopped: return QStringLiteral("off");
    }
    return QStringLiteral("off");
}

QVariantMap OutputController::status() const
{
    const std::vector<media::EncodeInfo> encodes = m_manager->encodes();
    QVariantMap all;
    for (const Output &o : m_outputs) {
        const media::OutputStatus status = m_manager->status(o.id.toStdString());
        const media::MuxerStats &stats = status.stats;
        QVariantMap map;
        map[QStringLiteral("state")] = stateName(status);
        map[QStringLiteral("time")] = clock_text(status.kind == OutputKind::Replay
                                                     ? stats.seconds
                                                     : (status.active ? stats.seconds : 0));
        map[QStringLiteral("seconds")] = stats.seconds;
        map[QStringLiteral("kbps")] = qRound(stats.kbps);
        map[QStringLiteral("frames")] = qulonglong(stats.frames);
        map[QStringLiteral("dropped")] = qulonglong(stats.droppedFrames);
        const double total = double(stats.frames + stats.droppedFrames);
        map[QStringLiteral("droppedPercent")] = total > 0 ? 100.0 * double(stats.droppedFrames) / total : 0.0;
        map[QStringLiteral("reconnects")] = stats.reconnects;
        map[QStringLiteral("megabytes")] = double(stats.bytes) / (1024.0 * 1024.0);
        map[QStringLiteral("error")] = QString::fromStdString(stats.error);
        map[QStringLiteral("target")] = targetText(o);
        map[QStringLiteral("lastSaved")] = QFileInfo(QString::fromStdString(status.lastSaved)).fileName();
        if (status.encode >= 0 && status.encode < int(encodes.size())) {
            const media::EncodeInfo &encode = encodes[std::size_t(status.encode)];
            map[QStringLiteral("encode")] = encode_letter(status.encode);
            map[QStringLiteral("encodeLabel")] = QString::fromStdString(encode.label);
            map[QStringLiteral("shared")] = int(encode.outputs.size());
        } else {
            map[QStringLiteral("encode")] = QString();
            map[QStringLiteral("shared")] = 0;
        }
        all[o.id] = map;
    }
    return all;
}

QVariantList OutputController::encodes() const
{
    EngineController *engine = EngineController::instance();
    QVariantList list;
    const std::vector<media::EncodeInfo> encodes = m_manager->encodes();
    for (std::size_t i = 0; i < encodes.size(); ++i) {
        const media::EncodeInfo &encode = encodes[i];
        QStringList names;
        for (const std::string &id : encode.outputs)
            if (const Output *o = find(QString::fromStdString(id)))
                names << o->name;
        const QString feed = (encode.feed.kind == media::VideoFeed::Kind::Source ? QStringLiteral("source:")
                                                                                   : QStringLiteral("canvas:")) +
                             QString::number(encode.feed.id);
        list.append(QVariantMap{
            {QStringLiteral("letter"), encode_letter(int(i))},
            {QStringLiteral("label"), QString::fromStdString(encode.label)},
            {QStringLiteral("feedLabel"), engine ? engine->feedLabel(feed) : feed},
            {QStringLiteral("outputs"), names.join(QStringLiteral(", "))},
            {QStringLiteral("encodeMs"), encode.stats.encodeMs},
            {QStringLiteral("skipped"), qulonglong(encode.stats.skipped)},
        });
    }
    return list;
}

bool OutputController::streaming() const
{
    return std::any_of(m_outputs.begin(), m_outputs.end(), [this](const Output &o) {
        return o.kind == QLatin1String("stream") && m_manager->active(o.id.toStdString());
    });
}

bool OutputController::recording() const
{
    return std::any_of(m_outputs.begin(), m_outputs.end(), [this](const Output &o) {
        return o.kind == QLatin1String("record") && m_manager->active(o.id.toStdString());
    });
}

bool OutputController::live() const
{
    return std::any_of(m_outputs.begin(), m_outputs.end(), [this](const Output &o) {
        return o.goLive && m_manager->active(o.id.toStdString());
    });
}

QString OutputController::liveTime() const
{
    double seconds = 0;
    for (const Output &o : m_outputs)
        if (o.goLive) {
            const media::OutputStatus status = m_manager->status(o.id.toStdString());
            if (status.active)
                seconds = std::max(seconds, status.stats.seconds);
        }
    return clock_text(seconds);
}

void OutputController::pollStatus()
{
    for (Output &o : m_outputs) {
        const media::OutputStatus status = m_manager->status(o.id.toStdString());
        if (!status.active)
            continue;
        /* Surface new output errors once. */
        const QString error = QString::fromStdString(status.stats.error);
        if (!error.isEmpty() && error != o.lastError) {
            o.lastError = error;
            setError(o.name + QStringLiteral(": ") + error);
        }
        /* A recording that failed is over. */
        if (status.stats.state == media::MuxerState::Failed && o.kind != QLatin1String("replay"))
            m_manager->stop(o.id.toStdString());
    }
    emit statusChanged();
}

QString OutputController::addOutput(const QString &kind)
{
    Output output = makeOutput(kind);
    /* A new output starts with the first output's encoder settings, so it
     * shares that encode until changed. */
    if (!m_outputs.empty()) {
        const Output &first = m_outputs.front();
        output.feed = first.feed;
        output.width = first.width;
        output.height = first.height;
        output.codec = first.codec;
        output.color = first.color;
        output.rateControl = first.rateControl;
        output.bitrate = first.bitrate;
        output.cq = first.cq;
        output.preset = first.preset;
        output.keyframeSeconds = first.keyframeSeconds;
        output.audioBitrate = first.audioBitrate;
    }
    const QString id = output.id;
    m_outputs.push_back(std::move(output));
    scheduleSave();
    emit outputsChanged();
    emit statusChanged();
    return id;
}

void OutputController::removeOutput(const QString &id)
{
    m_manager->stop(id.toStdString());
    std::erase_if(m_outputs, [&](const Output &o) { return o.id == id; });
    scheduleSave();
    emit outputsChanged();
    emit statusChanged();
}

bool OutputController::startOutput(Output &o)
{
    if (!m_encoderAvailable) {
        setError(m_encoderProblem);
        return false;
    }
    media::OutputConfig config;
    config.kind = output_kind(o.kind);
    media::VideoEncoderSettings &v = config.video;
    v.feed = parse_feed(o.feed);
    v.width = std::uint32_t(std::max(0, o.width));
    v.height = std::uint32_t(std::max(0, o.height));
    v.codec = o.codec.toStdString();
    v.color = media::video_color_from_id(o.color.toStdString());
    v.rateControl = o.rateControl.toStdString();
    v.bitrateKbps = std::uint32_t(std::clamp(o.bitrate, 500, 200000));
    v.cq = std::uint32_t(std::clamp(o.cq, 1, 51));
    v.preset = std::clamp(o.preset, 1, 7);
    v.keyframeSeconds = std::clamp(o.keyframeSeconds, 0.5, 10.0);
    config.audioBitrateKbps = std::uint32_t(std::clamp(o.audioBitrate, 64, 320));
    config.replaySeconds = o.replaySeconds;

    if (o.kind == QLatin1String("stream")) {
        QString server = o.server.trimmed();
        const QString key = o.secret.trimmed();
        if (server.isEmpty()) {
            setError(tr("%1: set the server in the output's settings first.").arg(o.name));
            return false;
        }
        media::MuxerSettings &target = config.target;
        target.network = true;
        if (o.protocol == QLatin1String("srt")) {
            /* The key, when set, is the stream id the server expects. */
            QUrl url(server);
            if (!key.isEmpty()) {
                QUrlQuery query(url);
                query.removeQueryItem(QStringLiteral("streamid"));
                query.addQueryItem(QStringLiteral("streamid"), key);
                url.setQuery(query);
            }
            target.url = url.toString(QUrl::FullyEncoded).toStdString();
            target.format = "mpegts";
        } else if (o.protocol == QLatin1String("whip")) {
            target.url = server.toStdString();
            target.format = "whip";
            if (!key.isEmpty())
                target.options["authorization"] = key.toStdString();
            config.audioCodec = "opus"; /* WebRTC carries Opus, not AAC */
            v.keyframeSeconds = std::min(v.keyframeSeconds, 2.0);
        } else {
            if (key.isEmpty()) {
                setError(tr("%1: set the stream key in the output's settings first.").arg(o.name));
                return false;
            }
            if (!server.endsWith(QLatin1Char('/')))
                server += QLatin1Char('/');
            target.url = (server + key).toStdString();
            target.format = "flv";
        }
    } else {
        if (!QDir().mkpath(o.folder)) {
            setError(tr("Cannot create the folder %1").arg(QDir::toNativeSeparators(o.folder)));
            return false;
        }
        if (o.kind == QLatin1String("record")) {
            const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
            const QString base = QStringLiteral("%1 %2").arg(o.name, stamp);
            media::MuxerSettings &target = config.target;
            if (o.format == QLatin1String("hls")) {
                /* A playlist and its segments in a folder of their own. */
                const QString folder = QDir(o.folder).filePath(base);
                QDir().mkpath(folder);
                o.path = QDir(folder).filePath(QStringLiteral("index.m3u8"));
                target.format = "hls";
                target.options["hls_time"] = "2";
                target.options["hls_list_size"] = "0";
                target.options["hls_segment_type"] = "mpegts";
            } else {
                const bool mp4 = o.format == QLatin1String("mp4");
                o.path = QDir(o.folder).filePath(base + (mp4 ? QStringLiteral(".mp4") : QStringLiteral(".mkv")));
                target.format = mp4 ? "mp4" : "matroska";
            }
            target.url = o.path.toUtf8().toStdString(); /* FFmpeg takes UTF-8 paths */
        }
    }

    std::string error;
    o.lastError.clear();
    if (!m_manager->start(o.id.toStdString(), config, error)) {
        setError(tr("%1 could not start: %2").arg(o.name, QString::fromStdString(error)));
        return false;
    }
    return true;
}

void OutputController::toggleOutput(const QString &id)
{
    Output *o = find(id);
    if (!o)
        return;
    if (m_manager->active(id.toStdString()))
        m_manager->stop(id.toStdString());
    else
        startOutput(*o);
    emit statusChanged();
}

void OutputController::toggleLive()
{
    if (live()) {
        for (const Output &o : m_outputs)
            if (o.goLive)
                m_manager->stop(o.id.toStdString());
    } else {
        bool any = false;
        for (Output &o : m_outputs)
            if (o.goLive) {
                any = true;
                if (!m_manager->active(o.id.toStdString()))
                    startOutput(o);
            }
        if (!any)
            setError(tr("No output is set to start with Go Live. Turn it on in an output's settings."));
    }
    emit statusChanged();
}

void OutputController::toggleKind(const QString &kind)
{
    const bool running = std::any_of(m_outputs.begin(), m_outputs.end(), [&](const Output &o) {
        return o.kind == kind && m_manager->active(o.id.toStdString());
    });
    for (Output &o : m_outputs) {
        if (o.kind != kind)
            continue;
        if (running)
            m_manager->stop(o.id.toStdString());
        else if (!m_manager->active(o.id.toStdString()))
            startOutput(o);
    }
    emit statusChanged();
}

void OutputController::stopAll()
{
    m_manager->stopAll();
    emit statusChanged();
}

void OutputController::saveReplay(const QString &id)
{
    const Output *o = find(id);
    if (!o)
        return;
    const bool mp4 = o->format == QLatin1String("mp4");
    const QString path = QDir(o->folder).filePath(
        QStringLiteral("%1 %2.%3")
            .arg(o->name, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")),
                 mp4 ? QStringLiteral("mp4") : QStringLiteral("mkv")));
    media::MuxerSettings target;
    target.url = path.toUtf8().toStdString();
    target.format = mp4 ? "mp4" : "matroska";
    std::string error;
    if (!m_manager->saveReplay(id.toStdString(), target, error))
        setError(tr("%1: %2").arg(o->name, QString::fromStdString(error)));
}

void OutputController::setOutputSetting(const QString &id, const QString &key, const QVariant &value)
{
    Output *o = find(id);
    if (!o)
        return;
    if (key == QLatin1String("name")) {
        if (!value.toString().trimmed().isEmpty())
            o->name = value.toString().trimmed();
    } else if (key == QLatin1String("goLive"))
        o->goLive = value.toBool();
    else if (key == QLatin1String("protocol"))
        o->protocol = value.toString();
    else if (key == QLatin1String("server"))
        o->server = value.toString().trimmed();
    else if (key == QLatin1String("folder"))
        o->folder = value.toUrl().isLocalFile() ? value.toUrl().toLocalFile() : value.toString();
    else if (key == QLatin1String("format"))
        o->format = value.toString();
    else if (key == QLatin1String("replaySeconds"))
        o->replaySeconds = std::clamp(value.toDouble(), 5.0, 600.0);
    else if (key == QLatin1String("feed"))
        o->feed = value.toString();
    else if (key == QLatin1String("size")) {
        /* "WxH", or "" for the feed's own size. */
        const QStringList parts = value.toString().split(QLatin1Char('x'));
        o->width = parts.size() == 2 ? parts[0].toInt() : 0;
        o->height = parts.size() == 2 ? parts[1].toInt() : 0;
    } else if (key == QLatin1String("codec")) {
        o->codec = value.toString();
        /* 10-bit and HDR need HEVC or AV1. */
        if (o->codec == QLatin1String("h264"))
            o->color = QStringLiteral("sdr");
    } else if (key == QLatin1String("color")) {
        o->color = value.toString();
        if (o->color != QLatin1String("sdr") && o->codec == QLatin1String("h264"))
            o->codec = QStringLiteral("hevc");
    }
    else if (key == QLatin1String("rateControl"))
        o->rateControl = value.toString();
    else if (key == QLatin1String("bitrate"))
        o->bitrate = value.toInt();
    else if (key == QLatin1String("cq"))
        o->cq = value.toInt();
    else if (key == QLatin1String("preset"))
        o->preset = value.toInt();
    else if (key == QLatin1String("keyframeSeconds"))
        o->keyframeSeconds = value.toDouble();
    else if (key == QLatin1String("audioBitrate"))
        o->audioBitrate = value.toInt();
    else
        return;
    scheduleSave();
    emit outputsChanged();
}

void OutputController::setOutputSecret(const QString &id, const QString &secret)
{
    if (Output *o = find(id)) {
        o->secret = secret.trimmed();
        scheduleSave();
        emit outputsChanged();
    }
}

void OutputController::openOutputFolder(const QString &id) const
{
    if (const Output *o = find(id))
        QDesktopServices::openUrl(QUrl::fromLocalFile(o->folder));
}

/* ---- audio ---- */

void OutputController::openInput(Channel &channel)
{
    if (channel.input)
        return;
    if (channel.kind == QLatin1String("tone")) {
        channel.input = std::make_shared<media::ToneInput>();
        return;
    }
    if (channel.kind == QLatin1String("titles")) {
        channel.input = engine::TitlesAudioInput::instance();
        return;
    }
    const auto kind = channel.kind == QLatin1String("desktop") ? media::AudioInputKind::OutputCapture
                                                                : media::AudioInputKind::InputCapture;
    channel.input = std::make_shared<media::WasapiInput>(kind, channel.device.toStdString());
}

void OutputController::applyChannels()
{
    std::vector<media::AudioChannel> mixerChannels;
    for (Channel &channel : m_channels) {
        openInput(channel);
        mixerChannels.push_back({channel.id.toStdString(), channel.input,
                                 float(std::pow(10.0, channel.volumeDb / 20.0)), channel.muted});
    }
    m_manager->mixer().setChannels(std::move(mixerChannels));
    emit channelsChanged();
}

QVariantList OutputController::audioDevices(const QString &kind) const
{
    QVariantList list;
    list.append(QVariantMap{{QStringLiteral("id"), QString()}, {QStringLiteral("name"), tr("Default device")}});
    for (const media::AudioDevice &device : media::list_audio_devices(kind == QLatin1String("desktop")))
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(device.id)},
                                {QStringLiteral("name"), QString::fromStdString(device.name)}});
    return list;
}

QVariantList OutputController::channels() const
{
    QVariantList list;
    for (const Channel &channel : m_channels)
        list.append(QVariantMap{{QStringLiteral("id"), channel.id},
                                {QStringLiteral("kind"), channel.kind},
                                {QStringLiteral("name"), channel.name},
                                {QStringLiteral("volumeDb"), channel.volumeDb},
                                {QStringLiteral("muted"), channel.muted}});
    return list;
}

QVariantMap OutputController::channelStatus() const
{
    QVariantMap map;
    for (const Channel &channel : m_channels)
        map[channel.id] = channel.input ? QString::fromStdString(channel.input->status()) : QString();
    return map;
}

void OutputController::addAudioChannel(const QString &kind, const QString &device, const QString &name)
{
    Channel channel;
    channel.id = QStringLiteral("ch%1").arg(m_nextChannel++);
    channel.kind = kind;
    channel.device = device;
    channel.name = name.isEmpty() ? kind_label(kind) : name;
    m_channels.push_back(std::move(channel));
    applyChannels();
    scheduleSave();
}

void OutputController::ensureTitlesChannel()
{
    for (const Channel &channel : m_channels)
        if (channel.kind == QLatin1String("titles"))
            return;
    addAudioChannel(QStringLiteral("titles"), {}, {});
}

void OutputController::removeAudioChannel(const QString &id)
{
    std::erase_if(m_channels, [&](const Channel &channel) { return channel.id == id; });
    applyChannels(); /* the mixer drops the input; the capture thread ends with it */
    scheduleSave();
}

void OutputController::setChannelVolume(const QString &id, double db)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.volumeDb = std::clamp(db, -60.0, 12.0);
        m_manager->mixer().setGain(id.toStdString(), float(std::pow(10.0, channel.volumeDb / 20.0)));
    }
    scheduleSave();
    emit channelsChanged();
}

void OutputController::setChannelMuted(const QString &id, bool muted)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.muted = muted;
        m_manager->mixer().setMuted(id.toStdString(), muted);
    }
    scheduleSave();
    emit channelsChanged();
}

void OutputController::updateLevels()
{
    QVariantMap levels;
    for (const auto &[id, level] : m_manager->mixer().takeLevels())
        levels[QString::fromStdString(id)] = QVariantList{to_db(level.peak[0]), to_db(level.peak[1])};
    const media::AudioLevels master = m_manager->mixer().takeMasterLevels();
    levels[QStringLiteral("master")] = QVariantList{to_db(master.peak[0]), to_db(master.peak[1])};
    m_levels = levels;
    emit levelsChanged();
}
