#include "app-settings.h"

#include "workspace.h"

#include <QJSValue>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtQml/qqmlengine.h>

#include <windows.h>

namespace {

AppSettings *g_settings = nullptr;

QVariantMap defaults()
{
    return {
        {QStringLiteral("confirmExit"), true},
        {QStringLiteral("recordFolder"), QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)},
        {QStringLiteral("startMaximized"), true},
        {QStringLiteral("fullScreenDockWindows"), false}, /* Main.toggleFullScreen takes the dock windows too */
        {QStringLiteral("keepAwake"), false},
        {QStringLiteral("theme"), QStringLiteral("dark")}, /* ThemeManager: system, dark, light, user:<name> */
        {QStringLiteral("uiScale"), 1.0},                 /* the interface's size, from the next start */
        {QStringLiteral("language"), QString()},          /* Languages: "en", "el", or empty for Windows' */
        {QStringLiteral("previewSnap"), true},        /* PreviewEditor: snap to the canvas */
        {QStringLiteral("previewSnapEdges"), true},   /* its edges, */
        {QStringLiteral("previewSnapCenter"), true},  /* its middles, */
        {QStringLiteral("previewSnapSources"), true}, /* and the other sources */
        {QStringLiteral("previewSnapDistance"), 10},  /* from so many screen pixels */
        {QStringLiteral("previewBothCanvases"), false}, /* Monitor: the main and the vertical canvas side by side */
        {QStringLiteral("previewSpacing"), true},     /* the distances of the chosen source to the canvas's edges */
        {QStringLiteral("previewLocked"), false},     /* nothing on the preview is moved */
        {QStringLiteral("addSourceView"), QString()}, /* ViewButton: JSON {mode, listSize, gridSize} */
        {QStringLiteral("templateView"), QString()},
        {QStringLiteral("webDocks"), QVariantList()}, /* browser docks: {id, title, url} */
        {QStringLiteral("peakClearSeconds"), 0},      /* the mixer's peak lamps go out so long after the last peak; 0: by a click */
        {QStringLiteral("statusClock"), false},       /* date and time at the right of the status bar */
        {QStringLiteral("statusClockFullScreenOnly"), false},
        {QStringLiteral("previewGuides"), QString()},  /* Monitor: the guides drawn over the picture, comma separated (GuidesOverlay) */
        {QStringLiteral("guideStyles"), QStringLiteral("{}")}, /* GuideCatalog: how each guide is drawn */
        {QStringLiteral("guidesPreview"), true},      /* guides on the Preview monitor */
        {QStringLiteral("guidesProgram"), true},      /* and on the Program monitor */
        {QStringLiteral("previewAspectLock"), true},  /* and keep a source's shape */
        {QStringLiteral("thumbnailInterval"), 0.0},
        {QStringLiteral("unloadHiddenSources"), false}, /* EngineController::applyUnloadHidden */
        {QStringLiteral("hotkeyFocus"), QStringLiteral("always")}, /* always, background, focused */
        {QStringLiteral("standardHotkeys"), true},                 /* Space, Ctrl+1..9 and the other standard keys; off on a new install */
        {QStringLiteral("hotkeyStandardGlobal"), false},           /* standard keys from other programs too */
        {QStringLiteral("projectorResolution"), QString()}, /* "WxH"; empty: the canvas */
        {QStringLiteral("projectorFps"), 0},                /* 0: the canvas */
        {QStringLiteral("projectorOnTop"), false},
        {QStringLiteral("projectorHideCursor"), true},
        {QStringLiteral("projectorBorderless"), false},
        {QStringLiteral("projectorRestore"), false},
        {QStringLiteral("projectorsOpen"), QString()},
        {QStringLiteral("projectorScreens"), QString()},   /* JSON: Screens.qml */
        {QStringLiteral("multiviewLayout"), QStringLiteral("top8")},
        {QStringLiteral("multiviewSceneFps"), 15},          /* 0: the program's */
        {QStringLiteral("multiviewLabels"), true},
        {QStringLiteral("multiviewTally"), true},
        {QStringLiteral("multiviewClick"), true},
        {QStringLiteral("multiviewExcluded"), QString()},   /* JSON: scene names */
        {QStringLiteral("screenshotFolder"), QString()},    /* empty: Pictures/Flux Broadcaster */
        {QStringLiteral("timersEnabled"), false},
        {QStringLiteral("timersHiddenTargets"), QString()}, /* JSON: screens without it */
        {QStringLiteral("timersFont"), QStringLiteral("Segoe UI")},
        {QStringLiteral("timersFontSize"), 28},
        {QStringLiteral("timersTextColor"), QStringLiteral("#ffffff")},
        {QStringLiteral("timersBackgroundColor"), QStringLiteral("#000000")},
        {QStringLiteral("timersBackgroundOpacity"), 160},
        {QStringLiteral("timersPadding"), 8},
        {QStringLiteral("timersShowStreaming"), true},
        {QStringLiteral("timersShowRecording"), false},
        {QStringLiteral("timersShowMediaElapsed"), false},
        {QStringLiteral("timersShowMediaRemaining"), false},
        {QStringLiteral("timersMediaOnlyPlaying"), false},
        {QStringLiteral("timersStreamingPosition"), QStringLiteral("bottom-right")},
        {QStringLiteral("timersStreamingOffset"), 24},
        {QStringLiteral("timersRecordingPosition"), QStringLiteral("bottom-left")},
        {QStringLiteral("timersRecordingOffset"), 24},
        {QStringLiteral("timersElapsedPosition"), QStringLiteral("top-right")},
        {QStringLiteral("timersElapsedOffset"), 24},
        {QStringLiteral("timersRemainingPosition"), QStringLiteral("top-left")},
        {QStringLiteral("timersRemainingOffset"), 24},
        {QStringLiteral("timersMediaWarningSeconds"), 0},
        {QStringLiteral("timersMediaWarningColor"), QStringLiteral("#ff0000")},
        {QStringLiteral("timersMediaWarningOpacity"), 200},
        {QStringLiteral("timersTimeWarningStreaming"), false},
        {QStringLiteral("timersTimeWarningRecording"), false},
        {QStringLiteral("timersTimeWarningInterval"), 900},
        {QStringLiteral("timersTimeWarningDuration"), 5},
        {QStringLiteral("timersTimeWarningColor"), QStringLiteral("#ffaa00")},
        {QStringLiteral("timersTimeWarningOpacity"), 220},
        {QStringLiteral("reconnect"), true},          /* streams: see Muxer and OutputController */
        {QStringLiteral("reconnectDelay"), 2},        /* seconds */
        {QStringLiteral("reconnectAttempts"), 0},     /* 0: no limit */
        {QStringLiteral("reconnectTimeout"), 10},     /* seconds */
        {QStringLiteral("reconnectOnPoor"), false},
        {QStringLiteral("reconnectPoorSeconds"), 20},
        {QStringLiteral("pluginsDisabled"), QVariantMap{}},
        {QStringLiteral("setupPending"), false},      /* the setup wizard opens with the window: a new install, until it ends */
        {QStringLiteral("speedTest"), QVariantMap{}}, /* the last one: SpeedTest */
        {QStringLiteral("remoteEnabled"), false},
        {QStringLiteral("remotePort"), 4455},
        {QStringLiteral("remoteAuth"), true},
        {QStringLiteral("remotePassword"), QString()},
    };
}

/* The request is the calling thread's and ends with it: always the
 * interface's, which lives as long as the app. */
void apply_keep_awake(bool on)
{
    SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS);
}

} // namespace

AppSettings *AppSettings::instance()
{
    if (!g_settings)
        g_settings = new AppSettings;
    return g_settings;
}

AppSettings *AppSettings::create(QQmlEngine *, QJSEngine *)
{
    AppSettings *settings = instance();
    QJSEngine::setObjectOwnership(settings, QJSEngine::CppOwnership);
    return settings;
}

AppSettings::AppSettings()
{
    QFile file(path());
    if (file.open(QIODevice::ReadOnly)) {
        m_values = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    } else if (Workspace::instance()->freshInstall()) {
        /* A new install has no hotkeys until one is set. */
        m_values.insert(QStringLiteral("standardHotkeys"), false);
        m_values.insert(QStringLiteral("setupPending"), true);
        save();
    }
    apply_keep_awake(value(QStringLiteral("keepAwake")).toBool());
}

QString AppSettings::dataFolder() const
{
    return QDir::toNativeSeparators(QFileInfo(path()).absolutePath());
}

QString AppSettings::path() const
{
    return Workspace::instance()->dataRoot() + QStringLiteral("/settings.json");
}

QVariantMap AppSettings::values() const
{
    QVariantMap all = defaults();
    for (auto it = m_values.begin(); it != m_values.end(); ++it)
        all.insert(it.key(), it.value());
    return all;
}

void AppSettings::setValue(const QString &key, const QVariant &given)
{
    /* A list or object from QML arrives as a script value, which JSON would
     * write as null. */
    const QVariant value = given.metaType() == QMetaType::fromType<QJSValue>() ? given.value<QJSValue>().toVariant() : given;
    if (values().value(key) == value)
        return;
    if (defaults().value(key) == value)
        m_values.remove(key);
    else
        m_values.insert(key, value);
    save();
    if (key == QLatin1String("keepAwake"))
        apply_keep_awake(value.toBool());
    emit changed();
}

void AppSettings::resetValue(const QString &key)
{
    if (m_values.remove(key) == 0)
        return;
    save();
    if (key == QLatin1String("keepAwake"))
        apply_keep_awake(value(key).toBool());
    emit changed();
}

void AppSettings::setRestart(int how)
{
    qApp->setProperty("fluxRestart", how);
}

void AppSettings::openDataFolder() const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(dataFolder()));
}

void AppSettings::save() const
{
    QDir().mkpath(QFileInfo(path()).absolutePath());
    QSaveFile file(path());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject::fromVariantMap(m_values)).toJson());
        file.commit();
    }
}
