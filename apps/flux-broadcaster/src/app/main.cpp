#include "ui/transition-preview.h"
#include "engine/engine.h"
#include "engine/plugins/plugin-manager.h"
#include "engine/sources/browser-source.h"
#include "remote/remote-server.h"
#include "ui/app-settings.h"
#include "ui/engine-controller.h"
#include "ui/workspace.h"

#include "flux-brand-card.h"
#include "flux-theme-tokens.h"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QIcon>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickGraphicsConfiguration>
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
    spec.tagline = QStringLiteral("Live production and streaming");
    spec.version = QStringLiteral("v.") + QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION);
    const QString development = QStringLiteral(FLUX_BROADCASTER_DEVELOPMENT_VERSION);
    if (!development.isEmpty())
        spec.build = QStringLiteral("Development Version ") + development;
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

/* The colours of qml/Theme.qml, for what Qt draws from the palette. */
QPalette dark_palette()
{
    const QColor window(0x1e, 0x1e, 0x21), raised(0x29, 0x29, 0x2e), button(0x2a, 0x2a, 0x2f);
    const QColor input(0x17, 0x17, 0x1a), text(0xd8, 0xd8, 0xdd), bright(0xf2, 0xf2, 0xf5);
    const QColor muted(0x92, 0x92, 0x9b), disabled(0x6c, 0x6c, 0x74), border(0x46, 0x46, 0x4e);
    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, input);
    palette.setColor(QPalette::AlternateBase, raised);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::PlaceholderText, muted);
    palette.setColor(QPalette::Button, button);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, bright);
    palette.setColor(QPalette::ToolTipBase, raised);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Highlight, QColor(0x2f, 0x7d, 0xf6));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, QColor(0x5a, 0xa2, 0xff));
    palette.setColor(QPalette::Light, raised);
    palette.setColor(QPalette::Midlight, button);
    palette.setColor(QPalette::Mid, border);
    palette.setColor(QPalette::Dark, border); /* the tooltip's frame */
    palette.setColor(QPalette::Shadow, Qt::black);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, disabled);
    return palette;
}

} // namespace

int main(int argc, char *argv[])
{
    const QSGRendererInterface::GraphicsApi api = requested_graphics_api();
    QQuickWindow::setGraphicsApi(api);

    QApplication app(argc, argv);
    MoveLoopPump moveLoopPump;
    ReleaseTextFocus releaseTextFocus;
    app.installEventFilter(&releaseTextFocus);
    app.installNativeEventFilter(&moveLoopPump);
    QGuiApplication::setApplicationName(QStringLiteral("Flux Broadcaster"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    QGuiApplication::setApplicationVersion(QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/flux-broadcaster-icon.svg")));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    /* Whatever the style draws by itself (tooltips, plain popups) takes the
     * theme's dark colours (qml/Theme.qml), not the light defaults. */
    QGuiApplication::setPalette(dark_palette());

    /* The splash, from start-up until the window has drawn its first frame.
     * Not for unattended runs that start minimised. */
    std::unique_ptr<flux::brand::SplashScreen> splash;
    if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") != 1) {
        splash = std::make_unique<flux::brand::SplashScreen>(card_spec());
        splash->setPumpEvents(true);
        splash->show();
        splash->setProgress(5, QStringLiteral("Starting the GPU engine…"));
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
        const QString message = QStringLiteral("Flux Broadcaster needs a Direct3D 12 GPU.\n\n%1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(message.utf16()), L"Flux Broadcaster",
                    MB_ICONERROR | MB_OK);
        return 1;
    }
    EngineController::setEngine(engine.get());
    flux::broadcaster::engine::set_browser_data_folder(
        (Workspace::instance()->dataRoot() + QStringLiteral("/browser")).toStdString());
    engine->start();

    /* Plugins, before the scene collection loads: the program's own folder,
     * then the data folder's. */
    progress(30, QStringLiteral("Loading plugins…"));
    {
        auto &plugins = flux::broadcaster::engine::PluginManager::instance();
        plugins.loadFolder((QCoreApplication::applicationDirPath() + QStringLiteral("/plugins")).toStdString());
        plugins.loadFolder((Workspace::instance()->dataRoot() + QStringLiteral("/plugins")).toStdString());
    }

    int result = 0;
    {
        QQmlApplicationEngine qml;
        qml.rootContext()->setContextProperty(QStringLiteral("fluxVersion"),
                                              QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
        qml.rootContext()->setContextProperty(QStringLiteral("fluxDevelopmentVersion"),
                                              QStringLiteral(FLUX_BROADCASTER_DEVELOPMENT_VERSION));
        QObject::connect(&qml, &QQmlApplicationEngine::objectCreationFailed, &app,
                         [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
        qml.addImageProvider(QStringLiteral("scenes"), new SceneThumbnailProvider);
        qml.addImageProvider(QStringLiteral("transition"), new TransitionPreviewProvider);
        progress(45, QStringLiteral("Loading the scene collection and the interface…"));
        qml.loadFromModule("Flux.Broadcaster", "Main");
        if (qml.rootObjects().isEmpty()) {
            splash.reset();
            engine->stop();
            return 1;
        }

        /* The graphics device and timestamps must be set before the window
         * is first shown. */
        progress(90, QStringLiteral("Opening the window…"));
        if (auto *window = qobject_cast<QQuickWindow *>(qml.rootObjects().constFirst())) {
            /* The splash goes once the window has drawn a frame. */
            if (splash) {
                QObject::connect(window, &QQuickWindow::frameSwapped, splash.get(),
                                 [&splash] {
                                     splash->setProgress(100, QStringLiteral("Ready"));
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
            /* FLUX_BROADCASTER_START_MINIMIZED=1: long unattended test runs. */
            if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") == 1)
                window->showMinimized();
            else if (AppSettings::instance()->value(QStringLiteral("startMaximized")).toBool())
                window->showMaximized();
            else
                window->show();
        }

        /* The remote API, now that the controllers exist. */
        RemoteServer::instance()->start();
        QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { RemoteServer::instance()->shutdown(); });

        result = app.exec();
        splash.reset();
    }
    engine->stop();
    return result;
}
