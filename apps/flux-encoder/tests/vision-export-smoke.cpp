/* By hand: vision-export-smoke OUTPUT.mp4 waits for "Export" in Flux Vision (no
 * other Flux Encoder may be running), accepts the settings it opens with and
 * encodes the film to OUTPUT. The queue is one of its own, not the user's. */
#include "app/export-ipc-server.h"
#include "app/main-window.h"
#include "app/profile-editor-dialog.h"
#include "core/database.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("FluxEncoderTests"));
    QCoreApplication::setApplicationName(QStringLiteral("VisionExport"));
    QStandardPaths::setTestModeEnabled(true);
    if (argc < 2)
        return 1;
    const QString output = QString::fromLocal8Bit(argv[1]);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir(data).removeRecursively();

    flux::QueueJob job;
    {
        flux::MainWindow window;
        flux::ExportIpcServer server;
        server.setOpenExportHandler([&window](const QJsonObject &source, const QJsonObject &options, QString *error) {
            return window.openExportFromIpc(source, options, error);
        });
        QString error;
        if (!server.start(QString::fromLatin1(flux::ExportIpcServer::DefaultEndpoint), &error)) {
            std::fprintf(stderr, "%s\n", error.toUtf8().constData());
            return 2;
        }
        std::fprintf(stderr, "ready\n");
        QTimer accept;
        QObject::connect(&accept, &QTimer::timeout, &window, [&] {
            if (auto *dialog = window.findChild<flux::ProfileEditorDialog *>()) {
                accept.stop();
                dialog->accept();
            }
        });
        accept.start(200);
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 90000 && (accept.isActive() || window.findChild<flux::ProfileEditorDialog *>())) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
        flux::Database database;
        if (!database.open() || database.loadJobs().isEmpty())
            return 3;
        job = database.loadJobs().constLast();
    }
    job.outputPath = output;
    const QString path = data + QStringLiteral("/job.json");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return 4;
    file.write(QJsonDocument(job.toJson()).toJson());
    file.close();
    std::fprintf(stderr, "%s", QJsonDocument(job.toJson()).toJson().constData());
    QProcess worker;
    worker.setProcessChannelMode(QProcess::ForwardedChannels);
    worker.start(QCoreApplication::applicationDirPath() + QStringLiteral("/flux-encoder-worker"),
                 {QStringLiteral("--job"), path});
    worker.waitForFinished(600000);
    QDir(data).removeRecursively();
    return worker.exitCode();
}
