#include "language.h"

#include "app-settings.h"

#include <QCoreApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QTranslator>
#include <QtQml/qqml.h>

#include <vector>

namespace {

/* The engine's texts, whole... */
const char *const kEngineTexts[] = {
    QT_TRANSLATE_NOOP("Engine", "The ASIO driver did not load"),
    QT_TRANSLATE_NOOP("Engine", "Four ASIO devices are open already"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device did not open"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device has no inputs"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device does not run at 48 kHz"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device gave no buffer size"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device gave no buffers"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device did not start"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device stopped"),
    QT_TRANSLATE_NOOP("Engine", "Opening the ASIO device"),
    QT_TRANSLATE_NOOP("Engine", "Audio system unavailable"),
    QT_TRANSLATE_NOOP("Engine", "Device not found"),
    QT_TRANSLATE_NOOP("Engine", "Device unavailable"),
    QT_TRANSLATE_NOOP("Engine", "Device refused the format"),
    QT_TRANSLATE_NOOP("Engine", "Capturing"),
    QT_TRANSLATE_NOOP("Engine", "Device lost; retrying"),
    QT_TRANSLATE_NOOP("Engine", "Device lost"),
    QT_TRANSLATE_NOOP("Engine", "No sound from the device; opening it again"),
    QT_TRANSLATE_NOOP("Engine", "No application"),
    QT_TRANSLATE_NOOP("Engine", "Application closed"),
    QT_TRANSLATE_NOOP("Engine", "Application audio unavailable"),
    QT_TRANSLATE_NOOP("Engine", "Application audio refused the format"),
    QT_TRANSLATE_NOOP("Engine", "Application audio lost; retrying"),
    QT_TRANSLATE_NOOP("Engine", "Starting"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for the application"),
    QT_TRANSLATE_NOOP("Engine", "Test tone"),
    QT_TRANSLATE_NOOP("Engine", "Monitoring"),
    QT_TRANSLATE_NOOP("Engine", "The replay buffer is not running"),
    QT_TRANSLATE_NOOP("Engine", "The replay buffer is still empty"),
    QT_TRANSLATE_NOOP("Engine", "The Graphics server did not start in time"),
    QT_TRANSLATE_NOOP("Engine", "Graphics server stopped"),
    QT_TRANSLATE_NOOP("Engine", "Graphic detached"),
    QT_TRANSLATE_NOOP("Engine", "Graphic failed"),
    QT_TRANSLATE_NOOP("Engine", "This Graphics version is too old to edit graphics from Flux Broadcaster: update Graphics"),
    QT_TRANSLATE_NOOP("Engine", "Graphic audio"),
    QT_TRANSLATE_NOOP("Engine", "No graphic audio"),
    QT_TRANSLATE_NOOP("Engine", "Not a Flux Broadcaster plugin (no flux_plugin_load)"),
    QT_TRANSLATE_NOOP("Engine", "It failed while loading"),
    QT_TRANSLATE_NOOP("Engine", "It declined to load"),
    QT_TRANSLATE_NOOP("Engine", "The plugin failed"),
    QT_TRANSLATE_NOOP("Engine", "Plugin"),
    QT_TRANSLATE_NOOP("Engine", "this source"),
    QT_TRANSLATE_NOOP("Engine", "The plugin could not start it"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for pictures"),
    QT_TRANSLATE_NOOP("Engine", "No application chosen"),
    QT_TRANSLATE_NOOP("Engine", "Starting the browser"),
    QT_TRANSLATE_NOOP("Engine", "COM is not available"),
    QT_TRANSLATE_NOOP("Engine", "The Microsoft Edge WebView2 runtime is not installed"),
    QT_TRANSLATE_NOOP("Engine", "The browser did not start"),
    QT_TRANSLATE_NOOP("Engine", "The page could not open"),
    QT_TRANSLATE_NOOP("Engine", "The page cannot be drawn"),
    QT_TRANSLATE_NOOP("Engine", "Loading"),
    QT_TRANSLATE_NOOP("Engine", "The page cannot be captured"),
    QT_TRANSLATE_NOOP("Engine", "No sound found for the camera"),
    QT_TRANSLATE_NOOP("Engine", "No camera found"),
    QT_TRANSLATE_NOOP("Engine", "Camera unavailable (in use or disconnected)"),
    QT_TRANSLATE_NOOP("Engine", "Camera could not be opened"),
    QT_TRANSLATE_NOOP("Engine", "Camera format not supported"),
    QT_TRANSLATE_NOOP("Engine", "Camera did not start (no signal, or in use by another program)"),
    QT_TRANSLATE_NOOP("Engine", "Camera stopped"),
    QT_TRANSLATE_NOOP("Engine", "The mode chosen is not available"),
    QT_TRANSLATE_NOOP("Engine", "Opening"),
    QT_TRANSLATE_NOOP("Engine", "Browser page"),
    QT_TRANSLATE_NOOP("Engine", "Display capture"),
    QT_TRANSLATE_NOOP("Engine", "Window capture"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for the window"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for the display"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for the first frame"),
    QT_TRANSLATE_NOOP("Engine", "Windows Graphics Capture is not supported on this system"),
    QT_TRANSLATE_NOOP("Engine", "Could not read the image"),
    QT_TRANSLATE_NOOP("Engine", "Could not decode the image"),
    QT_TRANSLATE_NOOP("Engine", "Could not convert the image"),
    QT_TRANSLATE_NOOP("Engine", "Preloading video to RAM"),
    QT_TRANSLATE_NOOP("Engine", "Closed while inactive"),
    QT_TRANSLATE_NOOP("Engine", "Connecting"),
    QT_TRANSLATE_NOOP("Engine", "No picture or sound"),
    QT_TRANSLATE_NOOP("Engine", "No decoder for its picture or sound"),
    QT_TRANSLATE_NOOP("Engine", "Playing"),
    QT_TRANSLATE_NOOP("Engine", "No file chosen"),
    QT_TRANSLATE_NOOP("Engine", "Reconnecting"),
    QT_TRANSLATE_NOOP("Engine", "Stream ended"),
    QT_TRANSLATE_NOOP("Engine", "Media"),
    QT_TRANSLATE_NOOP("Engine", "No NDI source chosen"),
    QT_TRANSLATE_NOOP("Engine", "Could not create an NDI receiver"),
    QT_TRANSLATE_NOOP("Engine", "Connection lost; reconnecting"),
    QT_TRANSLATE_NOOP("Engine", "NDI does not run on this processor"),
    QT_TRANSLATE_NOOP("Engine", "The NDI runtime is too old (NDI 6 needed)"),
    QT_TRANSLATE_NOOP("Engine", "Scene"),
    QT_TRANSLATE_NOOP("Engine", "No scene chosen"),
    QT_TRANSLATE_NOOP("Engine", "No images"),
    QT_TRANSLATE_NOOP("Engine", "None of the images can be read"),
    QT_TRANSLATE_NOOP("Engine", "Could not create a shared fence"),
    QT_TRANSLATE_NOOP("Engine", "Could not open the title's shared textures"),
    QT_TRANSLATE_NOOP("Engine", "Graphics unavailable"),
    QT_TRANSLATE_NOOP("Engine", "Ready"),
    QT_TRANSLATE_NOOP("Engine", "Cue pending"),
    QT_TRANSLATE_NOOP("Engine", "Ending"),
    QT_TRANSLATE_NOOP("Engine", "Starting Graphics"),
    QT_TRANSLATE_NOOP("Engine", "Connected"),
    QT_TRANSLATE_NOOP("Engine", "Missing"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: too many scene masks, texts and live screens"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: the shape of an object changes every frame"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing"),
};

/* ...and those with parts that vary (%1, %2), the specific ones first. */
const char *const kEnginePatterns[] = {
    QT_TRANSLATE_NOOP("Engine", "Capturing (ASIO, %1 inputs, %2 samples)"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device's sample format is not supported (%1)"),
    QT_TRANSLATE_NOOP("Engine", "The ASIO device has %1 inputs only"),
    QT_TRANSLATE_NOOP("Engine", "Could not open the %1 encoder"),
    QT_TRANSLATE_NOOP("Engine", "Unsupported output: %1"),
    QT_TRANSLATE_NOOP("Engine", "Could not connect: %1"),
    QT_TRANSLATE_NOOP("Engine", "Could not create the file: %1"),
    QT_TRANSLATE_NOOP("Engine", "The server or file refused the stream: %1"),
    QT_TRANSLATE_NOOP("Engine", "Connection lost: %1"),
    QT_TRANSLATE_NOOP("Engine", "Write failed: %1"),
    QT_TRANSLATE_NOOP("Engine", "Windows could not load it (error %1)"),
    QT_TRANSLATE_NOOP("Engine", "It is built for API version %1, this is %2"),
    QT_TRANSLATE_NOOP("Engine", "The plugin for %1 is not installed or is turned off"),
    /* What a plugin offers (Settings > Plugins) */
    QT_TRANSLATE_NOOP("Engine", "audio filter %1"),
    QT_TRANSLATE_NOOP("Engine", "video filter %1"),
    QT_TRANSLATE_NOOP("Engine", "source %1"),
    QT_TRANSLATE_NOOP("Engine", "dock %1"),
    QT_TRANSLATE_NOOP("Engine", "settings page %1"),
    QT_TRANSLATE_NOOP("Engine", "remote requests of vendor %1"),
    QT_TRANSLATE_NOOP("Engine", "The page did not load (error %1)"),
    QT_TRANSLATE_NOOP("Engine", "Camera stopped (%1)"),
    QT_TRANSLATE_NOOP("Engine", "No new pictures for %1 s"),
    QT_TRANSLATE_NOOP("Engine", "Dropping pictures (%1 in %2 s)"),
    QT_TRANSLATE_NOOP("Engine", "Uneven delivery (±%1 ms)"),
    QT_TRANSLATE_NOOP("Engine", "The NDI 6 runtime is not installed (%1)"),
    QT_TRANSLATE_NOOP("Engine", "Graphics late: %1"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: %1 has a matte"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: %1 has an effect"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: %1 is partly transparent"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: %1 does not stand upright"),
    QT_TRANSLATE_NOOP("Engine", "No ray tracing: %1 is a kind of layer it cannot draw"),
    QT_TRANSLATE_NOOP("Engine", "On air · %1"),
    QT_TRANSLATE_NOOP("Engine", "Another source has the name %1"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for a publisher on port %1"),
    QT_TRANSLATE_NOOP("Engine", "Connecting to %1"),
    QT_TRANSLATE_NOOP("Engine", "Waiting for %1"),
};

QString s_current = QStringLiteral("en");

} // namespace

Languages *Languages::instance()
{
    static Languages *instance = new Languages;
    return instance;
}

Languages *Languages::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(instance(), QQmlEngine::CppOwnership);
    return instance();
}

void Languages::install()
{
    s_current = instance()->resolve(AppSettings::instance()->value(QStringLiteral("language")).toString());
    if (s_current == QLatin1String("en"))
        return;
    auto *translator = new QTranslator(qApp);
    if (translator->load(QStringLiteral(":/i18n/flux-broadcaster_%1.qm").arg(s_current)))
        qApp->installTranslator(translator);
    else
        s_current = QStringLiteral("en");
}

QVariantList Languages::available() const
{
    const auto entry = [](const QString &value, const QString &label) {
        return QVariantMap{{QStringLiteral("value"), value}, {QStringLiteral("label"), label}};
    };
    return {entry(QString(), tr("System")), entry(QStringLiteral("en"), QStringLiteral("English")),
            entry(QStringLiteral("el"), QStringLiteral("Ελληνικά"))};
}

QString Languages::current() const
{
    return s_current;
}

QString Languages::resolve(const QString &choice) const
{
    if (choice == QLatin1String("en") || choice == QLatin1String("el"))
        return choice;
    const QStringList preferred = QLocale::system().uiLanguages();
    return !preferred.isEmpty() && preferred.constFirst().startsWith(QLatin1String("el")) ? QStringLiteral("el")
                                                                                        : QStringLiteral("en");
}

namespace flux::broadcaster::ui {

QString engineText(const QString &text)
{
    if (text.isEmpty() || s_current == QLatin1String("en"))
        return text;
    for (const char *source : kEngineTexts) {
        if (text == QString::fromUtf8(source))
            return QCoreApplication::translate("Engine", source);
    }
    struct Pattern {
        const char *source;
        QRegularExpression match;
    };
    static const std::vector<Pattern> patterns = [] {
        std::vector<Pattern> made;
        for (const char *source : kEnginePatterns) {
            QString expression = QRegularExpression::escape(QString::fromUtf8(source));
            expression.replace(QRegularExpression(QStringLiteral("\\\\%\\d")), QStringLiteral("(.+?)"));
            made.push_back({source, QRegularExpression(QRegularExpression::anchoredPattern(expression))});
        }
        return made;
    }();
    for (const Pattern &pattern : patterns) {
        const QRegularExpressionMatch found = pattern.match.match(text);
        if (!found.hasMatch())
            continue;
        QString translated = QCoreApplication::translate("Engine", pattern.source);
        /* %1 before %2; a part that is itself a known text is translated. */
        if (found.lastCapturedIndex() == 2)
            return translated.arg(engineText(found.captured(1)), engineText(found.captured(2)));
        return translated.arg(engineText(found.captured(1)));
    }
    /* A state and what it adds ("Ready · 1920×1080 · Graphics late: …"). */
    const QString separator = QStringLiteral(" · ");
    if (const qsizetype at = text.indexOf(separator); at >= 0)
        return engineText(text.left(at)) + separator + engineText(text.mid(at + separator.size()));
    return text;
}

} // namespace flux::broadcaster::ui
