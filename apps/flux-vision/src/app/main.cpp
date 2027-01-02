#include "editor.h"

#include "app-settings.h"
#include "language.h"
#include "theme-manager.h"
#include "vst3-catalog.h"
#include "workspace.h"

#include "core/plugins.h"

#include "flux-brand-card.h"
#include "flux-window-screen.h"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#ifdef FLUX_VISION_DRIVER
#include <QDropEvent>
#include <QKeySequence>
#include <QMimeData>
#include <QUrl>
#include <QQmlExpression>
#include <qpa/qwindowsysteminterface.h>
#endif
#include <QQmlContext>
#include <QQuickGraphicsDevice>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QTranslator>

#include <cstring>
#include <memory>
#include <utility>

#include <windows.h>
#ifdef FLUX_VISION_DRIVER
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace {

#ifdef FLUX_VISION_DRIVER
/* Where the program was when it crashed. */
LONG WINAPI say_crash(EXCEPTION_POINTERS *what)
{
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT context = *what->ContextRecord;
    STACKFRAME64 frame = {};
    frame.AddrPC = {context.Rip, 0, AddrModeFlat};
    frame.AddrFrame = {context.Rbp, 0, AddrModeFlat};
    frame.AddrStack = {context.Rsp, 0, AddrModeFlat};
    fprintf(stderr, "crash %08lx\n", what->ExceptionRecord->ExceptionCode);
    for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr,
                                          SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++i) {
        alignas(SYMBOL_INFO) char room[sizeof(SYMBOL_INFO) + 512] = {};
        auto *symbol = reinterpret_cast<SYMBOL_INFO *>(room);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 511;
        IMAGEHLP_LINE64 line = {sizeof(IMAGEHLP_LINE64)};
        DWORD off = 0;
        SymFromAddr(process, frame.AddrPC.Offset, nullptr, symbol);
        const bool known = SymGetLineFromAddr64(process, frame.AddrPC.Offset, &off, &line);
        fprintf(stderr, "  %s  %s:%lu\n", symbol->Name, known ? line.FileName : "", known ? line.LineNumber : 0);
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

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

/* Keeps the interface drawing while a window is moved or resized.
 *
 * Dragging a window's title bar or border runs the system's own move/size
 * loop on the interface thread. Qt's posted events (which drive the Qt Quick
 * render loop, so the monitors and every animation) then wait for a WM_TIMER,
 * and Windows delivers WM_TIMER only when no other message is queued: as long
 * as the mouse moves, everything stops. While such a loop runs, this sends
 * the posted events on each message the loop dispatches to the window
 * (WM_MOVING, WM_SIZING, WM_WINDOWPOSCHANGED...), at most every 4 ms.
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

flux::brand::CardSpec card_spec()
{
    flux::brand::CardSpec spec;
    spec.product = QStringLiteral("Flux Vision");
    spec.tagline = QCoreApplication::translate("main", "Video editing");
    spec.version = QStringLiteral("v") + QStringLiteral(FLUX_VISION_SEMANTIC_VERSION);
    spec.copyright = QStringLiteral("© 2026 OMNIATV. All rights reserved.");
    spec.iconPath = QStringLiteral(":/flux-vision-icon.svg");
    spec.accent = QColor(QStringLiteral("#ffb454"));
    return spec;
}

} // namespace

int main(int argc, char *argv[])
{
    /* Asked what a VST3 file holds (see vst3-catalog). */
    if (argc == 3 && std::strcmp(argv[1], "--vst3-scan") == 0)
        return vst3ScanMain(QString::fromLocal8Bit(argv[2]));

    /* The monitors show textures of the renderer's own device: D3D12 only. */
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D12);
    /* The names first: they place the data folder, where settings.json holds
     * the UI scale, which must be set before the application object. */
    QGuiApplication::setApplicationName(QStringLiteral("Flux Vision"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    ThemeManager::applyStartupScale();

    QApplication app(argc, argv);
    MoveLoopPump moveLoopPump;
    ReleaseTextFocus releaseTextFocus;
    app.installEventFilter(&releaseTextFocus);
    app.installNativeEventFilter(&moveLoopPump);
    QGuiApplication::setApplicationVersion(QStringLiteral(FLUX_VISION_SEMANTIC_VERSION));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/flux-vision-icon.svg")));
#ifdef FLUX_VISION_DRIVER
    SetUnhandledExceptionFilter(say_crash);
#endif
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    Languages::install();
    QTranslator own;
    if (own.load(QStringLiteral(":/i18n/flux-vision_%1.qm").arg(Languages::instance()->current())))
        app.installTranslator(&own);
    ThemeManager::instance();

    auto splash = std::make_unique<flux::brand::SplashScreen>(card_spec());
    splash->setPumpEvents(true);
    splash->move(flux::window_screen::to_open_on(AppSettings::instance()->value(QStringLiteral("windowScreen")).toMap())->geometry().center() - splash->rect().center());
    splash->show();
    splash->setProgress(10, QCoreApplication::translate("main", "Starting the renderer…"));

    std::shared_ptr<flux::broadcaster::engine::D3D12Context> context;
    try {
        context = std::make_shared<flux::broadcaster::engine::D3D12Context>();
    } catch (const std::exception &e) {
        splash.reset();
        const QString message = QCoreApplication::translate("main", "Flux Vision needs a Direct3D 12 GPU.\n\n%1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(message.utf16()), L"Flux Vision", MB_ICONERROR | MB_OK);
        return 1;
    }
    splash->setProgress(40, QCoreApplication::translate("main", "Loading plugins…"));
    flux::vision::plugins::load(flux::vision::plugins::folders(),
                                AppSettings::instance()->value(QStringLiteral("pluginsDisabled")).toMap().keys());

    /* The docks' layouts beside the settings. */
    if (!qEnvironmentVariableIsSet("FLUX_VISION_LAYOUTS"))
        qputenv("FLUX_VISION_LAYOUTS", (Workspace::dataRootPath() + QStringLiteral("/layouts.json")).toUtf8());
    int result = 0;
    {
        flux::vision::Editor editor(context);
        splash->setProgress(60, QCoreApplication::translate("main", "Loading the interface…"));
        QQmlApplicationEngine qml;
        qml.rootContext()->setContextProperty(QStringLiteral("fluxVersion"), QStringLiteral(FLUX_VISION_SEMANTIC_VERSION));
        qml.addImageProvider(QStringLiteral("fluxicon"), new ThemeIconProvider);
        QObject::connect(&qml, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                         Qt::QueuedConnection);
        qml.loadFromModule("Flux.Vision", "Main");
        auto *window = qml.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(qml.rootObjects().constFirst());
        if (!window) {
            splash.reset();
            return 1;
        }
        QObject::connect(window, &QQuickWindow::frameSwapped, splash.get(), [&splash] { splash->close(); },
                         Qt::SingleShotConnection);
        window->setGraphicsDevice(QQuickGraphicsDevice::fromDeviceAndContext(context->device(), context->interfaceQueue()));
        /* On the display it was on. */
        flux::window_screen::place(window, flux::window_screen::to_open_on(AppSettings::instance()->value(QStringLiteral("windowScreen")).toMap()));
        flux::window_screen::follow(window, [](const QVariantMap &screen) {
            AppSettings::instance()->setValue(QStringLiteral("windowScreen"), screen);
        });
        const QVariant maximized = AppSettings::instance()->value(QStringLiteral("startMaximized"));
        if (!maximized.isValid() || maximized.toBool())
            window->showMaximized();
        else
            window->show();
        /* A project double-clicked in a folder. */
        for (int i = 1; i < app.arguments().size(); ++i)
            if (const QString path = app.arguments()[i]; QFileInfo(path).suffix().compare(QLatin1String("fxvp"), Qt::CaseInsensitive) == 0) {
                QTimer::singleShot(0, &editor, [&editor, path] { editor.openPath(path); });
                break;
            }
#ifdef FLUX_VISION_DRIVER
        /* For looking at the program from a script, in builds made for it:
         * "<dir>/in.js" is run in the window, its value goes to "out.txt" and
         * a picture of the window to "shot.png". */
        QTimer driver;
        const QString dir = qEnvironmentVariable("FLUX_VISION_DRIVE");
        QObject::connect(&driver, &QTimer::timeout, window, [&] {
            QFile file(dir + QStringLiteral("/in.js"));
            if (!file.open(QIODevice::ReadOnly))
                return;
            const QString text = QString::fromUtf8(file.readAll());
            file.close();
            file.remove();
            QString error, value;
            const int wait = 700;
            const auto mouse = [&](QEvent::Type type, const QStringList &at, Qt::MouseButton button, Qt::MouseButtons down) {
                const QPointF p(at[1].toDouble(), at[2].toDouble());
                Qt::KeyboardModifiers mods;
                for (const QString &m : at.mid(3))
                    mods |= m == QLatin1String("ctrl") ? Qt::ControlModifier : m == QLatin1String("shift") ? Qt::ShiftModifier : Qt::AltModifier;
                QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(window, p, window->mapToGlobal(p), down, button, type, mods);
            };
            if (text.startsWith(QLatin1Char('!'))) {
                /* "!press x y; move x y; release x y; right x y; key Ctrl+K". */
                for (const QString &part : text.mid(1).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
                    const QStringList at = part.trimmed().split(QLatin1Char(' '));
                    if (at.size() < (at[0] == QLatin1String("key") ? 2 : 3))
                        continue;
                    const bool right = at[0].startsWith(QLatin1String("right"));
                    const Qt::MouseButton button = right ? Qt::RightButton : Qt::LeftButton;
                    static Qt::MouseButtons held;
                    if (at[0] == QLatin1String("key")) {
                        const QKeyCombination k = QKeySequence(at[1])[0];
                        const QString letter = k.key() < 128 && !(k.keyboardModifiers() & ~Qt::ShiftModifier) ? QString(QChar(int(k.key()))).toLower() : QString();
                        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease})
                            QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(window, type, k.key(), k.keyboardModifiers(), letter);
                    } else if (at[0].startsWith(QLatin1String("drop:")) || at[0].startsWith(QLatin1String("ctrldrop:")) || at[0].startsWith(QLatin1String("over:"))) {
                        /* "drop:<kind>:<data, %20 for spaces> x y": let go there after a drag from a panel. */
                        const QString data = QUrl::fromPercentEncoding(at[0].section(QLatin1Char(':'), 2).toUtf8());
                        QMimeData mime;
                        if (at[0].section(QLatin1Char(':'), 1, 1) == QLatin1String("file"))
                            mime.setUrls({QUrl::fromLocalFile(data)});
                        else
                            mime.setData(QStringLiteral("application/x-flux-") + at[0].section(QLatin1Char(':'), 1, 1), data.toUtf8());
                        const auto mods = at[0].startsWith(QLatin1Char('c')) ? Qt::ControlModifier : Qt::NoModifier;
                        const QPointF p(at[1].toDouble() / window->devicePixelRatio(), at[2].toDouble() / window->devicePixelRatio());
                        QDragEnterEvent enter(p.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, mods);
                        QDragLeaveEvent before; /* one held until now */
                        QCoreApplication::sendEvent(window, &before);
                        QCoreApplication::sendEvent(window, &enter);
                        QDragMoveEvent move(p.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, mods);
                        QCoreApplication::sendEvent(window, &move);
                        if (at[0].startsWith(QLatin1String("over:")))
                            continue; /* held there */
                        QDropEvent drop(p, Qt::CopyAction, &mime, Qt::LeftButton, mods);
                        QCoreApplication::sendEvent(window, &drop);
                    } else if (at[0] == QLatin1String("move")) {
                        mouse(QEvent::MouseMove, at, Qt::NoButton, held);
                    } else {
                        if (at[0] != QLatin1String("release")) {
                            mouse(QEvent::MouseMove, at, Qt::NoButton, held);
                            held = button;
                            mouse(QEvent::MouseButtonPress, at, button, held);
                        }
                        if (at[0] != QLatin1String("press")) {
                            held = {};
                            mouse(QEvent::MouseButtonRelease, at, button, held);
                        }
                    }
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
                }
            } else {
                QQmlExpression expression(qmlContext(window), window, text);
                value = expression.evaluate().toString();
                error = expression.hasError() ? expression.error().toString() : QString();
            }
            QTimer::singleShot(wait, window, [=] {
                QQuickWindow *shown = window;
                for (QWindow *other : QGuiApplication::topLevelWindows())
                    if (auto *quick = qobject_cast<QQuickWindow *>(other); quick && quick != window && quick->isVisible())
                        shown = quick;
                shown->grabWindow().save(dir + QStringLiteral("/shot.png"));
                QFile out(dir + QStringLiteral("/out.tmp"));
                if (out.open(QIODevice::WriteOnly))
                    out.write((error + QLatin1Char('\n') + value).toUtf8());
                out.close();
                QFile::rename(dir + QStringLiteral("/out.tmp"), dir + QStringLiteral("/out.txt"));
            });
        });
        if (!dir.isEmpty())
            driver.start(100);
#endif
        result = app.exec();
        splash.reset();
    }
    return result;
}
