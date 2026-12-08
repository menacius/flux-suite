// Manual smoke tool (not a ctest): encodes a short synthetic clip with every
// built-in profile that the local FFmpeg reports as usable and prints one line
// per profile. Usage: flux-encoder-profile-encode-smoke [work-dir]
#include "core/ffmpeg-capabilities.h"
#include "core/job-builder.h"
#include "core/profile-catalog.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QTextStream>

using namespace flux;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    const QString workDir = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                     : QDir::temp().filePath(QStringLiteral("flux-encoder-smoke"));
    QDir().mkpath(workDir);
    const FfmpegCapabilities caps = FfmpegCapabilityDetector::detect({}, {}, true);
    out << "ffmpeg: " << caps.ffmpegPath << "\n" << caps.version << "\n";
    const QString source = QDir(workDir).filePath(QStringLiteral("source.mp4"));
    QProcess gen;
    gen.start(caps.ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("testsrc2=size=1920x1080:rate=30:duration=3"), QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=3"), QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"), QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-shortest"), source});
    gen.waitForFinished(60000);
    if (!QFileInfo::exists(source)) { out << "could not create source clip\n"; return 2; }

    int failed = 0, skipped = 0, ok = 0;
    for (const RenderProfile &profile : ProfileCatalog::builtInProfiles(caps)) {
        if (!profile.enabled) {
            ++skipped;
            out << "SKIP  " << profile.name << " — " << profile.unavailableReason.left(120).simplified() << "\n";
            continue;
        }
        QueueJob job;
        job.sourcePath = source;
        job.profileSnapshot = profile;
        const QString output = QDir(workDir).filePath(QStringLiteral("out.") + profile.extension);
        QFile::remove(output);
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        QElapsedTimer timer; timer.start();
        p.start(caps.ffmpegPath, JobBuilder::ffmpegArguments(job, output));
        const bool finished = p.waitForFinished(120000);
        const bool pass = finished && p.exitCode() == 0 && QFileInfo(output).size() > 0;
        if (pass) ++ok; else ++failed;
        out << (pass ? "OK    " : "FAIL  ") << profile.name << " [" << profile.videoEncoder << "/" << profile.audioEncoder
            << "] " << timer.elapsed() << " ms";
        if (!pass) {
            out << "\n      args: " << JobBuilder::ffmpegArguments(job, output).join(' ').left(600);
            const QStringList lines =QString::fromUtf8(p.readAll()).split('\n', Qt::SkipEmptyParts);
            out << "\n      " << (lines.isEmpty() ? QString() : lines.mid(qMax(0, lines.size() - 2)).join(" | ").left(300));
        }
        out << "\n";
        out.flush();
    }
    out << "ok=" << ok << " failed=" << failed << " skipped=" << skipped << "\n";
    return failed ? 1 : 0;
}
