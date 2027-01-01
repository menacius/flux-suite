#include "output-controller.h"
#include "../engine/media/vst3-host.h"
#include "file-name.h"
#include "engine/media/remux.h"
#include "engine/media/connection-quality.h"
#include "language.h"
#include "engine/media/media-clock.h"

#include "engine-controller.h"
#include "app-settings.h"
#include "encoding-profile-store.h"
#include "workspace.h"
#include "engine/engine.h"

#include <QGuiApplication>
#include <QWindow>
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
#include <bit>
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

QString legacy_label(const QString &kind)
{
    if (kind == QLatin1String("desktop"))
        return OutputController::tr("Desktop audio");
    if (kind == QLatin1String("tone"))
        return OutputController::tr("Test tone");
    return OutputController::tr("Mic/Aux");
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

namespace {
OutputController *g_outputs = nullptr;
}

QString OutputController::protectSecret(const QString &text)
{
    return protect(text);
}

OutputController *OutputController::create(QQmlEngine *, QJSEngine *)
{
    return new OutputController();
}

OutputController *OutputController::instance()
{
    return g_outputs;
}

OutputController::OutputController(QObject *parent) : QObject(parent)
{
    g_outputs = this;
    m_manager = std::make_unique<media::OutputManager>(*EngineController::engine());

    m_defaultFolder = AppSettings::instance()->value(QStringLiteral("recordFolder")).toString();
    connect(AppSettings::instance(), &AppSettings::changed, this, [this] {
        m_defaultFolder = AppSettings::instance()->value(QStringLiteral("recordFolder")).toString();
    });
    /* Feed labels carry the canvas size: list the outputs again when it changes. */
    connect(EngineController::instance(), &EngineController::canvasesChanged, this, [this] {
        followCanvasRate();
        emit outputsChanged();
    });
    /* A profile edited or removed changes which one an output shows. */
    connect(EncodingProfiles::instance(), &EncodingProfiles::changed, this, &OutputController::outputsChanged);
    /* Sources with sound change with every scene edit: gather them once per turn. */
    m_channelTimer.setSingleShot(true);
    m_channelTimer.setInterval(0);
    connect(&m_channelTimer, &QTimer::timeout, this, &OutputController::applyChannels);
    connect(EngineController::instance(), &EngineController::audioSourcesChanged, &m_channelTimer,
            qOverload<>(&QTimer::start));
    load();
    m_manager->mixer().setMasterFilters(m_masterFilters);
    applyChannels();

    m_remuxPool.setMaxThreadCount(1);
    m_remuxTick.setInterval(200);
    connect(&m_remuxTick, &QTimer::timeout, this, &OutputController::remuxingChanged);
    m_statusTimer.setInterval(250);
    connect(&m_statusTimer, &QTimer::timeout, this, &OutputController::pollStatus);
    m_statusTimer.start();
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        keepVstStates();
        media::vst3_shutdown();
    });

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
                    if (output.enabled && !m_manager->active(output.id.toStdString()))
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
    if (g_outputs == this)
        g_outputs = nullptr;
    /* The files just finished may still be being remuxed. */
    m_remuxPool.waitForDone();
}

/* ---- settings file ---- */

QString OutputController::settingsPath() const
{
    /* The profile in use (FLUX_BROADCASTER_OUTPUTS pins one). */
    return Workspace::instance()->profilePath();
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
    stream.protocol = stream.server.startsWith(QLatin1String("srt://"))    ? QStringLiteral("srt")
                      : stream.server.startsWith(QLatin1String("rist://")) ? QStringLiteral("rist")
                                                                           : QStringLiteral("rtmp");
    apply(stream);
    Output record = makeOutput(QStringLiteral("record"));
    const QJsonObject r = root.value(QStringLiteral("record")).toObject();
    record.folder = r.value(QStringLiteral("folder")).toString(record.folder);
    record.format = r.value(QStringLiteral("format")).toString(record.format);
    apply(record);
    m_outputs = {stream, record};
}

void OutputController::load(bool switched)
{
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly)) {
        /* First run: what a streamer usually wants. */
        m_outputs.push_back(makeOutput(QStringLiteral("stream")));
        m_outputs.push_back(makeOutput(QStringLiteral("record")));
        /* Not for another new profile: the collection's sound is its own,
         * and a microphone must not come on by itself. */
        if (!switched)
            adoptLegacyChannels({}, true);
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
            output.enabled = o.value(QStringLiteral("enabled")).toBool(true);
            output.downstreamKeys = o.value(QStringLiteral("downstreamKeys")).toBool(true);
            output.hotkeys = o.value(QStringLiteral("hotkeys")).toObject().toVariantMap();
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
            output.encoder = o.value(QStringLiteral("encoder")).toString(output.encoder);
            output.gpu = o.value(QStringLiteral("gpu")).toString();
            /* Before several could be chosen: one, "audioTrack". */
            const int single = std::clamp(o.value(QStringLiteral("audioTrack")).toInt(1), 1, media::kAudioTracks);
            output.audioTracks = o.value(QStringLiteral("audioTracks")).toInt(1 << (single - 1)) &
                                 int(media::kAllAudioTracks);
            if (!output.audioTracks)
                output.audioTracks = 1;
            output.fileName = o.value(QStringLiteral("fileName")).toString();
            output.splitMinutes = std::max(0, o.value(QStringLiteral("splitMinutes")).toInt());
            output.splitMegabytes = std::max(0, o.value(QStringLiteral("splitMegabytes")).toInt());
            output.remux = o.value(QStringLiteral("remux")).toBool();
            output.delaySeconds = std::clamp(o.value(QStringLiteral("delaySeconds")).toInt(), 0, 900);
            output.profile = o.value(QStringLiteral("encodingProfile")).toString();
            m_outputs.push_back(std::move(output));
        }
    }
    for (const Output &output : m_outputs)
        if (output.id.startsWith(QLatin1String("out")))
            m_nextOutput = std::max(m_nextOutput, output.id.mid(3).toInt() + 1);

    const QJsonObject audio = root.value(QStringLiteral("audio")).toObject();
    adoptLegacyChannels(audio.value(QStringLiteral("channels")).toArray(), false);
    /* Profiles from before several devices kept one, "monitorDevice". */
    std::vector<Monitor> kept;
    for (const QJsonValue &value : audio.value(QStringLiteral("monitors")).toArray()) {
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        if (!id.isEmpty() && kept.size() < std::size_t(media::kMonitorBuses))
            kept.push_back({id, object.value(QStringLiteral("name")).toString(),
                            object.value(QStringLiteral("device")).toString()});
    }
    if (kept.empty())
        kept.push_back({QStringLiteral("mon1"), QString(),
                        audio.value(QStringLiteral("monitorDevice")).toString()});
    m_monitors = std::move(kept);
    m_monitorMaster = audio.value(QStringLiteral("monitorMaster")).toBool(false);
    m_virtualCameraOutput = audio.value(QStringLiteral("virtualCameraOutput")).toString();
    m_monitorPreview = audio.value(QStringLiteral("monitorPreview")).toBool(false);
    m_masterVolumeDb = std::clamp(audio.value(QStringLiteral("masterVolumeDb")).toDouble(0.0), -60.0, 12.0);
    m_masterFilters = audio_filters_from_json(audio.value(QStringLiteral("masterFilters")).toArray());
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
            {QStringLiteral("enabled"), o.enabled},
            {QStringLiteral("downstreamKeys"), o.downstreamKeys},
            {QStringLiteral("hotkeys"), QJsonObject::fromVariantMap(o.hotkeys)},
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
            {QStringLiteral("audioTracks"), o.audioTracks},
            {QStringLiteral("fileName"), o.fileName},
            {QStringLiteral("splitMinutes"), o.splitMinutes},
            {QStringLiteral("splitMegabytes"), o.splitMegabytes},
            {QStringLiteral("remux"), o.remux},
            {QStringLiteral("delaySeconds"), o.delaySeconds},
            {QStringLiteral("encodingProfile"), o.profile},
            {QStringLiteral("encoder"), o.encoder},
            {QStringLiteral("gpu"), o.gpu},
        });
    }
    QJsonArray monitors;
    for (const Monitor &monitor : m_monitors)
        monitors.append(QJsonObject{{QStringLiteral("id"), monitor.id},
                                    {QStringLiteral("name"), monitor.name},
                                    {QStringLiteral("device"), monitor.device}});
    /* Format 3: the audio channels are sources of the scene collection. */
    QJsonObject root{
        {QStringLiteral("format"), 3},
        {QStringLiteral("outputs"), outputs},
        {QStringLiteral("audio"), QJsonObject{{QStringLiteral("monitorDevice"), monitorDevice()},
                                              {QStringLiteral("monitors"), monitors},
                                              {QStringLiteral("monitorMaster"), m_monitorMaster},
                                              {QStringLiteral("virtualCameraOutput"), m_virtualCameraOutput},
                                              {QStringLiteral("masterVolumeDb"), m_masterVolumeDb},
                                              {QStringLiteral("masterFilters"), audio_filters_to_json(m_masterFilters)},
                                              {QStringLiteral("monitorPreview"), m_monitorPreview}}},
    };

    const QString path = settingsPath();
    /* The profile also holds the video, which is not the outputs' to write. */
    {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly)) {
            const QJsonObject old = QJsonDocument::fromJson(existing.readAll()).object();
            for (auto it = old.begin(); it != old.end(); ++it)
                if (!root.contains(it.key()))
                    root.insert(it.key(), it.value());
        }
    }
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
    m_lastError = flux::broadcaster::ui::engineText(error);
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
    const std::vector<media::EncodingProfile> profiles = EncodingProfiles::instance()->all();
    for (const Output &o : m_outputs) {
        list.append(QVariantMap{
            {QStringLiteral("id"), o.id},
            {QStringLiteral("name"), o.name},
            {QStringLiteral("kind"), o.kind},
            {QStringLiteral("goLive"), o.goLive},
            {QStringLiteral("enabled"), o.enabled},
            {QStringLiteral("downstreamKeys"), o.downstreamKeys},
            {QStringLiteral("hotkeys"), o.hotkeys},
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
            {QStringLiteral("audioTracks"), o.audioTracks},
            {QStringLiteral("fileName"), o.fileName},
            {QStringLiteral("splitMinutes"), o.splitMinutes},
            {QStringLiteral("splitMegabytes"), o.splitMegabytes},
            {QStringLiteral("remux"), o.remux},
            {QStringLiteral("delaySeconds"), o.delaySeconds},
            {QStringLiteral("profile"), profileOf(o, profiles)},
            {QStringLiteral("encoder"), o.encoder},
            {QStringLiteral("gpu"), o.gpu},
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
    case media::MuxerState::Active: return status.paused ? QStringLiteral("paused") : QStringLiteral("live");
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
        map[QStringLiteral("time")] = clock_text(status.active ? runningSeconds(o.id) - status.pausedSeconds : 0);
        const auto run = m_runs.find(o.id);
        const bool watched = status.active && run != m_runs.end();
        map[QStringLiteral("quality")] = watched ? run->second.quality : -1;
        map[QStringLiteral("congestion")] = watched ? qRound(100.0 * run->second.congestion) : 0;
        map[QStringLiteral("seconds")] = stats.seconds;
        map[QStringLiteral("kbps")] = qRound(stats.kbps);
        map[QStringLiteral("frames")] = qulonglong(stats.frames);
        map[QStringLiteral("dropped")] = qulonglong(stats.droppedFrames);
        map[QStringLiteral("repeated")] = qulonglong(status.repeated);
        const double total = double(stats.frames + stats.droppedFrames);
        map[QStringLiteral("droppedPercent")] = total > 0 ? 100.0 * double(stats.droppedFrames) / total : 0.0;
        map[QStringLiteral("reconnects")] = stats.reconnects;
        map[QStringLiteral("megabytes")] = double(stats.bytes) / (1024.0 * 1024.0);
        map[QStringLiteral("error")] = flux::broadcaster::ui::engineText(QString::fromStdString(stats.error));
        map[QStringLiteral("target")] = targetText(o);
        map[QStringLiteral("lastSaved")] = QFileInfo(QString::fromStdString(status.lastSaved)).fileName();
        map[QStringLiteral("delayLeft")] = status.active ? int(std::ceil(stats.delayLeft)) : 0;
        /* What the output carries: its first track's loudness (EBU R 128). */
        const media::Loudness loud =
            m_manager->mixer().loudness(std::countr_zero(unsigned(o.audioTracks ? o.audioTracks : 1)));
        map[QStringLiteral("lufsShort")] = loud.shortTerm;
        map[QStringLiteral("lufsIntegrated")] = loud.integrated;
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
        QString feedLabel = engine ? engine->feedLabel(feed) : feed;
        if (encode.feed.clean)
            feedLabel += tr(" (clean)");
        list.append(QVariantMap{
            {QStringLiteral("letter"), encode_letter(int(i))},
            {QStringLiteral("label"), QString::fromStdString(encode.label)},
            {QStringLiteral("feedLabel"), feedLabel},
            {QStringLiteral("outputs"), names.join(QStringLiteral(", "))},
            {QStringLiteral("encodeMs"), encode.stats.encodeMs},
            /* Pictures that did not reach the outputs, whatever held them up. */
            {QStringLiteral("skipped"), qulonglong(std::max(encode.stats.skipped, encode.stats.repeated))},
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

bool OutputController::virtualCamera() const
{
    return m_manager->virtualCameraActive();
}

void OutputController::setVirtualCamera(bool on)
{
    if (on) {
        std::string error;
        if (!m_manager->startVirtualCamera(error))
            setError(tr("The virtual camera could not start: %1")
                         .arg(flux::broadcaster::ui::engineText(QString::fromStdString(error))));
    } else {
        m_manager->stopVirtualCamera();
    }
    emit statusChanged();
}

bool OutputController::recordingPaused() const
{
    bool any = false;
    for (const Output &o : m_outputs) {
        if (o.kind != QLatin1String("record"))
            continue;
        const media::OutputStatus status = m_manager->status(o.id.toStdString());
        if (!status.active)
            continue;
        if (!status.paused)
            return false;
        any = true;
    }
    return any;
}

void OutputController::setRecordingPaused(bool paused)
{
    for (const Output &o : m_outputs)
        if (o.kind == QLatin1String("record"))
            m_manager->setPaused(o.id.toStdString(), paused);
    emit statusChanged();
}

void OutputController::toggleOutputPause(const QString &id)
{
    m_manager->setPaused(id.toStdString(), !m_manager->status(id.toStdString()).paused);
    emit statusChanged();
}

bool OutputController::live() const
{
    return std::any_of(m_outputs.begin(), m_outputs.end(), [this](const Output &o) {
        return o.goLive && m_manager->active(o.id.toStdString());
    });
}

double OutputController::elapsedSeconds(const QString &kind) const
{
    double seconds = -1;
    for (const Output &o : m_outputs) {
        if (o.kind != kind)
            continue;
        const media::OutputStatus status = m_manager->status(o.id.toStdString());
        if (status.active)
            seconds = std::max(seconds, status.stats.seconds);
    }
    return seconds;
}

QString OutputController::liveTime() const
{
    double seconds = 0;
    for (const Output &o : m_outputs)
        if (o.goLive && m_manager->active(o.id.toStdString()))
            seconds = std::max(seconds, runningSeconds(o.id));
    return clock_text(seconds);
}

int OutputController::connectionQuality() const
{
    int worst = -1;
    for (const Output &o : m_outputs) {
        if (!o.goLive || o.kind != QLatin1String("stream") || !m_manager->active(o.id.toStdString()))
            continue;
        const auto run = m_runs.find(o.id);
        if (run != m_runs.end() && run->second.quality >= 0)
            worst = worst < 0 ? run->second.quality : std::min(worst, run->second.quality);
    }
    return worst;
}

double OutputController::runningSeconds(const QString &id) const
{
    const auto run = m_runs.find(id);
    return run == m_runs.end() ? 0.0 : media::now_seconds() - run->second.since;
}

void OutputController::watchRun(const Output &output, const media::OutputStatus &status)
{
    const double now = media::now_seconds();
    const auto [found, started] = m_runs.try_emplace(output.id);
    Run &run = found->second;
    if (started)
        run.since = now;
    if (output.kind != QLatin1String("stream"))
        return;
    const media::MuxerStats &stats = status.stats;
    if (stats.droppedFrames > run.dropped)
        run.droppedAt = now;
    if (stats.reconnects > run.reconnects)
        run.reconnectedAt = now;
    run.dropped = stats.droppedFrames;
    run.reconnects = stats.reconnects;
    /* Up at once, down slowly: the bars do not flicker. */
    run.congestion = std::max(stats.congestion, run.congestion * 0.9 + stats.congestion * 0.1);
    run.quality = media::connection_quality(stats.state, run.congestion, now - run.droppedAt,
                                            now - run.reconnectedAt);

    /* A connection that stays poor is opened anew, when asked for. */
    const QVariantMap settings = AppSettings::instance()->values();
    if (run.quality != 1 || !settings.value(QStringLiteral("reconnect")).toBool() ||
        !settings.value(QStringLiteral("reconnectOnPoor")).toBool()) {
        run.poorSince = -1;
        return;
    }
    if (run.poorSince < 0)
        run.poorSince = now;
    const double limit = std::max(15.0, settings.value(QStringLiteral("reconnectPoorSeconds")).toDouble());
    if (now - run.poorSince >= limit) {
        std::fprintf(stderr, "[output] %s: poor for %.0f s, reconnecting\n", qPrintable(output.name), limit);
        m_manager->reconnect(output.id.toStdString());
        run.poorSince = -1;
        run.droppedAt = -1e9;
        run.congestion = 0;
    }
}

bool OutputController::openVstEditor(const QString &target, double uid, const QString &title)
{
    QWindow *window = QGuiApplication::focusWindow();
    return media::vst3_open_editor(target.section(QLatin1Char(':'), 1, 1).toStdString(), std::uint64_t(uid),
                                   window ? reinterpret_cast<void *>(window->winId()) : nullptr, title.toStdString());
}

/* What was changed in plugins' own windows goes into the collection; the
 * instances of filters removed are let go. */
void OutputController::keepVstStates()
{
    if (EngineController *engine = EngineController::instance())
        for (const media::Vst3Change &change : media::vst3_take_changes()) {
            if (change.owner == "master")
                setMasterFilterState(change.uid, change.state);
            if (change.owner.rfind("master", 0) == 0)
                continue; /* "master/...": instances that follow the master's */
            engine->setAudioFilterState(QString::fromStdString(change.owner).toULongLong(), change.uid, change.state);
        }
    media::vst3_collect();
}

void OutputController::pollStatus()
{
    if (++m_vstPolls >= 4) {
        m_vstPolls = 0;
        keepVstStates();
    }
    /* A source shows in the mixer once it is known to have sound. */
    QStringList silent;
    for (const Channel &channel : m_channels) {
        if (channel.input && !channel.input->hasSound())
            silent.append(channel.id);
    }
    /* For the log: a channel whose input stopped bringing samples (and its
     * input's own words for why), and when it brings them again. */
    {
        const double now = media::now_seconds();
        std::map<QString, InputWatch> watched;
        for (const Channel &channel : m_channels) {
            if (!channel.input || !channel.input->hasSound())
                continue;
            InputWatch watch;
            if (const auto before = m_inputWatch.find(channel.id);
                before != m_inputWatch.end() && before->second.input == channel.input.get())
                watch = before->second;
            watch.input = channel.input.get();
            const std::uint64_t frames = channel.input->stats().frames;
            if (frames != watch.frames || watch.since == 0) {
                if (watch.reported)
                    std::fprintf(stderr, "[audio] %.3f s: %s (%s) brings sound again\n", now, qPrintable(channel.name),
                                 qPrintable(channel.id));
                watch.frames = frames;
                watch.since = now;
                watch.reported = false;
            } else if (!watch.reported && now - watch.since > 2.0 && frames > 0) {
                watch.reported = true;
                std::fprintf(stderr, "[audio] %.3f s: %s (%s, %s) brings no samples for %.1f s; status: %s\n", now,
                             qPrintable(channel.name), qPrintable(channel.id), qPrintable(channel.kind),
                             now - watch.since, channel.input->status().c_str());
            }
            watched[channel.id] = watch;
        }
        m_inputWatch = std::move(watched);
    }
    if (silent != m_silent) {
        m_silent = silent;
        emit channelsChanged();
    }
    for (Output &o : m_outputs) {
        const media::OutputStatus status = m_manager->status(o.id.toStdString());
        if (!status.active) {
            m_runs.erase(o.id);
            continue;
        }
        watchRun(o, status);
        if (o.namer) {
            /* A split recording names its next file with what is on then. */
            o.namer->setValues(fileNameValues(o));
            if (!status.stats.file.empty() && o.kind == QLatin1String("record") && o.format != QLatin1String("hls"))
                o.path = QString::fromUtf8(status.stats.file.c_str());
        }
        /* Surface new output errors once. */
        const QString error = flux::broadcaster::ui::engineText(QString::fromStdString(status.stats.error));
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
        output.profile = first.profile;
        output.encoder = first.encoder;
        output.gpu = first.gpu;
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
    if (!o.enabled) {
        setError(tr("%1 is disabled: turn it on first.").arg(o.name));
        return false;
    }
    media::OutputConfig config;
    config.kind = output_kind(o.kind);
    media::VideoEncoderSettings &v = config.video;
    v.feed = parse_feed(o.feed);
    v.feed.clean = !o.downstreamKeys && v.feed.kind == media::VideoFeed::Kind::Canvas;
    v.width = std::uint32_t(std::max(0, o.width));
    v.height = std::uint32_t(std::max(0, o.height));
    v.codec = o.codec.toStdString();
    v.encoder = o.encoder.toStdString();
    if (!o.gpu.isEmpty() && o.encoder != QLatin1String("x264")) {
        v.gpu = media::video_encoder_gpu(o.gpu.toStdString());
        if (v.gpu == 0) {
            setError(tr("%1: the graphics card %2 is not in this computer: choose another in the output's settings.")
                         .arg(o.name, o.gpu));
            return false;
        }
    }
    v.color = media::video_color_from_id(o.color.toStdString());
    v.rateControl = o.rateControl.toStdString();
    v.bitrateKbps = std::uint32_t(std::clamp(o.bitrate, 500, 200000));
    v.cq = std::uint32_t(std::clamp(o.cq, 1, 51));
    v.preset = std::clamp(o.preset, 1, 7);
    v.keyframeSeconds = std::clamp(o.keyframeSeconds, 0.5, 10.0);
    config.audioBitrateKbps = std::uint32_t(std::clamp(o.audioBitrate, 64, 320));
    config.audioTracks = std::uint32_t(o.audioTracks) & media::kAllAudioTracks;
    if (!config.audioTracks)
        config.audioTracks = 1;
    /* RTMP and WHIP carry one audio stream: the lowest of the chosen. */
    if (o.kind == QLatin1String("stream") && o.protocol != QLatin1String("srt") && o.protocol != QLatin1String("rist"))
        config.audioTracks &= ~config.audioTracks + 1;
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
        target.delaySeconds = std::clamp(o.delaySeconds, 0, 900);
        const QVariantMap settings = AppSettings::instance()->values();
        target.reconnect = settings.value(QStringLiteral("reconnect")).toBool();
        target.retrySeconds = std::clamp(settings.value(QStringLiteral("reconnectDelay")).toDouble(), 1.0, 60.0);
        target.maxRetries = std::max(0, settings.value(QStringLiteral("reconnectAttempts")).toInt());
        target.timeoutSeconds = std::clamp(settings.value(QStringLiteral("reconnectTimeout")).toDouble(), 3.0, 60.0);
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
        } else if (o.protocol == QLatin1String("rist")) {
            /* The key, when set, is the shared secret: AES-256 unless the
             * address says otherwise. */
            QString address = server;
            if (!key.isEmpty()) {
                QUrl url(server);
                QUrlQuery query(url);
                query.removeQueryItem(QStringLiteral("secret"));
                query.addQueryItem(QStringLiteral("secret"), QString::fromLatin1(QUrl::toPercentEncoding(key)));
                if (!query.hasQueryItem(QStringLiteral("aes-type")))
                    query.addQueryItem(QStringLiteral("aes-type"), QStringLiteral("256"));
                url.setQuery(query);
                address = url.toString(QUrl::FullyEncoded);
            }
            target.url = address.toStdString();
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
            const bool hls = o.format == QLatin1String("hls");
            const bool mp4 = o.format == QLatin1String("mp4");
            media::MuxerSettings &target = config.target;
            /* HLS: a playlist and its segments in a folder of their own. */
            o.namer = std::make_shared<FileNamer>(o.folder, filePattern(o),
                                                  hls ? QString() : mp4 ? QStringLiteral(".mp4")
                                                                        : QStringLiteral(".mkv"));
            o.namer->setValues(fileNameValues(o));
            if (hls) {
                const QString folder = o.namer->next();
                QDir().mkpath(folder);
                o.path = QDir(folder).filePath(QStringLiteral("index.m3u8"));
                target.format = "hls";
                target.options["hls_time"] = "2";
                target.options["hls_list_size"] = "0";
                target.options["hls_segment_type"] = "mpegts";
            } else {
                o.path = o.namer->next();
                target.format = mp4 ? "mp4" : "matroska";
                target.splitSeconds = o.splitMinutes * 60.0;
                target.splitBytes = std::int64_t(o.splitMegabytes) * 1024 * 1024;
                target.nextUrl = [namer = o.namer] { return namer->next().toUtf8().toStdString(); };
                if (o.remux && !mp4)
                    target.fileDone = [this](const std::string &file) { remux(QString::fromUtf8(file.c_str())); };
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
            if (o.goLive && o.enabled) {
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
        else if (o.enabled && !m_manager->active(o.id.toStdString()))
            startOutput(o);
    }
    emit statusChanged();
}

void OutputController::stopAll()
{
    m_manager->stopAll();
    m_manager->stopVirtualCamera();
    emit statusChanged();
}

void OutputController::saveReplay(const QString &id)
{
    const Output *o = find(id);
    if (!o)
        return;
    const bool mp4 = o->format == QLatin1String("mp4");
    FileNamer namer(o->folder, filePattern(*o), mp4 ? QStringLiteral(".mp4") : QStringLiteral(".mkv"));
    namer.setValues(fileNameValues(*o));
    media::MuxerSettings target;
    target.url = namer.next().toUtf8().toStdString();
    target.format = mp4 ? "mp4" : "matroska";
    if (o->remux && !mp4)
        target.fileDone = [this](const std::string &file) { remux(QString::fromUtf8(file.c_str())); };
    std::string error;
    if (!m_manager->saveReplay(id.toStdString(), target, error))
        setError(tr("%1: %2").arg(o->name, QString::fromStdString(error)));
}

QString OutputController::filePattern(const Output &o)
{
    return o.fileName.trimmed().isEmpty() ? QStringLiteral("{output} {date} {time}") : o.fileName;
}

QHash<QString, QString> OutputController::fileNameValues(const Output &o) const
{
    QHash<QString, QString> values{{QStringLiteral("output"), o.name},
                                   {QStringLiteral("profile"), Workspace::instance()->profile()},
                                   {QStringLiteral("collection"), Workspace::instance()->collection()},
                                   {QStringLiteral("fps"), QString::number(canvasFps())}};
    EngineController *engine = EngineController::instance();
    if (!engine)
        return values;
    const QVariantList scenes = engine->scenes();
    const int program = engine->programIndex();
    if (program >= 0 && program < scenes.size())
        values.insert(QStringLiteral("scene"), scenes[program].toMap().value(QStringLiteral("name")).toString());
    const auto size = o.width > 0 && o.height > 0 ? std::pair{o.width, o.height} : sourceSize(o);
    values.insert(QStringLiteral("resolution"), QStringLiteral("%1x%2").arg(size.first).arg(size.second));
    /* {Graphic.Field}: that field of the graphic's row last taken;
     * {Graphic}: its first field. */
    for (const QVariant &item : engine->graphics()) {
        const QVariantMap graphic = item.toMap();
        const QString name = graphic.value(QStringLiteral("name")).toString().trimmed().toLower();
        const QVariantList rows = graphic.value(QStringLiteral("cells")).toList();
        const QStringList columns = graphic.value(QStringLiteral("columns")).toStringList();
        if (name.isEmpty() || rows.isEmpty())
            continue;
        const int row = std::clamp(graphic.value(QStringLiteral("row")).toInt(), 0, int(rows.size()) - 1);
        const QVariantList cells = rows[row].toList();
        for (qsizetype i = 0; i < cells.size() && i < columns.size(); ++i)
            values.insert(name + QLatin1Char('.') + columns[i].trimmed().toLower(), cells[i].toString());
        if (!cells.isEmpty())
            values.insert(name, cells.first().toString());
    }
    return values;
}

QString OutputController::fileNamePreview(const QString &id, const QString &pattern) const
{
    const Output *o = find(id);
    if (!o)
        return {};
    Output shown = *o;
    shown.fileName = pattern;
    QHash<QString, QString> values = fileNameValues(shown);
    values.insert(QStringLiteral("part"), QStringLiteral("1"));
    return expand_file_name(filePattern(shown), values, QDateTime::currentDateTime());
}

/* Safe from any thread (the muxers' when a file is complete). */
void OutputController::remux(const QString &path)
{
    const auto work = std::make_shared<Remux>();
    work->name = QFileInfo(path).fileName();
    m_remuxes.append(work);
    m_remuxTick.start();
    emit remuxingChanged();
    m_remuxPool.start([this, path, work] {
        const QFileInfo file(path);
        const QString base = file.dir().filePath(file.completeBaseName());
        QString target = base + QStringLiteral(".mp4");
        for (int n = 2; QFile::exists(target); ++n)
            target = QStringLiteral("%1 (%2).mp4").arg(base).arg(n);
        std::string error;
        const bool ok = !work->stop && media::remux_to_mp4(path.toUtf8().toStdString(), target.toUtf8().toStdString(), error,
                                                           [&work](double at) {
                                                               work->progress = at;
                                                               return !work->stop.load();
                                                           });
        QMetaObject::invokeMethod(this, [this, ok, path, target, error, work] {
            m_remuxes.removeOne(work);
            if (m_remuxes.isEmpty())
                m_remuxTick.stop();
            emit remuxingChanged();
            if (ok)
                emit remuxed(QDir::toNativeSeparators(target));
            else if (!work->stop)
                setError(tr("%1 could not be remuxed to MP4: %2")
                             .arg(QFileInfo(path).fileName(), QString::fromStdString(error)));
        });
    });
}

QVariantMap OutputController::remuxing() const
{
    if (m_remuxes.isEmpty())
        return {};
    QStringList next;
    for (qsizetype i = 1; i < std::min<qsizetype>(m_remuxes.size(), 5); ++i)
        next << m_remuxes[i]->name;
    const Remux &now = *m_remuxes.first();
    return {{QStringLiteral("name"), now.name},
            {QStringLiteral("progress"), now.progress.load()},
            {QStringLiteral("waiting"), int(m_remuxes.size()) - 1},
            {QStringLiteral("next"), next},
            {QStringLiteral("stopping"), now.stop.load()}};
}

void OutputController::cancelRemux()
{
    for (const auto &work : std::as_const(m_remuxes))
        work->stop = true;
    emit remuxingChanged();
}

void OutputController::remuxFiles(const QList<QUrl> &files)
{
    for (const QUrl &url : files)
        if (url.isLocalFile())
            remux(url.toLocalFile());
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
    else if (key == QLatin1String("enabled")) {
        /* Not under a running output: a stray click must not end a broadcast. */
        if (m_manager->active(id.toStdString()))
            return;
        o->enabled = value.toBool();
    } else if (key == QLatin1String("downstreamKeys"))
        o->downstreamKeys = value.toBool();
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
    } else if (key == QLatin1String("encoder")) {
        o->encoder = value.toString();
        /* x264 encodes 8-bit H.264 only. */
        if (o->encoder == QLatin1String("x264")) {
            if (o->codec != QLatin1String("h264") || o->color != QLatin1String("sdr"))
                o->profile.clear();
            o->codec = QStringLiteral("h264");
            o->color = QStringLiteral("sdr");
        }
    } else if (key == QLatin1String("gpu"))
        o->gpu = value.toString();
    else if (key == QLatin1String("codec")) {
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
    else if (key == QLatin1String("audioTracks")) {
        const int tracks = value.toInt() & int(media::kAllAudioTracks);
        if (!tracks)
            return; /* always one */
        o->audioTracks = tracks;
    } else if (key == QLatin1String("fileName"))
        o->fileName = value.toString().trimmed();
    else if (key == QLatin1String("splitMinutes"))
        o->splitMinutes = std::clamp(value.toInt(), 0, 24 * 60);
    else if (key == QLatin1String("splitMegabytes"))
        o->splitMegabytes = std::clamp(value.toInt(), 0, 1024 * 1024);
    else if (key == QLatin1String("remux"))
        o->remux = value.toBool();
    else if (key == QLatin1String("delaySeconds"))
        o->delaySeconds = std::clamp(value.toInt(), 0, 900);
    else
        return;
    /* Set by hand: no longer what the profile gave. */
    static const QStringList encoder{QStringLiteral("size"),     QStringLiteral("codec"),
                                     QStringLiteral("color"),    QStringLiteral("rateControl"),
                                     QStringLiteral("bitrate"),  QStringLiteral("cq"),
                                     QStringLiteral("preset"),   QStringLiteral("keyframeSeconds"),
                                     QStringLiteral("audioBitrate")};
    if (encoder.contains(key))
        o->profile.clear();
    scheduleSave();
    emit outputsChanged();
}

std::pair<int, int> OutputController::sourceSize(const Output &o) const
{
    flux::broadcaster::engine::Engine *engine = EngineController::engine();
    if (!engine)
        return {0, 0};
    const auto size = engine->feedSize(parse_feed(o.feed));
    return {int(size.first), int(size.second)};
}

QVariantList OutputController::encoderChoices() const
{
    QVariantList list;
    for (const media::VideoEncoderChoice &choice : media::video_encoder_choices()) {
        QStringList codecs;
        for (const std::string &codec : choice.codecs)
            codecs << QString::fromStdString(codec);
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(choice.id)},
                                {QStringLiteral("gpu"), QString::fromStdString(choice.gpuName)},
                                {QStringLiteral("codecs"), codecs}});
    }
    return list;
}

void OutputController::copyProfile(Output &o, const media::EncodingProfile &p, const std::pair<int, int> &source)
{
    media::profile_size(p, source.first, source.second, o.width, o.height);
    o.codec = QString::fromStdString(p.codec);
    o.color = QString::fromStdString(p.color);
    o.rateControl = QString::fromStdString(p.rateControl);
    if (p.rateControl == "cqp")
        o.cq = p.cq;
    else
        o.bitrate = media::profile_bitrate(p, canvasFps());
    o.preset = p.preset;
    o.keyframeSeconds = p.keyframeSeconds;
    if (o.encoder == QLatin1String("x264") && (p.codec != "h264" || p.color != "sdr"))
        o.encoder = QStringLiteral("auto");
    o.audioBitrate = p.audioBitrate;
    o.profile = QString::fromStdString(p.id);
}

int OutputController::canvasFps()
{
    EngineController *engine = EngineController::instance();
    return engine ? engine->video().value(QStringLiteral("fps")).toInt() : 60;
}

void OutputController::followCanvasRate()
{
    const int fps = canvasFps();
    bool changed = false;
    for (Output &o : m_outputs) {
        media::EncodingProfile p;
        if (o.profile.isEmpty() || !EncodingProfiles::instance()->find(o.profile, p) || p.rateControl == "cqp")
            continue;
        const int wanted = media::profile_bitrate(p, fps);
        /* Only from the profile's other rate: anything else was not its. */
        if (o.bitrate != wanted && (o.bitrate == p.bitrate || o.bitrate == p.highBitrate)) {
            o.bitrate = wanted;
            changed = true;
        }
    }
    if (changed)
        scheduleSave();
}

media::EncodingSettings OutputController::encodingSettings(const Output &o)
{
    return {o.width,
            o.height,
            o.codec.toStdString(),
            o.color.toStdString(),
            o.rateControl.toStdString(),
            o.bitrate,
            o.cq,
            o.preset,
            o.keyframeSeconds,
            o.audioBitrate};
}

QString OutputController::profileOf(const Output &o, const std::vector<media::EncodingProfile> &profiles) const
{
    const media::EncodingSettings settings = encodingSettings(o);
    const auto [width, height] = sourceSize(o);
    QString first;
    for (const media::EncodingProfile &p : profiles) {
        if (!media::profile_matches(p, settings, width, height, canvasFps()))
            continue;
        const QString id = QString::fromStdString(p.id);
        if (id == o.profile)
            return id;
        /* Not a recording's profile for a stream, nor the other way. */
        if (first.isEmpty() && p.recording == (o.kind != QLatin1String("stream")))
            first = id;
    }
    return first;
}

void OutputController::applyProfile(const QString &id, const QString &profileId)
{
    Output *o = find(id);
    media::EncodingProfile profile;
    if (!o || !EncodingProfiles::instance()->find(profileId, profile))
        return;
    copyProfile(*o, profile, sourceSize(*o));
    scheduleSave();
    emit outputsChanged();
}

QString OutputController::saveProfile(const QString &id, const QString &name)
{
    Output *o = find(id);
    if (!o)
        return {};
    media::EncodingProfile p;
    p.name = name.trimmed().toStdString();
    p.recording = o->kind != QLatin1String("stream");
    if (!p.recording)
        p.platform = media::platform_of_server(o->server.toStdString());
    p.width = o->width;
    p.height = o->height;
    p.codec = o->codec.toStdString();
    p.color = o->color.toStdString();
    p.rateControl = o->rateControl.toStdString();
    p.bitrate = o->bitrate;
    p.cq = o->cq;
    p.preset = o->preset;
    p.keyframeSeconds = o->keyframeSeconds;
    p.audioBitrate = o->audioBitrate;
    o->profile = EncodingProfiles::instance()->addProfile(std::move(p));
    scheduleSave();
    emit outputsChanged();
    return o->profile;
}

QVariantMap OutputController::suggestProfiles(double uploadKbps, const QVariantMap &planned) const
{
    media::ProfileRequest request;
    request.uploadKbps = uploadKbps;
    if (EngineController *engine = EngineController::instance()) {
        const QVariantMap video = engine->video();
        request.canvasWidth = video.value(QStringLiteral("width")).toInt();
        request.canvasHeight = video.value(QStringLiteral("height")).toInt();
        request.fps = video.value(QStringLiteral("fps")).toInt();
    }
    bool sized = false;
    if (!planned.isEmpty()) {
        request.canvasWidth = planned.value(QStringLiteral("width")).toInt();
        request.canvasHeight = planned.value(QStringLiteral("height")).toInt();
        request.fps = planned.value(QStringLiteral("fps")).toInt();
        request.platforms.push_back(
            media::platform_of_server(planned.value(QStringLiteral("server")).toString().toStdString()));
    }
    for (const Output &o : m_outputs) {
        if (!planned.isEmpty())
            break;
        if (o.kind != QLatin1String("stream") || !o.goLive || !o.enabled)
            continue;
        request.platforms.push_back(media::platform_of_server(o.server.toStdString()));
        /* The first such stream's picture: it may show another canvas. */
        const auto size = sourceSize(o);
        if (!sized && size.first > 0 && size.second > 0) {
            request.canvasWidth = size.first;
            request.canvasHeight = size.second;
            sized = true;
        }
    }

    const EncodingProfiles *store = EncodingProfiles::instance();
    const std::vector<media::EncodingProfile> profiles = store->all();
    QVariantList list;
    for (const media::ProfileSuggestion &s : media::suggest_encoding_profiles(profiles, request)) {
        const media::EncodingProfile &p = profiles[std::size_t(s.index)];
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(p.id)},
                                {QStringLiteral("name"), store->displayName(p)},
                                {QStringLiteral("summary"), EncodingProfiles::summary(p, s.needsFps > 0 ? s.needsFps : request.fps)},
                                {QStringLiteral("needsFps"), s.needsFps}});
    }
    return {{QStringLiteral("streams"), int(request.platforms.size())},
            {QStringLiteral("budgetKbps"), media::upload_budget_kbps(request)},
            {QStringLiteral("profiles"), list}};
}

int OutputController::applyProfileToStreams(const QString &profileId)
{
    media::EncodingProfile profile;
    if (!EncodingProfiles::instance()->find(profileId, profile))
        return 0;
    int count = 0;
    for (Output &o : m_outputs) {
        if (o.kind != QLatin1String("stream") || !o.goLive || !o.enabled)
            continue;
        copyProfile(o, profile, sourceSize(o));
        ++count;
    }
    if (count > 0) {
        scheduleSave();
        emit outputsChanged();
    }
    return count;
}

void OutputController::setOutputHotkeys(const QString &id, const QString &action, const QStringList &keys)
{
    if (Output *o = find(id)) {
        o->hotkeys.insert(action, keys);
        scheduleSave();
        emit outputsChanged();
    }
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

void OutputController::adoptLegacyChannels(const QJsonArray &channels, bool firstRun)
{
    EngineController *engine = EngineController::instance();
    if (!engine)
        return;
    if (firstRun) {
        /* What a streamer usually wants, unless the collection has it. */
        if (engine->globalAudio().isEmpty()) {
            engine->adoptGlobalAudio(QStringLiteral("desktop"), {}, legacy_label(QStringLiteral("desktop")), 0, false,
                                     QStringLiteral("off"));
            engine->adoptGlobalAudio(QStringLiteral("input"), {}, legacy_label(QStringLiteral("input")), 0, false,
                                     QStringLiteral("off"));
        }
        return;
    }
    for (const QJsonValue &value : channels) {
        const QJsonObject object = value.toObject();
        const QString kind = object.value(QStringLiteral("kind")).toString(QStringLiteral("input"));
        if (kind == QLatin1String("titles"))
            continue; /* every title is its own channel now */
        engine->adoptGlobalAudio(kind, object.value(QStringLiteral("device")).toString(),
                                 object.value(QStringLiteral("name")).toString(legacy_label(kind)),
                                 object.value(QStringLiteral("volumeDb")).toDouble(0),
                                 object.value(QStringLiteral("muted")).toBool(false),
                                 object.value(QStringLiteral("monitor")).toString(QStringLiteral("off")));
    }
    if (!channels.isEmpty())
        scheduleSave(); /* the profile no longer keeps them */
}

static media::MonitorMode monitor_mode(const QString &mode)
{
    if (mode == QLatin1String("only"))
        return media::MonitorMode::MonitorOnly;
    if (mode == QLatin1String("both"))
        return media::MonitorMode::MonitorAndOutput;
    return media::MonitorMode::Off;
}

media::MonitorRoute OutputController::monitorRoute(const Channel &channel) const
{
    const std::string standard = media::default_audio_device(true);
    const auto resolve = [&standard](const QString &device) {
        return device.isEmpty() ? standard : device.toStdString();
    };
    std::vector<std::string> ids, devices;
    for (const Monitor &monitor : m_monitors) {
        ids.push_back(monitor.id.toStdString());
        devices.push_back(resolve(monitor.device));
    }
    const std::string captured =
        channel.kind == QLatin1String("audio_output") ? resolve(channel.device) : std::string();
    return media::monitor_route(ids, devices, channel.monitorOn.toStdString(), captured);
}

QStringList OutputController::monitorIds(const Channel &channel) const
{
    const QStringList asked = channel.monitorOn.split(QLatin1Char(','), Qt::SkipEmptyParts);
    QStringList ids;
    for (std::size_t i = 0; i < m_monitors.size(); ++i)
        if (asked.isEmpty() ? i == 0 : asked.contains(m_monitors[i].id))
            ids.append(m_monitors[i].id);
    return ids;
}

bool OutputController::monitorFeedback(const Channel &channel) const
{
    return channel.kind == QLatin1String("audio_output") && !monitorIds(channel).isEmpty() &&
           monitorRoute(channel).selected == 0;
}

QVariantList OutputController::monitors() const
{
    QVariantList list;
    for (std::size_t i = 0; i < m_monitors.size(); ++i) {
        const Monitor &monitor = m_monitors[i];
        list.append(QVariantMap{{QStringLiteral("id"), monitor.id},
                                {QStringLiteral("name"), monitor.name.isEmpty()
                                                             ? tr("Monitor %1").arg(monitor.id.mid(3))
                                                             : monitor.name},
                                {QStringLiteral("device"), monitor.device}});
    }
    return list;
}

void OutputController::addMonitor()
{
    if (m_monitors.size() >= std::size_t(media::kMonitorBuses))
        return;
    /* The lowest number free, so a source set for it finds it again. */
    int number = 1;
    const auto used = [this](int n) {
        const QString id = QStringLiteral("mon%1").arg(n);
        return std::any_of(m_monitors.begin(), m_monitors.end(), [&id](const Monitor &m) { return m.id == id; });
    };
    while (used(number))
        ++number;
    m_monitors.push_back({QStringLiteral("mon%1").arg(number), QString(), QString()});
    applyChannels();
    scheduleSave();
    emit monitorsChanged();
}

void OutputController::removeMonitor(const QString &id)
{
    if (m_monitors.size() <= 1)
        return;
    std::erase_if(m_monitors, [&id](const Monitor &monitor) { return monitor.id == id; });
    applyChannels();
    scheduleSave();
    emit monitorsChanged();
}

void OutputController::setMonitorOutput(const QString &id, const QString &device)
{
    for (Monitor &monitor : m_monitors) {
        if (monitor.id != id || monitor.device == device)
            continue;
        monitor.device = device;
        applyChannels();
        scheduleSave();
        emit monitorsChanged();
    }
}

void OutputController::renameMonitor(const QString &id, const QString &name)
{
    for (Monitor &monitor : m_monitors) {
        if (monitor.id != id || monitor.name == name.trimmed())
            continue;
        monitor.name = name.trimmed();
        scheduleSave();
        emit monitorsChanged();
    }
}

void OutputController::setChannelMonitorOn(const QString &id, const QString &monitor, bool on)
{
    const auto channel = std::find_if(m_channels.begin(), m_channels.end(),
                                      [&id](const Channel &c) { return c.id == id; });
    EngineController *engine = EngineController::instance();
    if (channel == m_channels.end() || !engine)
        return;
    QStringList ids = monitorIds(*channel);
    ids.removeAll(monitor);
    if (on)
        ids.append(monitor);
    /* "-": none of them (empty means the main one). */
    engine->setSourceAudio(id.toULongLong(), QStringLiteral("monitorOn"),
                           ids.isEmpty() ? QStringLiteral("-") : ids.join(QLatin1Char(',')));
    applyChannels();
}

void OutputController::applyChannels()
{
    std::vector<Channel> channels;
    if (EngineController *engine = EngineController::instance()) {
        for (EngineController::AudioSourceInfo &info : engine->audioSources()) {
            Channel channel;
            channel.id = QString::number(info.id);
            channel.kind = info.kind;
            channel.device = info.device;
            channel.name = info.name;
            channel.icon = info.icon;
            channel.global = info.global;
            channel.inProgram = info.inProgram;
            channel.inPreview = info.inPreview;
            channel.volumeDb = info.volumeDb;
            channel.muted = info.muted;
            channel.monitor = info.monitor;
            channel.monitorOn = info.monitorOn;
            channel.offsetMs = info.offsetMs;
            channel.tracks = info.tracks;
            channel.mono = info.mono;
            channel.pan = info.pan;
            channel.hidden = info.mixerHidden;
            channel.filterSpecs = std::move(info.filters);
            channel.input = std::move(info.input);
            channel.presence = std::move(info.presence);
            /* Filters keep their state (envelopes, equaliser, noise model):
             * new values of the same filters go to the running chain, which
             * moves to them smoothly. Only a changed set of filters makes a
             * new chain, and the mixer cross-fades to it. */
            const auto old = std::find_if(m_channels.begin(), m_channels.end(),
                                          [&](const Channel &c) { return c.id == channel.id; });
            const bool sameInput = old != m_channels.end() && old->input == channel.input;
            if (sameInput && media::same_audio_filters(old->filterSpecs, channel.filterSpecs)) {
                channel.filters = old->filters;
            } else if (sameInput && old->filters && old->filters->canUpdate(channel.filterSpecs)) {
                old->filters->update(channel.filterSpecs);
                channel.filters = old->filters;
            } else if (!channel.filterSpecs.empty())
                channel.filters = std::make_shared<media::AudioFilterChain>(channel.filterSpecs, channel.id.toStdString());
            channels.push_back(std::move(channel));
        }
    }
    m_channels = std::move(channels);

    std::vector<media::AudioChannel> mixerChannels;
    /* The devices to open: those something plays on. */
    std::uint32_t open = m_monitorMaster || m_monitorPreview ? 1u : 0u;
    for (const Channel &channel : m_channels) {
        media::AudioChannel mixerChannel{channel.id.toStdString(), channel.input,
                                         float(std::pow(10.0, channel.volumeDb / 20.0)), channel.muted,
                                         monitor_mode(channel.monitor)};
        const media::MonitorRoute route = monitorRoute(channel);
        mixerChannel.monitorOn = route.selected;
        mixerChannel.monitorAllowed = route.allowed;
        mixerChannel.presence = channel.presence;
        mixerChannel.filters = channel.filters;
        mixerChannel.offset = channel.offsetMs / 1000.0;
        mixerChannel.tracks = channel.tracks;
        mixerChannel.mono = channel.mono;
        mixerChannel.pan = float(channel.pan / 100.0);
        if (mixerChannel.monitor != media::MonitorMode::Off)
            open |= route.selected;
        mixerChannels.push_back(std::move(mixerChannel));
    }
    /* A monitoring device is open only while something plays on it. */
    for (std::size_t bus = 0; bus < m_openMonitors.size(); ++bus) {
        auto &monitor = m_openMonitors[bus];
        if (!(open & (1u << bus)) || bus >= m_monitors.size()) {
            if (monitor)
                std::fprintf(stderr, "[audio] %.3f s: monitor %zu on %s closes\n", media::now_seconds(), bus,
                             monitor->deviceId().empty() ? "the default device" : monitor->deviceId().c_str());
            monitor.reset();
        } else if (!monitor || monitor->deviceId() != m_monitors[bus].device.toStdString()) {
            monitor = std::make_shared<media::AudioMonitor>(m_monitors[bus].device.toStdString());
            std::fprintf(stderr, "[audio] %.3f s: monitor %zu opens on %s\n", media::now_seconds(), bus,
                         monitor->deviceId().empty() ? "the default device" : monitor->deviceId().c_str());
        }
    }
    m_manager->mixer().setMonitors(m_openMonitors);
    m_manager->mixer().setMonitorMaster(m_monitorMaster);
    m_manager->setVirtualCameraOutput(m_virtualCameraOutput.toStdString());
    m_manager->mixer().setMonitorPreview(m_monitorPreview);
    m_manager->mixer().setMasterGain(float(std::pow(10.0, m_masterVolumeDb / 20.0)));
    std::fprintf(stderr, "[audio] %.3f s: mixer channels set (%zu)\n", media::now_seconds(), mixerChannels.size());
    m_manager->mixer().setChannels(std::move(mixerChannels));
    /* What the list now leaves out for want of sound: pollStatus shows a
     * channel as soon as its sound is found, even within one poll. */
    m_silent.clear();
    for (const Channel &channel : m_channels)
        if (channel.input && !channel.input->hasSound())
            m_silent.append(channel.id);
    emit channelsChanged();
}

QString OutputController::monitorStatus() const
{
    QStringList parts;
    const QVariantList named = monitors();
    for (std::size_t bus = 0; bus < m_openMonitors.size() && bus < m_monitors.size(); ++bus) {
        if (!m_openMonitors[bus])
            continue;
        const QString status = flux::broadcaster::ui::engineText(QString::fromStdString(m_openMonitors[bus]->status()));
        parts.append(m_monitors.size() == 1
                         ? status
                         : named.at(int(bus)).toMap().value(QStringLiteral("name")).toString() +
                               QStringLiteral(": ") + status);
    }
    return parts.join(QStringLiteral(" · "));
}

bool OutputController::monitorOk() const
{
    return std::all_of(m_openMonitors.begin(), m_openMonitors.end(), [](const auto &monitor) {
        return !monitor || monitor->status() == "Monitoring";
    });
}

void OutputController::setChannelMonitor(const QString &id, const QString &mode)
{
    const QString value = mode == QLatin1String("only") || mode == QLatin1String("both") ? mode : QStringLiteral("off");
    if (EngineController *engine = EngineController::instance())
        engine->setSourceAudio(id.toULongLong(), QStringLiteral("monitor"), value);
    applyChannels();
}

void OutputController::setMonitorMaster(bool on)
{
    if (on == m_monitorMaster)
        return;
    m_monitorMaster = on;
    applyChannels();
    scheduleSave();
}

void OutputController::setVirtualCameraOutput(const QString &device)
{
    if (device == m_virtualCameraOutput)
        return;
    m_virtualCameraOutput = device;
    m_manager->setVirtualCameraOutput(device.toStdString());
    emit monitorsChanged();
    scheduleSave();
}

void OutputController::setMasterVolumeDb(double db)
{
    db = std::clamp(db, -60.0, 12.0);
    if (db == m_masterVolumeDb)
        return;
    m_masterVolumeDb = db;
    m_manager->mixer().setMasterGain(float(std::pow(10.0, db / 20.0)));
    emit masterVolumeChanged();
    scheduleSave();
}

void OutputController::setMasterFilters(std::vector<media::AudioFilterSpec> filters, bool live)
{
    m_masterFilters = std::move(filters);
    m_manager->mixer().setMasterFilters(m_masterFilters);
    emit masterFiltersChanged();
    if (!live)
        scheduleSave();
}

void OutputController::setMasterFilterState(std::uint64_t uid, const std::string &state)
{
    for (auto &filter : m_masterFilters) {
        if (!filter.values.count("_uid") || std::uint64_t(filter.values.at("_uid")) != uid ||
            filter.text["state"] == state)
            continue;
        filter.text["state"] = state;
        /* For the instances made later, and those of the other mixes. */
        m_manager->mixer().setMasterFilters(m_masterFilters);
        media::vst3_share_state("master", uid, state);
        scheduleSave();
    }
}

void OutputController::setMonitorPreview(bool on)
{
    if (on == m_monitorPreview)
        return;
    m_monitorPreview = on;
    applyChannels();
    scheduleSave();
}

bool OutputController::anyActive() const
{
    /* The virtual camera too: it has the canvas's size. */
    return virtualCamera() || std::any_of(m_outputs.begin(), m_outputs.end(),
                       [this](const Output &output) { return m_manager->active(output.id.toStdString()); });
}

void OutputController::saveNow()
{
    m_saveTimer.stop();
    save();
}

void OutputController::reloadProfile()
{
    m_saveTimer.stop();
    m_outputs.clear();
    m_nextOutput = 1;
    m_monitors = {Monitor{QStringLiteral("mon1"), QString(), QString()}};
    m_monitorMaster = false;
    m_virtualCameraOutput.clear();
    m_monitorPreview = false;
    m_masterVolumeDb = 0.0;
    m_masterFilters.clear();
    load(true);
    m_manager->mixer().setMasterFilters(m_masterFilters);
    emit masterVolumeChanged();
    emit masterFiltersChanged();
    if (EngineController *engine = EngineController::instance())
        emit engine->filtersChanged(QStringLiteral("audio:master"));
    emit monitorsChanged();
    applyChannels();
    emit outputsChanged();
    emit statusChanged();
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

QString OutputController::setOutputActive(const QString &id, bool active)
{
    Output *o = find(id);
    if (!o)
        return tr("No output %1").arg(id);
    const bool running = m_manager->active(id.toStdString());
    if (running == active)
        return {};
    if (active) {
        if (!startOutput(*o))
            return m_lastError.isEmpty() ? tr("%1 did not start").arg(o->name) : m_lastError;
    } else {
        m_manager->stop(id.toStdString());
    }
    emit statusChanged();
    return {};
}

bool OutputController::outputActive(const QString &id) const
{
    return m_manager->active(id.toStdString());
}

QVariantList OutputController::allChannels() const
{
    return channelList(true);
}

QVariantList OutputController::channels() const
{
    return channelList(false);
}

QVariantList OutputController::channelsFor(bool visibleOnly) const
{
    return channelList(false, visibleOnly);
}

QVariantList OutputController::channelList(bool all, bool visibleOnly) const
{
    QVariantList list;
    for (const Channel &channel : m_channels) {
        if (!all && visibleOnly && !channel.global && !channel.inProgram && !channel.inPreview)
            continue;
        if (!all && channel.input && !channel.input->hasSound())
            continue;
        list.append(QVariantMap{{QStringLiteral("id"), channel.id},
                                {QStringLiteral("source"), channel.id.toInt()},
                                {QStringLiteral("kind"), channel.kind},
                                {QStringLiteral("name"), channel.name},
                                {QStringLiteral("icon"), channel.icon},
                                {QStringLiteral("volumeDb"), channel.volumeDb},
                                {QStringLiteral("muted"), channel.muted},
                                {QStringLiteral("monitor"), channel.monitor},
                                {QStringLiteral("monitorFeedback"), monitorFeedback(channel)},
                                {QStringLiteral("monitorOn"), monitorIds(channel)},
                                {QStringLiteral("offsetMs"), channel.offsetMs},
                                {QStringLiteral("tracks"), int(channel.tracks)},
                                {QStringLiteral("mono"), channel.mono},
                                {QStringLiteral("pan"), channel.pan},
                                {QStringLiteral("hidden"), channel.hidden},
                                {QStringLiteral("active"), channel.inProgram},
                                {QStringLiteral("preview"), channel.inPreview},
                                {QStringLiteral("global"), channel.global},
                                {QStringLiteral("filterCount"), int(channel.filterSpecs.size())}});
    }
    return list;
}

QVariantMap OutputController::channelStatus() const
{
    QVariantMap map;
    for (const Channel &channel : m_channels)
        map[channel.id] = channel.input ? flux::broadcaster::ui::engineText(QString::fromStdString(channel.input->status())) : QString();
    return map;
}

QVariantMap OutputController::monoSounds() const
{
    QVariantMap map;
    for (const Channel &channel : m_channels)
        if (channel.input && channel.input->monoSound())
            map[channel.id] = true;
    return map;
}

QVariantMap OutputController::loudness() const
{
    const media::Loudness value = m_manager->mixer().loudness();
    return QVariantMap{{QStringLiteral("momentary"), value.momentary},
                       {QStringLiteral("shortTerm"), value.shortTerm},
                       {QStringLiteral("integrated"), value.integrated}};
}

void OutputController::resetLoudness()
{
    m_manager->mixer().resetLoudness();
    emit statusChanged();
}

QVariantMap OutputController::trackLoudness(int track) const
{
    const media::Loudness value = m_manager->mixer().loudness(std::clamp(track, 1, media::kAudioTracks) - 1);
    return QVariantMap{{QStringLiteral("momentary"), value.momentary},
                       {QStringLiteral("shortTerm"), value.shortTerm},
                       {QStringLiteral("integrated"), value.integrated}};
}

void OutputController::setChannelTracks(const QString &id, int mask)
{
    mask &= int(media::kAllAudioTracks);
    if (EngineController *engine = EngineController::instance())
        engine->setSourceAudio(id.toULongLong(), QStringLiteral("tracks"), QString::number(mask));
    applyChannels();
}

void OutputController::setChannelVolume(const QString &id, double db)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.volumeDb = std::clamp(db, -60.0, 12.0);
        m_manager->mixer().setGain(id.toStdString(), float(std::pow(10.0, channel.volumeDb / 20.0)));
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("volumeDb"), QString::number(channel.volumeDb));
        /* No channelsChanged here: it rebuilds the mixer's strips, which would
         * destroy the fader being dragged. The fader holds its own value. */
        return;
    }
}

void OutputController::setChannelMuted(const QString &id, bool muted)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.muted = muted;
        m_manager->mixer().setMuted(id.toStdString(), muted);
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("muted"), muted ? QStringLiteral("1") : QStringLiteral("0"));
    }
    emit channelsChanged();
}

void OutputController::setChannelMono(const QString &id, bool mono)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.mono = mono;
        m_manager->mixer().setMono(id.toStdString(), mono);
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("mono"), mono ? QStringLiteral("1") : QStringLiteral("0"));
    }
    emit channelsChanged();
}

void OutputController::setChannelPan(const QString &id, double pan)
{
    pan = std::clamp(std::round(pan), -100.0, 100.0);
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.pan = pan;
        m_manager->mixer().setPan(id.toStdString(), float(pan / 100.0));
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("pan"), QString::number(pan));
        /* No channelsChanged, as for the volume: it rebuilds the mixer's
         * strips, which would destroy the pan control being dragged. The
         * control holds its own value. */
        return;
    }
}

void OutputController::setChannelHidden(const QString &id, bool hidden)
{
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.hidden = hidden;
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("mixerHidden"), hidden ? QStringLiteral("1") : QStringLiteral("0"));
    }
    emit channelsChanged();
}

void OutputController::setChannelOffset(const QString &id, double ms)
{
    ms = std::clamp(std::round(ms), -950.0, 2000.0);
    for (Channel &channel : m_channels) {
        if (channel.id != id)
            continue;
        channel.offsetMs = ms;
        m_manager->mixer().setOffset(id.toStdString(), ms / 1000.0);
        if (EngineController *engine = EngineController::instance())
            engine->setSourceAudio(id.toULongLong(), QStringLiteral("audioOffsetMs"), QString::number(ms));
    }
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
