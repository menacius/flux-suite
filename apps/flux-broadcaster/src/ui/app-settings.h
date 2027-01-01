#pragma once

/* Settings of the app itself, whatever the scene collection and profile:
 * settings.json in the data folder (Workspace's, so FLUX_BROADCASTER_DATA
 * moves it too).
 *   confirmExit     ask before closing while an output runs (default true)
 *   recordFolder    where new recording and replay outputs save (default:
 *                   the Videos folder)
 *   startMaximized  open the window maximised (default true)
 *   windowScreen    the display the main window was last moved to
 *                   (flux-window-screen.h); none: the system's main one
 *   keepAwake       while the app runs the computer does not sleep and the
 *                   screens stay on (default false)
 *   motionRayTracing  virtual sets of graphics are ray traced (default true)
 *   rayReconstruction  ray traced sets leave their noise to DLSS Ray
 *                   Reconstruction (default false)
 *   upscaler        ray traced sets are drawn smaller and upscaled: "off"
 *                   (default), "dlss" or "fsr"
 *   upscaleQuality  by how much: 0 full size, 1 quality (default), 2 balanced,
 *                   3 performance, 4 ultra performance
 *   rayPasses       passes a frame of a graphics virtual set whose picture is
 *                   not finished, 1 to 4 (default 2)
 *   theme, uiScale  the look and the size of the interface (ThemeManager)
 *   thumbnailInterval  seconds between redraws of a scene thumbnail (default
 *                   0: whenever its turn comes; -1: once, when the app opens,
 *                   and again on "Refresh now")
 *   projectorResolution, projectorFps, projectorOnTop, projectorHideCursor,
 *   projectorBorderless, projectorRestore
 *                   the projectors (ProjectorManager.qml); projectorsOpen is
 *                   what was open, for projectorRestore
 *   projectorScreens  what each display shows by itself (Screens.qml)
 *   timers...       the timers on projectors (ProjectorTimers)
 *   peakClearSeconds  seconds after its last peak that a channel's peak mark
 *                   in the mixer clears itself (default 0: only by a click)
 *   colorRecent     the colour selector's recent colours ("#RRGGBB[AA]")
 *   colorPickerMode the colour picker's numbers: 0 RGB, 1 HSB
 *   deviceNames     the user's names for devices, { id: name }: cameras by
 *                   symbolic link, audio endpoints and ASIO drivers by id
 *                   (Settings → Devices; media::set_device_names)
 *   pluginsDisabled the plugins that are not loaded, by DLL name: {name:
 *                   {title, version, author, description, offers, icon}},
 *                   as they were when turned off (EngineController::plugins)
 *   setupPending    the setup wizard opens with the window (SetupWizard.qml):
 *                   set on a new install, cleared when it is finished or
 *                   skipped
 *   speedTest       the last internet speed test: {downloadKbps, uploadKbps,
 *                   latencyMs, jitterMs, at} (SpeedTest)
 *   remoteEnabled, remotePort, remoteAuth, remotePassword
 *                   the remote API (RemoteServer): off, 4455, on, made on
 *                   first use
 * QML reads `values` and writes with setValue(). */

#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

class AppSettings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantMap values READ values NOTIFY changed)
    /* The data folder, for the About page. */
    Q_PROPERTY(QString dataFolder READ dataFolder CONSTANT)

public:
    static AppSettings *instance();
    static AppSettings *create(QQmlEngine *, QJSEngine *);

    QVariantMap values() const;
    QVariant value(const QString &key) const { return values().value(key); }
    QString dataFolder() const;

    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);
    Q_INVOKABLE void resetValue(const QString &key);
    Q_INVOKABLE void openDataFolder() const;
    /* Once the program has closed, start it again: 1 as usual, 2 in safe
     * mode (safe-mode.h), 0 not after all. */
    Q_INVOKABLE void setRestart(int how);

signals:
    void changed();

private:
    AppSettings();
    QString path() const;
    void save() const;

    QVariantMap m_values; /* only what differs from the defaults */
};
