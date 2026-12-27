#include "projector-timers-controller.h"

#include "app-settings.h"
#include "engine-controller.h"
#include "output-controller.h"

#include "engine/projector-timers.h"

#include <QDateTime>
#include <QRegularExpression>

namespace rules = flux::broadcaster::timers;

namespace {

QVariant setting(const char *key)
{
    return AppSettings::instance()->value(QLatin1String(key));
}

QString text(double seconds)
{
    return QString::fromStdString(rules::duration(seconds));
}

QString background(const char *color, const char *opacity)
{
    QColor bg(setting(color).toString());
    bg.setAlpha(std::clamp(setting(opacity).toInt(), 0, 255));
    return bg.name(QColor::HexArgb);
}

} // namespace

ProjectorTimers::ProjectorTimers(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(200);
    connect(&m_timer, &QTimer::timeout, this, &ProjectorTimers::refresh);
    connect(AppSettings::instance(), &AppSettings::changed, this, &ProjectorTimers::refresh);
    m_timer.start();
}

QString ProjectorTimers::timeText(int seconds) const
{
    return text(seconds);
}

int ProjectorTimers::timeSeconds(const QString &value) const
{
    static const QRegularExpression time(QStringLiteral("^(\\d{1,6}):([0-5]\\d):([0-5]\\d)$"));
    const QRegularExpressionMatch match = time.match(value.trimmed());
    return match.hasMatch() ? match.captured(1).toInt() * 3600 + match.captured(2).toInt() * 60 +
                                  match.captured(3).toInt()
                            : -1;
}

void ProjectorTimers::refresh()
{
    const EngineController *engine = EngineController::instance();
    const OutputController *outputs = OutputController::instance();

    std::vector<rules::MediaSource> media;
    if (engine)
        media = engine->timedSources();
    const int at = rules::timed_source(media, setting("timersMediaOnlyPlaying").toBool());

    QVariantList values;
    const auto add = [&values](const QString &label, const char *position, const char *offset,
                               const QString &warning, bool italic) {
        values.append(QVariantMap{{QStringLiteral("text"), label},
                                  {QStringLiteral("position"), setting(position).toString()},
                                  {QStringLiteral("offset"), setting(offset).toInt()},
                                  {QStringLiteral("warning"), warning},
                                  {QStringLiteral("italic"), italic}});
    };
    const auto output = [&](const char *kind, const char *show, const char *warn, const QString &mark,
                            const char *position, const char *offset) {
        const double seconds = outputs ? outputs->elapsedSeconds(QLatin1String(kind)) : -1;
        if (!setting(show).toBool() || seconds < 0)
            return;
        const bool warning = setting(warn).toBool() &&
                             rules::periodic_warning(seconds, setting("timersTimeWarningInterval").toInt(),
                                                     setting("timersTimeWarningDuration").toInt());
        add(mark + text(seconds), position, offset,
            warning ? background("timersTimeWarningColor", "timersTimeWarningOpacity") : QString(), false);
    };
    if (setting("timersEnabled").toBool()) {
        output("stream", "timersShowStreaming", "timersTimeWarningStreaming", QStringLiteral("📶 "),
               "timersStreamingPosition", "timersStreamingOffset");
        output("record", "timersShowRecording", "timersTimeWarningRecording", QStringLiteral("● "),
               "timersRecordingPosition", "timersRecordingOffset");
        if (at >= 0) {
            const rules::MediaSource &source = media[std::size_t(at)];
            const double remaining = source.duration - source.position;
            const int threshold = setting("timersMediaWarningSeconds").toInt();
            /* Blinks every other second; not for a clip only cued in preview. */
            const bool warning = source.program && source.duration > 0 && threshold > 0 && remaining <= threshold &&
                                 QDateTime::currentSecsSinceEpoch() % 2 == 0;
            const QString blink =
                warning ? background("timersMediaWarningColor", "timersMediaWarningOpacity") : QString();
            if (setting("timersShowMediaElapsed").toBool())
                add(QStringLiteral("V: ") + text(source.position), "timersElapsedPosition",
                    "timersElapsedOffset", blink, !source.program);
            if (setting("timersShowMediaRemaining").toBool() && source.duration > 0)
                add(QStringLiteral("V: -") + text(remaining), "timersRemainingPosition",
                    "timersRemainingOffset", blink, !source.program);
        }
    }

    if (values != m_values) {
        m_values = values;
        emit valuesChanged();
    }
}
