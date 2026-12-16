#include "engine/engine.h"
#include "ui/engine-controller.h"

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickGraphicsConfiguration>
#include <QQuickGraphicsDevice>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <memory>

namespace {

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

} // namespace

int main(int argc, char *argv[])
{
    const QSGRendererInterface::GraphicsApi api = requested_graphics_api();
    QQuickWindow::setGraphicsApi(api);

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Flux Broadcaster"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    QGuiApplication::setApplicationVersion(QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/flux-broadcaster-icon.svg")));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    /* The engine owns the GPU device; it outlives the interface, which is
     * destroyed first (declared after it). */
    std::unique_ptr<flux::broadcaster::engine::Engine> engine;
    try {
        engine = std::make_unique<flux::broadcaster::engine::Engine>();
    } catch (const std::exception &e) {
        const QString message = QStringLiteral("Flux Broadcaster needs a Direct3D 12 GPU.\n\n%1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(message.utf16()), L"Flux Broadcaster",
                    MB_ICONERROR | MB_OK);
        return 1;
    }
    EngineController::setEngine(engine.get());
    engine->start();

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
        qml.loadFromModule("Flux.Broadcaster", "Main");
        if (qml.rootObjects().isEmpty()) {
            engine->stop();
            return 1;
        }

        /* The graphics device and timestamps must be set before the window
         * is first shown. */
        if (auto *window = qobject_cast<QQuickWindow *>(qml.rootObjects().constFirst())) {
            if (api == QSGRendererInterface::Direct3D12) {
                window->setGraphicsDevice(QQuickGraphicsDevice::fromDeviceAndContext(
                    engine->context().device(), engine->context().queue()));
            }
            QQuickGraphicsConfiguration config = window->graphicsConfiguration();
            config.setTimestamps(true);
            window->setGraphicsConfiguration(config);
            /* FLUX_BROADCASTER_START_MINIMIZED=1: long unattended test runs. */
            if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_START_MINIMIZED") == 1)
                window->showMinimized();
            else
                window->showMaximized();
        }

        result = app.exec();
    }
    engine->stop();
    return result;
}
