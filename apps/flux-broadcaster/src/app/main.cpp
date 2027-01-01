#include "ui/transition-preview.h"
#include "engine/engine.h"
#include "engine/plugins/plugin-manager.h"
#include "engine/safe-mode.h"
#include "ui/content-store.h"
#include "engine/sources/browser-source.h"
#include "engine/sources/source.h"
#include "remote/remote-server.h"
#include "ui/app-settings.h"
#include "ui/engine-controller.h"
#include "ui/language.h"
#include "ui/plugin-bridge.h"
#include "ui/theme-manager.h"
#include "ui/vst3-catalog.h"
#include "ui/workspace.h"

#include "flux-brand-card.h"
#include "flux-theme-tokens.h"
#include "flux-window-screen.h"

#include <cstring>
#include <string>

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickGraphicsConfiguration>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QEventLoop>
#include <QTimer>
#include <QQuickGraphicsDevice>
#include <QQuickStyle>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <memory>
#include <utility>

#include <windows.h>

namespace {

/* A text field keeps its focus until Esc, unless a click elsewhere takes it
 * away. This takes it away: a press outside the field that has the focus in a
 * window lets go of it (which finishes the edit), in every window and popup. */
class ReleaseTextFocus : public QObject
{
public:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::MouseButtonPress)
            return false;
        const auto *window = qobject_cast<QQuickWindow *>(watched);
        if (!window)
            return false;
        QQuickItem *focused = window->activeFocusItem();
        if (!focused || !(focused->inherits("QQuickTextInput") || focused->inherits("QQuickTextEdit")))
            return false;
        const QPointF at = static_cast<QMouseEvent *>(event)->position();
        const QRectF area = focused->mapRectToScene(QRectF(0, 0, focused->width(), focused->height()));
        if (!area.contains(at))
            focused->setFocus(false, Qt::MouseFocusReason);
        return false;
    }
};

/* D3D12 unless FLUX_BROADCASTER_RHI names another backend. Only D3D12 can
 * share the engine's device; the others leave the monitors black. */
QSGRendererInterface::GraphicsApi requested_graphics_api()
{
    const QByteArray name = qgetenv("FLUX_BROADCASTER_RHI").toLower();
    if (name == "vulkan")
        return QSGRendererInterface::Vulkan;
    if (name == "d3d11")
        return QSGRendererInterface::Direct3D11;
    if (name == "opengl")
        return QSGRendererInterface::OpenGL;
    return QSGRendererInterface::Direct3D12;
}

/* The Flux Suite splash card (the one Flux Motion and Flux Encoder show),
 * in the Broadcaster's blue. */
flux::brand::CardSpec card_spec()
{
    flux::brand::CardSpec spec;
    spec.product = QStringLiteral("Flux Broadcaster");
    spec.tagline = QCoreApplication::translate("main", "Live production and streaming");
    spec.version = QStringLiteral("v") + QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION);
    const QString development = QStringLiteral(FLUX_BROADCASTER_DEVELOPMENT_VERSION);
    if (!development.isEmpty())
        spec.build = QCoreApplication::translate("main", "Development Version %1").arg(development);
    spec.copyright = QStringLiteral("© 2026 OMNIATV. All rights reserved.");
    spec.iconPath = QStringLiteral(":/flux-broadcaster-icon.svg");
    spec.accent = QColor(QLatin1String(flux::theme::kBroadcasterAccent.accent_bright));
    return spec;
}

/* Keeps the interface drawing while a window is moved or resized.
 *
 * Dragging a window's title bar or border runs the system's own move/size
 * loop on the interface thread. Qt's posted events (which drive the Qt Quick
 * render loop, so the monitors and every animation) then wait for a WM_TIMER,
 * and Windows delivers WM_TIMER only when no other message is queued: as long
 * as the mouse moves, everything stops. While such a loop runs, this sends
 * the posted events on each message the loop dispatches to the window
 * (WM_MOVING, WM_SIZING, WM_WINDOWPOSCHANGED...), at most every 4 ms. The
 * engine itself has its own thread and never stopped.
 *
 * Pressing a title bar button (close, minimise, maximise) runs another such
 * loop, one that dispatches nothing until the mouse button is let go: the
 * press is taken here instead, and the button acts on the release over it. */
class MoveLoopPump : public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const MSG *msg = static_cast<const MSG *>(message);
        const auto titleButton = [](WPARAM hit) { return hit == HTCLOSE || hit == HTMINBUTTON || hit == HTMAXBUTTON; };
        switch (msg->message) {
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (!titleButton(msg->wParam))
                break;
            m_pressed = msg->hwnd;
            m_button = msg->wParam;
            return true;
        case WM_NCLBUTTONUP: {
            const HWND pressed = std::exchange(m_pressed, nullptr);
            if (pressed != msg->hwnd || msg->wParam != m_button || !titleButton(msg->wParam))
                break;
            const WPARAM command = m_button == HTCLOSE       ? SC_CLOSE
                                   : m_button == HTMINBUTTON ? SC_MINIMIZE
                                   : IsZoomed(msg->hwnd)     ? SC_RESTORE
                                                             : SC_MAXIMIZE;
            PostMessageW(msg->hwnd, WM_SYSCOMMAND, command, 0);
            return true;
        }
        case WM_LBUTTONUP:
            m_pressed = nullptr;
            break;
        case WM_ENTERSIZEMOVE:
            m_inLoop = true;
            break;
        case WM_EXITSIZEMOVE:
            m_inLoop = false;
            break;
        default:
            if (m_inLoop && !m_pumping) {
                const ULONGLONG now = GetTickCount64();
                if (now - m_last >= 4) {
                    m_last = now;
                    m_pumping = true;
                    QCoreApplication::sendPostedEvents();
                    m_pumping = false;
                }
            }
            break;
        }
        return false;
    }

private:
    bool m_inLoop = false;
    bool m_pumping = false;
    ULONGLONG m_last = 0;
    HWND m_pressed = nullptr; /* the window whose title button is held */
    WPARAM m_button = 0;
};

/* "running" in the data folder holds the program's process id while it runs:
 * found at a start, with that process gone, it did not close properly. */
bool process_alive(DWORD id)
{
    const HANDLE process = id ? OpenProcess(SYNCHRONIZE, FALSE, id) : nullptr;
    if (!process)
        return false;
    const bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
}

} // namespace

/* A line with the time since the program was started, for measuring it. */
void startup_note(const char *what)
{
    FILETIME created{}, exited, kernel, user, now{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME &t) { return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    std::fprintf(stderr, "[startup] %.2f s: %s\n", double(ticks(now) - ticks(created)) / 1e7, what);
    std::fflush(stderr);
}

/* Runs the interface's events until no source has been starting for a second,
 * at most 45 s: one that never gets there must not keep the program shut. */
void wait_for_sources(const flux::broadcaster::engine::Engine &engine, flux::brand::SplashScreen *splash)
{
    QEventLoop loop;
    QElapsedTimer since, quiet;
    since.start();
    quiet.start();
    int shown = -1;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        const int count = engine.startingSources();
        if (count > 0)
            quiet.restart();
        if (quiet.elapsed() >= 1000 || since.elapsed() >= 45000) {
            loop.quit();
        } else if (splash && count > 0 && count != shown) {
            shown = count;
            splash->setProgress(92, QCoreApplication::translate("main", "Loading sources and graphics… (%1 left)")
                                        .arg(count));
        }
    });
    poll.start(100);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

int main(int argc, char *argv[])
{
    /* Asked what a VST3 file holds (see vst3-catalog). */
    if (argc == 3 && std::strcmp(argv[1], "--vst3-scan") == 0)
        return vst3ScanMain(QString::fromLocal8Bit(argv[2]));

    /* Started again by itself: once the one before has closed. */
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--safe-mode") == 0)
            flux::broadcaster::g_safeMode = true;
        else if (std::strcmp(argv[i], "--wait-for") == 0 && i + 1 < argc) {
            if (const HANDLE before = OpenProcess(SYNCHRONIZE, FALSE, DWORD(std::strtoul(argv[++i], nullptr, 10)))) {
                WaitForSingleObject(before, 60000);
                CloseHandle(before);
            }
        }
    }

    const QSGRendererInterface::GraphicsApi api = requested_graphics_api();
    QQuickWindow::setGraphicsApi(api);

    /* The names first: they place the data folder, where settings.json
     * holds the UI scale, which must be set before the application object. */
    QGuiApplication::setApplicationName(QStringLiteral("Flux Broadcaster"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    ThemeManager::applyStartupScale();

    QApplication app(argc, argv);
    MoveLoopPump moveLoopPump;
    ReleaseTextFocus releaseTextFocus;
    app.installEventFilter(&releaseTextFocus);
    app.installNativeEventFilter(&moveLoopPump);
    QGuiApplication::setApplicationVersion(QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/flux-broadcaster-icon.svg")));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    /* Before the first text is made. */
    Languages::install();
    /* The theme: whatever the style draws by itself (tooltips, plain popups)
     * takes its colours and font too. */
    ThemeManager::instance();

    /* The splash, from start-up until the window has drawn its first frame.
     * Not for unattended runs that start minimised. */
    std::unique_ptr<flux::brand::SplashScreen> splash;
    if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") != 1) {
        splash = std::make_unique<flux::brand::SplashScreen>(card_spec());
        splash->setPumpEvents(true);
        splash->move(flux::window_screen::to_open_on(AppSettings::instance()->value(QStringLiteral("windowScreen")).toMap())->geometry().center() - splash->rect().center());
        splash->show();
        splash->setProgress(5, QCoreApplication::translate("main", "Starting the GPU engine…"));
        startup_note("splash shown");
    }
    const auto progress = [&splash](int percent, const QString &status) {
        if (splash)
            splash->setProgress(percent, status);
    };

    /* The engine owns the GPU device; it outlives the interface, which is
     * destroyed first (declared after it). */
    std::unique_ptr<flux::broadcaster::engine::Engine> engine;
    try {
        engine = std::make_unique<flux::broadcaster::engine::Engine>();
    } catch (const std::exception &e) {
        splash.reset();
        const QString message = QCoreApplication::translate("main", "Flux Broadcaster needs a Direct3D 12 GPU.\n\n%1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(message.utf16()), L"Flux Broadcaster",
                    MB_ICONERROR | MB_OK);
        return 1;
    }
    EngineController::setEngine(engine.get());
    /* Sources load behind the splash, and play once the window is open. */
    flux::broadcaster::engine::g_sourcesHeld = true;

    const QString runningPath = Workspace::instance()->dataRoot() + QStringLiteral("/running");
    bool ownsMarker = true;
    {
        QFile marker(runningPath);
        if (marker.open(QIODevice::ReadOnly)) {
            const DWORD before = marker.readAll().trimmed().toUInt();
            marker.close();
            if (process_alive(before)) {
                ownsMarker = false; /* a second one, beside it */
            } else if (!flux::broadcaster::safe_mode() &&
                       qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") != 1) {
                const QString question = QCoreApplication::translate(
                    "main", "Flux Broadcaster did not close properly the last time.\n\nStart in safe mode, without "
                            "plugins, VST3 effects and browser docks? Nothing is removed.");
                if (MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(question.utf16()), L"Flux Broadcaster",
                                MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2 | MB_TOPMOST | MB_SETFOREGROUND) == IDYES)
                    flux::broadcaster::g_safeMode = true;
            }
        }
        if (ownsMarker && marker.open(QIODevice::WriteOnly | QIODevice::Truncate))
            marker.write(QByteArray::number(qulonglong(GetCurrentProcessId())));
    }
    flux::broadcaster::engine::set_browser_data_folder(
        (Workspace::instance()->dataRoot() + QStringLiteral("/browser")).toStdString());
    engine->start();

    /* Plugins, before the scene collection loads: the program's own folder,
     * then the data folder's. */
    progress(30, QCoreApplication::translate("main", "Loading plugins…"));
    {
        auto &plugins = flux::broadcaster::engine::PluginManager::instance();
        flux::broadcaster::ui::install_plugin_services();
        std::vector<std::string> off;
        const QStringList disabled = AppSettings::instance()->value(QStringLiteral("pluginsDisabled")).toMap().keys();
        for (const QString &name : disabled)
            off.push_back(name.toStdString());
        plugins.setDisabled(off);
        /* Downloaded or removed since the last start (ui/content-store.h). */
        ContentStore::applyPending();
        if (!flux::broadcaster::safe_mode()) {
            plugins.loadFolder((QCoreApplication::applicationDirPath() + QStringLiteral("/plugins")).toStdString());
            plugins.loadFolder((Workspace::instance()->dataRoot() + QStringLiteral("/plugins")).toStdString());
        }
    }

    int result = 0;
    {
        QQmlApplicationEngine qml;
        qml.rootContext()->setContextProperty(QStringLiteral("fluxSafeMode"), flux::broadcaster::safe_mode());
        qml.rootContext()->setContextProperty(QStringLiteral("fluxVersion"),
                                              QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
        qml.rootContext()->setContextProperty(QStringLiteral("fluxDevelopmentVersion"),
                                              QStringLiteral(FLUX_BROADCASTER_DEVELOPMENT_VERSION));
        QObject::connect(&qml, &QQmlApplicationEngine::objectCreationFailed, &app,
                         [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
        qml.addImageProvider(QStringLiteral("scenes"), new SceneThumbnailProvider);
        qml.addImageProvider(QStringLiteral("filters"), new FilterPictureProvider);
        qml.addImageProvider(QStringLiteral("transition"), new TransitionPreviewProvider);
        qml.addImageProvider(QStringLiteral("fluxicon"), new ThemeIconProvider);
        progress(45, QCoreApplication::translate("main", "Loading the scene collection and the interface…"));
        qml.loadFromModule("Flux.Broadcaster", "Main");
        if (qml.rootObjects().isEmpty()) {
            splash.reset();
            engine->stop();
            return 1;
        }

        /* The graphics device and timestamps must be set before the window
         * is first shown. */
        progress(90, QCoreApplication::translate("main", "Opening the window…"));
        if (auto *window = qobject_cast<QQuickWindow *>(qml.rootObjects().constFirst())) {
            /* The splash goes once the window has drawn a frame. */
            if (splash) {
                QObject::connect(window, &QQuickWindow::frameSwapped, splash.get(),
                                 [&splash] {
                                     splash->setProgress(100, QCoreApplication::translate("main", "Ready"));
                                     splash->close();
                                 }, Qt::SingleShotConnection);
            }
            if (api == QSGRendererInterface::Direct3D12) {
                window->setGraphicsDevice(QQuickGraphicsDevice::fromDeviceAndContext(
                    engine->context().device(), engine->context().interfaceQueue()));
            }
            QQuickGraphicsConfiguration config = window->graphicsConfiguration();
            config.setTimestamps(true);
            window->setGraphicsConfiguration(config);
            /* No window before the sources are ready: nothing can be put on
             * air, or watched stuttering, while they still load. */
            progress(92, QCoreApplication::translate("main", "Loading sources and graphics…"));
            startup_note("interface loaded");
            wait_for_sources(*engine, splash.get());
            startup_note("sources ready");
            const auto play = [] {
                if (flux::broadcaster::engine::g_sourcesHeld.exchange(false))
                    startup_note("window open, sources play");
            };
            QObject::connect(window, &QQuickWindow::frameSwapped, window, play, Qt::SingleShotConnection);
            /* A window that draws nothing (minimised, covered) must not keep them. */
            QTimer::singleShot(2000, window, play);
            /* On the display it was on. */
            flux::window_screen::place(window, flux::window_screen::to_open_on(AppSettings::instance()->value(QStringLiteral("windowScreen")).toMap()));
            flux::window_screen::follow(window, [](const QVariantMap &screen) {
                AppSettings::instance()->setValue(QStringLiteral("windowScreen"), screen);
            });
            /* FLUX_BROADCASTER_START_MINIMIZED=1: long unattended test runs. */
            if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") == 1)
                window->showMinimized();
            else if (AppSettings::instance()->value(QStringLiteral("startMaximized")).toBool())
                window->showMaximized();
            else
                window->show();
            /* The projectors and dock windows follow. */
            window->setProperty("appReady", true);
        } else {
            flux::broadcaster::engine::g_sourcesHeld = false;
        }

        /* The remote API, now that the controllers exist. */
        RemoteServer::instance()->start();
        QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { RemoteServer::instance()->shutdown(); });

        result = app.exec();
        splash.reset();
    }
    engine->stop();
    if (ownsMarker)
        QFile::remove(runningPath);
    if (const int again = app.property("fluxRestart").toInt()) {
        QStringList arguments{QStringLiteral("--wait-for"), QString::number(qulonglong(GetCurrentProcessId()))};
        if (again == 2)
            arguments << QStringLiteral("--safe-mode");
        QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments);
    }
    return result;
}
