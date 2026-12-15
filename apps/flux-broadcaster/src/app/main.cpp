#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickGraphicsConfiguration>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>

namespace {

/* D3D12 unless FLUX_BROADCASTER_RHI names another backend; the engine will
 * follow the same choice. */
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
    QQuickWindow::setGraphicsApi(requested_graphics_api());

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Flux Broadcaster"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    QGuiApplication::setApplicationVersion(QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("fluxVersion"),
                                             QStringLiteral(FLUX_BROADCASTER_SEMANTIC_VERSION));
    engine.rootContext()->setContextProperty(QStringLiteral("fluxDevelopmentVersion"),
                                             QStringLiteral(FLUX_BROADCASTER_DEVELOPMENT_VERSION));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Flux.Broadcaster", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

    /* GPU timestamps feed the frame-time readout; they must be requested
     * before the window is first shown. */
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        QQuickGraphicsConfiguration config = window->graphicsConfiguration();
        config.setTimestamps(true);
        window->setGraphicsConfiguration(config);
        window->showMaximized();
    }

    return app.exec();
}
