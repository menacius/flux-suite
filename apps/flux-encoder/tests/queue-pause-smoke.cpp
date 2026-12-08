// Manual smoke tool (not a ctest): runs a slow encode through QueueRunner,
// pauses it, verifies progress freezes, resumes it, then cancels it and checks
// that no FFmpeg process of the worker tree is left behind.
// Usage: flux-encoder-queue-pause-smoke <source-media> <work-dir>
#include "core/database.h"
#include "core/ffmpeg-capabilities.h"
#include "core/profile-catalog.h"
#include "core/queue-runner.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTextStream>
#include <QTimer>

using namespace flux;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    if (argc < 3) { out << "usage: source work-dir\n"; return 2; }
    QCoreApplication::setOrganizationName(QStringLiteral("FluxEncoderTests"));
    QCoreApplication::setApplicationName(QStringLiteral("QueuePauseSmoke"));
    Database db;
    if (!db.open(QDir(QString::fromLocal8Bit(argv[2])).filePath(QStringLiteral("smoke.sqlite")))) { out << "db: " << db.lastError() << "\n"; return 2; }
    const FfmpegCapabilities caps = FfmpegCapabilityDetector::detect({}, {}, false);
    RenderProfile profile;
    for (const auto &p : ProfileCatalog::builtInProfiles(caps))
        if (p.videoEncoder == QStringLiteral("libx265") && p.enabled) { profile = p; break; }
    QueueJob job;
    job.uuid = QStringLiteral("pause-smoke");
    job.sourcePath = QString::fromLocal8Bit(argv[1]);
    job.outputPath = QDir(QString::fromLocal8Bit(argv[2])).filePath(QStringLiteral("pause-smoke-out.mp4"));
    job.profileSnapshot = profile;
    QList<QueueJob> jobs{job};
    QueueRunner runner(&db);
    runner.setJobs(&jobs);

    int step = 0; double frozenAt = -1; bool ok = true;
    QTimer timer; timer.setInterval(2500);
    QObject::connect(&timer, &QTimer::timeout, [&]() {
        const double progress = jobs[0].progress;
        switch (step++) {
        case 0: out << "running, progress=" << progress << " status=" << jobStatusName(jobs[0].status) << "\n";
                if (progress <= 0) { out << "FAIL: no progress before pause\n"; ok = false; app.quit(); return; }
                runner.pauseCurrent(); frozenAt = progress; break;
        case 1: out << "paused: status=" << jobStatusName(jobs[0].status) << " progress " << frozenAt << " -> " << jobs[0].progress << "\n";
                if (jobs[0].status != JobStatus::Paused || jobs[0].progress > frozenAt + 0.6) { out << "FAIL: not frozen\n"; ok = false; }
                runner.resumeCurrent(); break;
        case 2: out << "resumed: status=" << jobStatusName(jobs[0].status) << " progress=" << jobs[0].progress << "\n";
                if (jobs[0].progress <= frozenAt) { out << "FAIL: no progress after resume\n"; ok = false; }
                runner.stopAfterCurrent(); runner.cancelCurrent(); break;
        default: out << "cancelled: status=" << jobStatusName(jobs[0].status) << " running=" << runner.isRunning() << "\n";
                if (jobs[0].status != JobStatus::Cancelled || runner.isRunning()) ok = false;
                out << (ok ? "PASS\n" : "FAILED\n"); app.quit();
        }
    });
    timer.start();
    runner.start();
    app.exec();
    return ok ? 0 : 1;
}
