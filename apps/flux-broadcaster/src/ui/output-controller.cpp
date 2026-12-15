#include "output-controller.h"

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
    return OutputController::tr("Microphone");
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

    m_recordFolder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    load();
    applyChannels();

    m_statusTimer.setInterval(250);
    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        /* Surface new output errors once. */
        const auto check = [this](OutputKind kind, QString &last) {
            const media::OutputStatus status = m_manager->status(kind);
            const QString error = QString::fromStdString(status.stats.error);
            if (status.active && !error.isEmpty() && error != last) {
                last = error;
                setError((kind == OutputKind::Stream ? tr("Stream: ") : tr("Recording: ")) + error);
            }
            /* A recording that failed is over. */
            if (status.active && status.stats.state == media::MuxerState::Failed)
                m_manager->stop(kind);
        };
        check(OutputKind::Stream, m_lastStreamError);
        check(OutputKind::Record, m_lastRecordError);
        emit statusChanged();
    });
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

    /* Development hook: FLUX_BROADCASTER_TEST_OUTPUT="record,stream;<start s>;<length s>[;quit]"
     * starts outputs, stops them after the length and optionally quits. */
    const QStringList test = qEnvironmentVariable("FLUX_BROADCASTER_TEST_OUTPUT").split(QLatin1Char(';'));
    if (test.size() >= 3) {
        const QStringList kinds = test[0].split(QLatin1Char(','));
        const int start = int(test[1].toDouble() * 1000);
        const int length = int(test[2].toDouble() * 1000);
        const bool quit = test.size() >= 4 && test[3] == QLatin1String("quit");
        QTimer::singleShot(start, this, [this, kinds] {
            if (kinds.contains(QLatin1String("record")))
                toggleRecording();
            if (kinds.contains(QLatin1String("stream")))
                toggleStream();
        });
        QTimer::singleShot(start + length, this, [this, quit] {
            stopAll();
            if (quit)
                QCoreApplication::quit();
        });
    }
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

QString OutputController::settingsPath() const
{
    const QString override = qEnvironmentVariable("FLUX_BROADCASTER_OUTPUTS");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/outputs.json");
}

void OutputController::load()
{
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly)) {
        /* First run: what a streamer usually wants. */
        m_channels.push_back({QStringLiteral("ch%1").arg(m_nextChannel++), QStringLiteral("desktop"), {}, kind_label(QStringLiteral("desktop"))});
        m_channels.push_back({QStringLiteral("ch%1").arg(m_nextChannel++), QStringLiteral("input"), {}, kind_label(QStringLiteral("input"))});
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject stream = root.value(QStringLiteral("stream")).toObject();
    m_streamServer = stream.value(QStringLiteral("server")).toString();
    m_streamKey = unprotect(stream.value(QStringLiteral("keyProtected")).toString());
    if (m_streamKey.isEmpty())
        m_streamKey = stream.value(QStringLiteral("key")).toString(); /* plain, for test setups */

    const QJsonObject record = root.value(QStringLiteral("record")).toObject();
    m_recordFolder = record.value(QStringLiteral("folder")).toString(m_recordFolder);
    m_recordFormat = record.value(QStringLiteral("format")).toString(m_recordFormat);

    const QJsonObject video = root.value(QStringLiteral("video")).toObject();
    m_codec = video.value(QStringLiteral("codec")).toString(m_codec);
    m_rateControl = video.value(QStringLiteral("rateControl")).toString(m_rateControl);
    m_bitrate = video.value(QStringLiteral("bitrate")).toInt(m_bitrate);
    m_cq = video.value(QStringLiteral("cq")).toInt(m_cq);
    m_preset = video.value(QStringLiteral("preset")).toInt(m_preset);
    m_keyframeSeconds = video.value(QStringLiteral("keyframeSeconds")).toDouble(m_keyframeSeconds);

    const QJsonObject audio = root.value(QStringLiteral("audio")).toObject();
    m_audioBitrate = audio.value(QStringLiteral("bitrate")).toInt(m_audioBitrate);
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
    QJsonObject root;
    root[QStringLiteral("format")] = 1;
    root[QStringLiteral("stream")] = QJsonObject{{QStringLiteral("server"), m_streamServer},
                                                 {QStringLiteral("keyProtected"), protect(m_streamKey)}};
    root[QStringLiteral("record")] = QJsonObject{{QStringLiteral("folder"), m_recordFolder},
                                                 {QStringLiteral("format"), m_recordFormat}};
    root[QStringLiteral("video")] = QJsonObject{{QStringLiteral("codec"), m_codec},
                                                {QStringLiteral("rateControl"), m_rateControl},
                                                {QStringLiteral("bitrate"), m_bitrate},
                                                {QStringLiteral("cq"), m_cq},
                                                {QStringLiteral("preset"), m_preset},
                                                {QStringLiteral("keyframeSeconds"), m_keyframeSeconds}};
    QJsonArray channels;
    for (const Channel &channel : m_channels)
        channels.append(QJsonObject{{QStringLiteral("kind"), channel.kind},
                                    {QStringLiteral("device"), channel.device},
                                    {QStringLiteral("name"), channel.name},
                                    {QStringLiteral("volumeDb"), channel.volumeDb},
                                    {QStringLiteral("muted"), channel.muted}});
    root[QStringLiteral("audio")] = QJsonObject{{QStringLiteral("bitrate"), m_audioBitrate},
                                                {QStringLiteral("channels"), channels}};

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

void OutputController::openInput(Channel &channel)
{
    if (channel.input)
        return;
    if (channel.kind == QLatin1String("tone")) {
        channel.input = std::make_shared<media::ToneInput>();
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

void OutputController::setError(const QString &error)
{
    m_lastError = error;
    emit lastErrorChanged();
}

media::EncoderSettings OutputController::encoderSettings() const
{
    media::EncoderSettings settings;
    settings.video.codec = m_codec.toStdString();
    settings.video.rateControl = m_rateControl.toStdString();
    settings.video.bitrateKbps = std::uint32_t(std::clamp(m_bitrate, 500, 200000));
    settings.video.cq = std::uint32_t(std::clamp(m_cq, 1, 51));
    settings.video.preset = std::clamp(m_preset, 1, 7);
    settings.video.keyframeSeconds = std::clamp(m_keyframeSeconds, 0.5, 10.0);
    settings.audioBitrateKbps = std::uint32_t(std::clamp(m_audioBitrate, 64, 320));
    return settings;
}

QString OutputController::streamUrl() const
{
    QString server = m_streamServer.trimmed();
    if (server.startsWith(QLatin1String("srt://")) || m_streamKey.isEmpty())
        return server;
    if (!server.endsWith(QLatin1Char('/')))
        server += QLatin1Char('/');
    return server + m_streamKey.trimmed();
}

bool OutputController::streaming() const
{
    return m_manager->status(OutputKind::Stream).active;
}

bool OutputController::recording() const
{
    return m_manager->status(OutputKind::Record).active;
}

QString OutputController::stateName(OutputKind kind) const
{
    const media::OutputStatus status = m_manager->status(kind);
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

QString OutputController::streamState() const
{
    return stateName(OutputKind::Stream);
}

QString OutputController::recordState() const
{
    return stateName(OutputKind::Record);
}

QVariantMap OutputController::outputMap(OutputKind kind) const
{
    const media::OutputStatus status = m_manager->status(kind);
    const media::MuxerStats &stats = status.stats;
    QVariantMap map;
    map[QStringLiteral("state")] = stateName(kind);
    map[QStringLiteral("time")] = clock_text(stats.seconds);
    map[QStringLiteral("seconds")] = stats.seconds;
    map[QStringLiteral("kbps")] = qRound(stats.kbps);
    map[QStringLiteral("frames")] = qulonglong(stats.frames);
    map[QStringLiteral("dropped")] = qulonglong(stats.droppedFrames);
    const double total = double(stats.frames + stats.droppedFrames);
    map[QStringLiteral("droppedPercent")] = total > 0 ? 100.0 * double(stats.droppedFrames) / total : 0.0;
    map[QStringLiteral("reconnects")] = stats.reconnects;
    map[QStringLiteral("megabytes")] = double(stats.bytes) / (1024.0 * 1024.0);
    map[QStringLiteral("error")] = QString::fromStdString(stats.error);
    return map;
}

QVariantMap OutputController::stream() const
{
    QVariantMap map = outputMap(OutputKind::Stream);
    /* The server only: the key never reaches the interface. */
    map[QStringLiteral("target")] = m_streamServer.isEmpty() ? tr("No server set") : m_streamServer;
    return map;
}

QVariantMap OutputController::record() const
{
    QVariantMap map = outputMap(OutputKind::Record);
    map[QStringLiteral("target")] = recording() ? QFileInfo(m_recordPath).fileName()
                                                : QDir::toNativeSeparators(m_recordFolder);
    map[QStringLiteral("file")] = m_recordPath;
    return map;
}

QVariantMap OutputController::encoder() const
{
    const media::VideoEncoderStats stats = m_manager->videoStats();
    QVariantMap map;
    map[QStringLiteral("active")] = m_manager->encoding();
    map[QStringLiteral("label")] = QString::fromStdString(m_manager->encoderLabel());
    map[QStringLiteral("encodeMs")] = stats.encodeMs;
    map[QStringLiteral("encoded")] = qulonglong(stats.encoded);
    map[QStringLiteral("skipped")] = qulonglong(stats.skipped);
    return map;
}

QVariantMap OutputController::settings() const
{
    return {
        {QStringLiteral("streamServer"), m_streamServer},
        {QStringLiteral("recordFolder"), m_recordFolder},
        {QStringLiteral("recordFormat"), m_recordFormat},
        {QStringLiteral("codec"), m_codec},
        {QStringLiteral("rateControl"), m_rateControl},
        {QStringLiteral("bitrate"), m_bitrate},
        {QStringLiteral("cq"), m_cq},
        {QStringLiteral("preset"), m_preset},
        {QStringLiteral("keyframeSeconds"), m_keyframeSeconds},
        {QStringLiteral("audioBitrate"), m_audioBitrate},
    };
}

void OutputController::setSetting(const QString &key, const QVariant &value)
{
    if (key == QLatin1String("streamServer"))
        m_streamServer = value.toString().trimmed();
    else if (key == QLatin1String("recordFolder"))
        m_recordFolder = value.toUrl().isLocalFile() ? value.toUrl().toLocalFile() : value.toString();
    else if (key == QLatin1String("recordFormat"))
        m_recordFormat = value.toString() == QLatin1String("mp4") ? QStringLiteral("mp4") : QStringLiteral("mkv");
    else if (key == QLatin1String("codec"))
        m_codec = value.toString();
    else if (key == QLatin1String("rateControl"))
        m_rateControl = value.toString();
    else if (key == QLatin1String("bitrate"))
        m_bitrate = value.toInt();
    else if (key == QLatin1String("cq"))
        m_cq = value.toInt();
    else if (key == QLatin1String("preset"))
        m_preset = value.toInt();
    else if (key == QLatin1String("keyframeSeconds"))
        m_keyframeSeconds = value.toDouble();
    else if (key == QLatin1String("audioBitrate"))
        m_audioBitrate = value.toInt();
    else
        return;
    scheduleSave();
    emit settingsChanged();
}

void OutputController::setStreamKey(const QString &key)
{
    m_streamKey = key.trimmed();
    scheduleSave();
    emit settingsChanged();
}

void OutputController::toggleStream()
{
    if (streaming()) {
        m_manager->stop(OutputKind::Stream);
        emit statusChanged();
        return;
    }
    if (!m_encoderAvailable) {
        setError(m_encoderProblem);
        return;
    }
    if (m_streamServer.isEmpty() || (m_streamKey.isEmpty() && !m_streamServer.startsWith(QLatin1String("srt://")))) {
        setError(tr("Set the stream server and key in Output settings first."));
        return;
    }
    media::MuxerSettings target;
    target.url = streamUrl().toStdString();
    target.format = m_streamServer.startsWith(QLatin1String("srt://")) ? "mpegts" : "flv";
    target.network = true;
    std::string error;
    m_lastStreamError.clear();
    if (!m_manager->start(OutputKind::Stream, target, encoderSettings(), error))
        setError(tr("Could not start the stream: %1").arg(QString::fromStdString(error)));
    emit statusChanged();
}

void OutputController::toggleRecording()
{
    if (recording()) {
        m_manager->stop(OutputKind::Record);
        emit statusChanged();
        return;
    }
    if (!m_encoderAvailable) {
        setError(m_encoderProblem);
        return;
    }
    if (!QDir().mkpath(m_recordFolder)) {
        setError(tr("Cannot create the recordings folder %1").arg(QDir::toNativeSeparators(m_recordFolder)));
        return;
    }
    const QString extension = m_recordFormat == QLatin1String("mp4") ? QStringLiteral("mp4") : QStringLiteral("mkv");
    m_recordPath = QDir(m_recordFolder).filePath(
        QStringLiteral("Flux Broadcaster %1.%2")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")), extension));
    media::MuxerSettings target;
    target.url = m_recordPath.toUtf8().toStdString(); /* FFmpeg takes UTF-8 paths */
    target.format = extension == QLatin1String("mp4") ? "mp4" : "matroska";
    std::string error;
    m_lastRecordError.clear();
    if (!m_manager->start(OutputKind::Record, target, encoderSettings(), error))
        setError(tr("Could not start recording: %1").arg(QString::fromStdString(error)));
    emit statusChanged();
}

void OutputController::stopAll()
{
    m_manager->stopAll();
    emit statusChanged();
}

void OutputController::openRecordingsFolder() const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_recordFolder));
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
