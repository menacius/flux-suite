#include "teleprompter-controller.h"

#include "engine-controller.h"
#include "workspace.h"
#include "remote/teleprompter-remote.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace rules = flux::broadcaster::teleprompter;

namespace {

constexpr qint64 kMaxScriptBytes = 4 * 1024 * 1024;

QVariantMap defaults()
{
    return {
        {QStringLiteral("speed"), 70},            /* pixels a second, at 1080p */
        {QStringLiteral("fontFamily"), QStringLiteral("Arial")},
        {QStringLiteral("fontSize"), 64},         /* pixels, at 1080p */
        {QStringLiteral("lineSpacing"), 1.15},
        {QStringLiteral("paragraphSpacing"), 18},
        {QStringLiteral("margin"), 96},
        {QStringLiteral("textColor"), QStringLiteral("#ffffff")},
        {QStringLiteral("backgroundColor"), QStringLiteral("#000000")},
        {QStringLiteral("horizontalAlign"), QStringLiteral("center")},
        {QStringLiteral("verticalAlign"), QStringLiteral("center")}, /* a script shorter than the screen */
        {QStringLiteral("mirror"), false},
        {QStringLiteral("flip"), false},
        {QStringLiteral("indicator"), true},
        {QStringLiteral("progressBar"), false},
        {QStringLiteral("progressSide"), QStringLiteral("right")},
        {QStringLiteral("progressThickness"), 10},
        {QStringLiteral("progressColor"), QStringLiteral("#2f7df6")},
        {QStringLiteral("overlay"), false},
        {QStringLiteral("overlayPosition"), QStringLiteral("top-right")},
        {QStringLiteral("overlayTitle"), true},
        {QStringLiteral("overlayState"), true},
        {QStringLiteral("overlaySpeed"), true},
        {QStringLiteral("overlayProgress"), true},
        {QStringLiteral("micSource"), QString()}, /* an audio input's name; empty: off */
        {QStringLiteral("micResume"), false},
        {QStringLiteral("micDelay"), 1},
        {QStringLiteral("remoteEnabled"), false},
        {QStringLiteral("remoteToken"), QString()},
    };
}

QString storePath()
{
    return Workspace::instance()->dataRoot() + QStringLiteral("/teleprompter.json");
}

QString clockText(double seconds)
{
    const int total = std::max(0, int(seconds + 0.5));
    return total >= 3600 ? QStringLiteral("%1:%2:%3").arg(total / 3600)
                               .arg(total / 60 % 60, 2, 10, QLatin1Char('0'))
                               .arg(total % 60, 2, 10, QLatin1Char('0'))
                         : QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

QPointer<Teleprompter> Teleprompter::s_instance;

Teleprompter::Teleprompter(QObject *parent) : QObject(parent)
{
    s_instance = this;
    load();
    m_clock.start();
    m_tick.setTimerType(Qt::PreciseTimer);
    m_tick.setInterval(16);
    connect(&m_tick, &QTimer::timeout, this, &Teleprompter::advance);
    /* Typing lays the text out again, but not at every key. */
    m_layoutTimer.setSingleShot(true);
    m_layoutTimer.setInterval(150);
    connect(&m_layoutTimer, &QTimer::timeout, this, &Teleprompter::relayout);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1000);
    connect(&m_saveTimer, &QTimer::timeout, this, &Teleprompter::save);
    m_micTimer.setInterval(250);
    connect(&m_micTimer, &QTimer::timeout, this, &Teleprompter::checkMic);
    m_micTimer.start();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Teleprompter::save);
    if (EngineController *engine = EngineController::instance()) {
        connect(engine, &EngineController::prompterTextLoaded, this, &Teleprompter::adoptText);
        /* A text from before each collection had its own goes to this one. */
        if (engine->prompterText().isEmpty() && !m_script.isEmpty()) {
            storeText(true);
            save();
        } else {
            const QJsonObject text = engine->prompterText();
            m_title = text.value(QStringLiteral("title")).toString();
            m_script = text.value(QStringLiteral("script")).toString();
            m_position = std::max(0.0, text.value(QStringLiteral("position")).toDouble());
        }
    }
    relayout();
    m_remote = new TeleprompterRemote(this, this);
    connect(m_remote, &TeleprompterRemote::statusChanged, this, &Teleprompter::remoteChanged);
    applyRemote();
}

Teleprompter::~Teleprompter() = default;

void Teleprompter::load()
{
    QFile file(storePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    /* Only in files from before the text moved to the collection. */
    m_title = object.value(QStringLiteral("title")).toString();
    m_script = object.value(QStringLiteral("script")).toString();
    m_position = std::max(0.0, object.value(QStringLiteral("position")).toDouble());
    m_values = object.value(QStringLiteral("settings")).toObject();
}

void Teleprompter::save()
{
    QDir().mkpath(QFileInfo(storePath()).absolutePath());
    QSaveFile file(storePath());
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("settings"), m_values}}).toJson());
    file.commit();
    storeText(true);
}

void Teleprompter::storeText(bool write)
{
    if (EngineController *engine = EngineController::instance())
        engine->setPrompterText(QJsonObject{{QStringLiteral("title"), m_title},
                                            {QStringLiteral("script"), m_script},
                                            {QStringLiteral("position"), m_position}},
                                write);
}

void Teleprompter::adoptText()
{
    const QJsonObject text = EngineController::instance()->prompterText();
    m_saveTimer.stop();
    m_layoutTimer.stop();
    m_tick.stop();
    m_jog = 0;
    m_gate.pause_by_hand();
    m_title = text.value(QStringLiteral("title")).toString();
    m_script = text.value(QStringLiteral("script")).toString();
    m_position = std::max(0.0, text.value(QStringLiteral("position")).toDouble());
    m_laidOut = false; /* the saved place, not the same share */
    m_message.clear();
    setState(State::Stopped);
    m_saveTimer.stop();
    relayout();
    emit scriptChanged();
    emit messageChanged();
}

QVariantMap Teleprompter::values() const
{
    QVariantMap all = defaults();
    for (auto it = m_values.begin(); it != m_values.end(); ++it)
        all.insert(it.key(), it.value().toVariant());
    return all;
}

void Teleprompter::setValue(const QString &key, const QVariant &value)
{
    if (!defaults().contains(key))
        return;
    QVariant next = value;
    const auto clamp = [&next](double low, double high) { next = std::clamp(next.toDouble(), low, high); };
    if (key == QLatin1String("speed"))
        clamp(0, 600);
    else if (key == QLatin1String("fontSize"))
        clamp(12, 300);
    else if (key == QLatin1String("lineSpacing"))
        clamp(0.75, 3.0);
    else if (key == QLatin1String("paragraphSpacing"))
        clamp(0, 160);
    else if (key == QLatin1String("margin"))
        clamp(0, 600);
    else if (key == QLatin1String("progressThickness"))
        clamp(2, 80);
    else if (key == QLatin1String("micDelay"))
        clamp(0, 30);
    if (values().value(key) == next)
        return;
    m_values.insert(key, QJsonValue::fromVariant(next));
    m_saveTimer.start();
    if (key == QLatin1String("micSource"))
        m_gate.pause_by_hand();
    emit settingsChanged();
    if (key == QLatin1String("remoteEnabled"))
        applyRemote();
    static const QStringList layoutKeys{QStringLiteral("fontFamily"),       QStringLiteral("fontSize"),
                                        QStringLiteral("lineSpacing"),      QStringLiteral("paragraphSpacing"),
                                        QStringLiteral("margin"),           QStringLiteral("indicator"),
                                        QStringLiteral("verticalAlign")};
    if (layoutKeys.contains(key))
        relayout();
    else if (key == QLatin1String("speed"))
        emit positionChanged();
}

void Teleprompter::setTitle(const QString &title)
{
    if (m_title == title)
        return;
    m_title = title;
    storeText(true);
    emit scriptChanged();
}

void Teleprompter::setScript(const QString &script)
{
    if (m_script == script)
        return;
    m_script = script;
    storeText(true);
    m_layoutTimer.start();
    emit scriptChanged();
}

void Teleprompter::setAspect(double aspect)
{
    if (aspect < 0.2 || aspect > 8 || std::abs(aspect - m_aspect) < 0.001)
        return;
    m_aspect = aspect;
    relayout();
}

void Teleprompter::relayout()
{
    const QVariantMap settings = values();
    const double width = frameWidth();
    const double margin = std::min(settings.value(QStringLiteral("margin")).toDouble(), width * 0.4);
    const double spacing = settings.value(QStringLiteral("paragraphSpacing")).toDouble();
    QFont font(settings.value(QStringLiteral("fontFamily")).toString());
    font.setPixelSize(settings.value(QStringLiteral("fontSize")).toInt());
    m_linePx = std::round(QFontMetricsF(font).height() *
                          settings.value(QStringLiteral("lineSpacing")).toDouble());

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    /* Blocks from 0 first; where the first one goes is known at the end. */
    struct Block {
        QString text;
        double y, height;
    };
    std::vector<Block> blocks;
    std::vector<std::pair<QString, double>> markers;
    double y = 0, lastLine = 0;
    QString script = m_script;
    script.remove(QLatin1Char('\r'));
    for (const QString &line : script.split(QLatin1Char('\n'))) {
        std::string name;
        if (rules::is_marker(line.toStdString(), &name)) {
            /* A marker is a place, not a line to read. */
            markers.emplace_back(name.empty() ? tr("Marker %1").arg(markers.size() + 1)
                                              : QString::fromStdString(name),
                                 y);
            continue;
        }
        int lines = 0;
        QTextLayout layout(line, font);
        layout.setTextOption(option);
        layout.beginLayout();
        for (QTextLine row = layout.createLine(); row.isValid(); row = layout.createLine()) {
            row.setLineWidth(width - 2 * margin);
            ++lines;
        }
        layout.endLayout();
        const double height = std::max(1, lines) * m_linePx;
        if (!line.trimmed().isEmpty()) {
            blocks.push_back({line, y, height});
            lastLine = y + height - m_linePx;
        }
        y += height + spacing;
    }

    /* With the reading line, the first line starts on it and the last one
     * ends on it. Without it the text starts at the top and scrolls until
     * its end shows; a short one is aligned and stays. */
    const bool indicator = settings.value(QStringLiteral("indicator")).toBool();
    const double text = blocks.empty() ? 0 : lastLine + m_linePx;
    double offset = margin, length = 0;
    if (indicator) {
        offset = (kFrameHeight - m_linePx) / 2;
        length = lastLine;
    } else if (text + 2 * margin > kFrameHeight) {
        length = text + 2 * margin - kFrameHeight;
    } else {
        const QString align = settings.value(QStringLiteral("verticalAlign")).toString();
        offset = align == QLatin1String("top")      ? margin
                 : align == QLatin1String("bottom") ? kFrameHeight - margin - text
                                                    : (kFrameHeight - text) / 2;
    }

    /* The same share of the script stays on screen; the saved position is
     * kept as it is the first time. */
    const double share = m_laidOut && m_length > 0 ? m_position / m_length : -1;
    m_laidOut = true;
    m_length = std::max(0.0, length);
    m_position = std::clamp(share >= 0 ? share * m_length : m_position, 0.0, m_length);

    m_blocks.clear();
    for (const Block &block : blocks)
        m_blocks.append(QVariantMap{{QStringLiteral("text"), block.text},
                                    {QStringLiteral("y"), block.y + offset},
                                    {QStringLiteral("height"), block.height}});
    m_markers.clear();
    m_markerPositions.clear();
    for (const auto &[name, at] : markers) {
        /* Its first line comes to where the first line of the script is. */
        const double position = std::clamp(at, 0.0, m_length);
        m_markerPositions.push_back(position);
        m_markers.append(QVariantMap{{QStringLiteral("name"), name},
                                     {QStringLiteral("position"), position},
                                     {QStringLiteral("at"), m_length > 0 ? position / m_length : 0.0}});
    }
    emit layoutChanged();
    emit positionChanged();
}

QString Teleprompter::state() const
{
    return m_state == State::Playing  ? QStringLiteral("playing")
           : m_state == State::Paused ? QStringLiteral("paused")
                                      : QStringLiteral("stopped");
}

QString Teleprompter::elapsedText() const
{
    return speed() > 0 ? clockText(m_position / speed()) : QStringLiteral("–");
}

QString Teleprompter::remainingText() const
{
    return speed() > 0 ? clockText((m_length - m_position) / speed()) : QStringLiteral("–");
}

void Teleprompter::setState(State state)
{
    if (m_state != state) {
        m_state = state;
        if (state != State::Playing)
            m_saveTimer.start();
    }
    emit stateChanged();
}

void Teleprompter::start()
{
    if (m_layoutTimer.isActive()) {
        m_layoutTimer.stop();
        relayout();
    }
    if (m_length <= 0)
        return;
    if (m_position >= m_length)
        moveTo(0);
    m_last = m_clock.nsecsElapsed();
    setState(State::Playing);
    m_tick.start();
}

void Teleprompter::play()
{
    m_gate.play_by_hand();
    if (!playing())
        start();
}

void Teleprompter::pause()
{
    m_gate.pause_by_hand();
    setState(playing() ? State::Paused : m_state);
}

void Teleprompter::playPause()
{
    playing() ? pause() : play();
}

void Teleprompter::stop()
{
    m_gate.pause_by_hand();
    moveTo(0);
    setState(State::Stopped);
}

void Teleprompter::restart()
{
    moveTo(0);
    play();
}

void Teleprompter::top()
{
    moveTo(0);
}

void Teleprompter::nextMarker()
{
    moveTo(rules::next_marker(m_markerPositions, m_position));
}

void Teleprompter::previousMarker()
{
    moveTo(rules::previous_marker(m_markerPositions, m_position));
}

void Teleprompter::seek(double fraction)
{
    moveTo(std::clamp(fraction, 0.0, 1.0) * m_length);
}

void Teleprompter::scrollBy(double pixels)
{
    moveTo(m_position + pixels);
}

void Teleprompter::moveTo(double position)
{
    position = std::clamp(position, 0.0, m_length);
    if (position == m_position)
        return;
    m_position = position;
    storeText(false);
    m_saveTimer.start();
    emit positionChanged();
}

void Teleprompter::changeSpeed(double delta)
{
    setValue(QStringLiteral("speed"), speed() + delta);
}

void Teleprompter::changeFontSize(int delta)
{
    setValue(QStringLiteral("fontSize"), values().value(QStringLiteral("fontSize")).toInt() + delta);
}

void Teleprompter::setJog(double multiplier)
{
    m_jog = std::clamp(multiplier, -5.0, 5.0);
    if (m_jog != 0 && !m_tick.isActive()) {
        m_last = m_clock.nsecsElapsed();
        m_tick.start();
    }
}

void Teleprompter::advance()
{
    if (!playing() && m_jog == 0) {
        m_tick.stop();
        return;
    }
    const qint64 now = m_clock.nsecsElapsed();
    const double seconds = std::min(0.25, (now - m_last) / 1e9);
    m_last = now;
    const double velocity = speed() * ((playing() ? 1.0 : 0.0) + m_jog);
    const double next = std::clamp(m_position + velocity * seconds, 0.0, m_length);
    if (next != m_position) {
        m_position = next;
        storeText(false);
        emit positionChanged();
    }
    if (playing() && velocity > 0 && m_position >= m_length) {
        m_gate.pause_by_hand();
        setState(State::Paused);
    }
}

QStringList Teleprompter::audioInputs() const
{
    QStringList names;
    if (const EngineController *engine = EngineController::instance())
        for (const auto &source : engine->audioSources())
            if (source.kind == QLatin1String("audio_input") && !names.contains(source.name))
                names.append(source.name);
    return names;
}

/* The microphone is on while its source is in the program (a global one
 * always is) and not muted. */
void Teleprompter::checkMic()
{
    const QString name = values().value(QStringLiteral("micSource")).toString();
    const EngineController *engine = EngineController::instance();
    if (name.isEmpty() || !engine)
        return;
    bool on = false;
    for (const auto &source : engine->audioSources())
        if (source.kind == QLatin1String("audio_input") && source.name == name)
            on = on || ((source.global || source.inProgram) && !source.muted);
    const bool held = m_gate.holding();
    const auto action = m_gate.update(on, playing(), values().value(QStringLiteral("micResume")).toBool(),
                                      values().value(QStringLiteral("micDelay")).toDouble(),
                                      m_clock.nsecsElapsed() / 1e9);
    if (action == rules::MicGate::Action::Pause)
        setState(State::Paused);
    else if (action == rules::MicGate::Action::Play)
        start();
    else if (held != m_gate.holding())
        emit stateChanged();
}

void Teleprompter::say(const QString &message)
{
    m_message = message;
    emit messageChanged();
}

/* A new script, from the top. */
void Teleprompter::useText(const QString &title, const QString &text)
{
    stop();
    setTitle(title);
    setScript(text);
    m_layoutTimer.stop();
    relayout();
    moveTo(0);
}

void Teleprompter::importFile(const QUrl &url)
{
    QFile file(url.toLocalFile());
    if (file.size() > kMaxScriptBytes || !file.open(QIODevice::ReadOnly)) {
        say(tr("Could not read the file."));
        return;
    }
    useText(QFileInfo(file).completeBaseName(), QString::fromUtf8(file.readAll()));
    say(tr("Imported %1").arg(QFileInfo(file).fileName()));
}

void Teleprompter::exportFile(const QUrl &url)
{
    QSaveFile file(url.toLocalFile());
    const bool saved = file.open(QIODevice::WriteOnly) && file.write(m_script.toUtf8()) >= 0 && file.commit();
    say(saved ? tr("Saved %1").arg(QFileInfo(url.toLocalFile()).fileName()) : tr("Could not save the file."));
}

void Teleprompter::loadUrl(const QString &address)
{
    QUrl url = QUrl::fromUserInput(address.trimmed());
    /* The web only: the remote control may ask too. */
    if (!url.isValid() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))) {
        say(tr("Not a web address."));
        return;
    }
    QString path = url.path();
    if (path.contains(QLatin1String("/p/")) && !path.endsWith(QLatin1String("/export/txt"))) {
        while (path.endsWith(QLatin1Char('/')))
            path.chop(1);
        url.setPath(path + QStringLiteral("/export/txt"));
        url.setQuery(QString());
    }
    QString name = url.path();
    if (name.endsWith(QLatin1String("/export/txt")))
        name.chop(11);
    name = name.section(QLatin1Char('/'), -1).trimmed();
    if (name.isEmpty())
        name = url.host();

    const auto apply = [this, name](const QByteArray &data) {
        const QString text = QString::fromUtf8(data.left(kMaxScriptBytes));
        if (text.trimmed().isEmpty()) {
            say(tr("The address returned no text."));
            return;
        }
        useText(name, text);
        say(tr("Loaded %1 characters").arg(text.size()));
    };

    /* Some pads turn away what does not look like a browser. */
    const QString agent = QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                                         "(KHTML, like Gecko) Chrome/125.0.0.0 Safari/537.36");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, agent);
    request.setRawHeader("Accept", "text/plain,text/*,*/*");
    request.setRawHeader("Cache-Control", "no-cache");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(20000);
    say(tr("Loading…"));
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, agent, apply] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            apply(reply->readAll());
            return;
        }
        /* curl.exe, part of Windows, gets through where Qt is blocked. */
        const QString error = reply->errorString();
        auto *curl = new QProcess(this);
        connect(curl, &QProcess::finished, this, [this, curl, apply, error](int code, QProcess::ExitStatus status) {
            curl->deleteLater();
            if (status == QProcess::NormalExit && code == 0)
                apply(curl->readAllStandardOutput());
            else
                say(tr("Could not load: %1").arg(error));
        });
        connect(curl, &QProcess::errorOccurred, this, [this, curl, error](QProcess::ProcessError failure) {
            if (failure != QProcess::FailedToStart)
                return;
            curl->deleteLater();
            say(tr("Could not load: %1").arg(error));
        });
        curl->start(QStringLiteral("curl.exe"),
                    {QStringLiteral("-sSL"), QStringLiteral("--fail"), QStringLiteral("--max-time"),
                     QStringLiteral("20"), QStringLiteral("--proto"), QStringLiteral("=http,https"),
                     QStringLiteral("-A"), agent, url.toString()});
    });
}

void Teleprompter::applyRemote()
{
    if (!values().value(QStringLiteral("remoteEnabled")).toBool()) {
        m_remote->stop();
        return;
    }
    if (token().isEmpty())
        newRemoteToken();
    m_remote->start();
}

void Teleprompter::newRemoteToken()
{
    setValue(QStringLiteral("remoteToken"),
             QString::number(QRandomGenerator::system()->bounded(100000, 1000000)));
}

QString Teleprompter::remoteStatus() const
{
    return m_remote ? m_remote->status() : QString();
}
