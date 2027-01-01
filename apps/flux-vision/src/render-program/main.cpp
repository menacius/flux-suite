/* flux-vision-renderer: a project's film without the program's window, for
 * Flux Encoder (its render provider "org.fluxvision.renderer").
 *
 *   --inspect-project-file FILE      what is in it, as JSON
 *   --flux-encoder-render-raw        its frames to stdout: BGRA, premultiplied
 *   --flux-encoder-render-audio      its sound to --render-audio-output (WAV)
 *
 * The film is the sequence that is open in the project, or --sequence ID.
 * Options of other providers are accepted and ignored. */

#include "app/workspace.h"
#include "core/audio/audio-cache.h"
#include "core/audio/audio-mix.h"
#include "core/motion/motion-server.h"
#include "core/plugins.h"
#include "core/render/renderer.h"

#include "engine/d3d12/d3d12-context.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <io.h>

using namespace flux::vision;

namespace {

int fail(int code, const QString &why)
{
    std::fprintf(stderr, "%s\n", why.toUtf8().constData());
    return code;
}

/* What was switched off in the program's settings is off here too. */
QStringList plugins_off()
{
    QFile file(Workspace::dataRootPath() + QStringLiteral("/settings.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("pluginsDisabled")).toObject().keys();
}

bool sounds(const Project &project, const Sequence &sequence)
{
    for (const Track &track : sequence.tracks)
        for (const Clip &clip : track.clips)
            if (const MediaItem *item = project.item(clip.media); !track.video || (item && item->kind == MediaKind::Title))
                return true;
    return false;
}

struct Range {
    qint64 first = 0, count = 0;
};
/* Times come in whole milliseconds: a frame's share of one is not a frame. */
Range range_of(const Sequence &sequence, double fps, qint64 startMs, qint64 lengthMs)
{
    const double whole = sequence.rate.seconds(sequence.length());
    const double start = std::clamp(startMs / 1000.0, 0.0, whole);
    const double length = lengthMs > 0 ? std::min(lengthMs / 1000.0, whole - start) : whole - start;
    Range range;
    range.first = std::llround(start * fps);
    range.count = std::max<qint64>(1, qint64(std::ceil(length * fps - 0.0006 * fps)));
    return range;
}

int video(const Project &project, const Sequence &sequence, double fps, qint64 startMs, qint64 lengthMs)
{
    if (_setmode(_fileno(stdout), _O_BINARY) == -1)
        return fail(21, QStringLiteral("The output cannot be written to."));
    std::shared_ptr<flux::broadcaster::engine::D3D12Context> context;
    try {
        context = std::make_shared<flux::broadcaster::engine::D3D12Context>();
    } catch (const std::exception &e) {
        return fail(22, QStringLiteral("Flux Vision needs a Direct3D 12 GPU: %1").arg(QString::fromLocal8Bit(e.what())));
    }
    const LUID luid = context->adapterLuid();
    int result = 0;
    {
        Renderer renderer(context);
        renderer.setTitles(std::make_shared<MotionServer>(
            false, QStringLiteral("%1:%2").arg(ulong(luid.HighPart), 0, 16).arg(luid.LowPart, 0, 16)));
        const Range range = range_of(sequence, fps, startMs, lengthMs);
        const bool own = std::abs(fps - sequence.rate.fps()) < 0.001;
        Shot shot;
        shot.project = project;
        shot.id = sequence.id;
        shot.width = sequence.width;
        shot.height = sequence.height;
        shot.exact = true;
        shot.alpha = true;
        std::vector<std::uint8_t> frame(std::size_t(shot.width) * shot.height * 4);
        QStringList said;
        /* Some are on their way back while the next are drawn. */
        std::deque<Renderer::Readback> waiting;
        std::vector<Renderer::Readback> spare;
        const auto write = [&]() {
            Renderer::Readback &readback = waiting.front();
            if (!renderer.collect(readback, frame.data(), std::size_t(shot.width) * 4, true))
                return 23;
            spare.push_back(std::move(readback));
            waiting.pop_front();
            return std::fwrite(frame.data(), 1, frame.size(), stdout) == frame.size() ? 0 : 24;
        };
        for (qint64 i = 0; i < range.count && !result; ++i) {
            shot.seconds = double(range.first + i) / fps;
            shot.frame = own ? range.first + i : sequence.rate.framesFloor(shot.seconds + 1e-6);
            Renderer::Readback readback;
            if (!spare.empty()) {
                readback = std::move(spare.back());
                spare.pop_back();
            }
            renderer.draw(shot, {nullptr, &readback});
            waiting.push_back(std::move(readback));
            for (const QString &problem : renderer.problems())
                if (!said.contains(problem)) {
                    said << problem;
                    std::fprintf(stderr, "Could not be shown: %s\n", problem.toUtf8().constData());
                }
            if (waiting.size() >= 3)
                result = write();
        }
        while (!result && !waiting.empty())
            result = write();
        std::fflush(stdout);
        context->waitForGpu();
    }
    /* 24: the reader has what it wanted, or is gone. */
    return result == 23 ? fail(23, QStringLiteral("A frame could not be read back from the GPU.")) : result;
}

int audio(const Project &project, const Sequence &sequence, qint64 startMs, qint64 lengthMs, const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(31, file.errorString());
    const QString cache = Workspace::cachePath();
    const auto files = std::make_shared<AudioCache>(cache);
    const auto server = std::make_shared<MotionServer>();
    TitleSounds titles(server, cache);
    AudioMix mix(files);
    mix.setTitleSound([&titles](const MediaItem &item, double until, bool exact) { return titles.path(item, until, exact); });

    const double whole = sequence.rate.seconds(sequence.length());
    const double start = std::clamp(startMs / 1000.0, 0.0, whole);
    const double length = lengthMs > 0 ? std::min(lengthMs / 1000.0, whole - start) : whole - start;
    const std::int64_t first = std::llround(start * kSampleRate);
    const std::int64_t count = std::max<std::int64_t>(1, std::llround(length * kSampleRate));
    /* 32 bit float, stereo. Past 4 GB the sizes say "to the end". */
    const auto put = [&](auto value) { file.write(reinterpret_cast<const char *>(&value), sizeof(value)); };
    const std::uint64_t bytes = std::uint64_t(count) * 8;
    file.write("RIFF");
    put(std::uint32_t(std::min<std::uint64_t>(bytes + 36, 0xffffffffu)));
    file.write("WAVEfmt ");
    put(std::uint32_t(16));
    put(std::uint16_t(3));
    put(std::uint16_t(2));
    put(std::uint32_t(kSampleRate));
    put(std::uint32_t(kSampleRate * 8));
    put(std::uint16_t(8));
    put(std::uint16_t(32));
    file.write("data");
    put(std::uint32_t(std::min<std::uint64_t>(bytes, 0xffffffffu)));
    std::vector<float> block(1024 * 2);
    for (std::int64_t at = 0; at < count; at += 1024) {
        const int frames = int(std::min<std::int64_t>(1024, count - at));
        std::fill(block.begin(), block.end(), 0.0f);
        mix.mix(project, sequence.id, first + at, frames, block.data(), true);
        if (file.write(reinterpret_cast<const char *>(block.data()), qint64(frames) * 8) != qint64(frames) * 8)
            return fail(32, file.errorString());
    }
    return file.flush() ? 0 : fail(32, file.errorString());
}

} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts"); /* text clips and captions need them */
    /* The program's names: its settings, plugins and cache are used. */
    QGuiApplication::setApplicationName(QStringLiteral("Flux Vision"));
    QGuiApplication::setOrganizationName(QStringLiteral("Flux Suite"));
    QGuiApplication app(argc, argv);

    const QStringList arguments = app.arguments();
    const auto value = [&](const char *name) {
        const qsizetype at = arguments.indexOf(QLatin1String(name));
        return at > 0 && at + 1 < arguments.size() ? arguments[at + 1] : QString();
    };
    const QString inspected = value("--inspect-project-file");
    const bool raw = arguments.contains(QLatin1String("--flux-encoder-render-raw"));
    const bool sound = arguments.contains(QLatin1String("--flux-encoder-render-audio"));
    const QString path = inspected.isEmpty() ? value("--project-file") : inspected;
    if (path.isEmpty() || (inspected.isEmpty() && raw == sound))
        return fail(2, QStringLiteral("Use: flux-vision-renderer --inspect-project-file FILE\n"
                                      "     flux-vision-renderer --flux-encoder-render-raw --project-file FILE\n"
                                      "     flux-vision-renderer --flux-encoder-render-audio --project-file FILE "
                                      "--render-audio-output WAV"));
    Project project;
    QString error;
    if (!load_project(path, project, &error))
        return fail(10, error);
    const QString wanted = value("--sequence");
    const Sequence *sequence = wanted.isEmpty() ? std::as_const(project).active() : std::as_const(project).sequence(wanted);
    if (!sequence)
        return fail(11, QStringLiteral("The project has no such sequence."));
    if (sequence->length() <= 0)
        return fail(12, QStringLiteral("The sequence is empty."));
    if (!inspected.isEmpty()) {
        const QJsonObject answer{{QStringLiteral("id"), sequence->id},
                                 {QStringLiteral("name"), sequence->name},
                                 {QStringLiteral("width"), sequence->width},
                                 {QStringLiteral("height"), sequence->height},
                                 {QStringLiteral("frameRate"), sequence->rate.fps()},
                                 {QStringLiteral("durationMs"),
                                  qint64(std::llround(sequence->rate.seconds(sequence->length()) * 1000))},
                                 {QStringLiteral("hasAudio"), sounds(project, *sequence)}};
        std::printf("%s\n", QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
        return 0;
    }
    plugins::load(plugins::folders(), plugins_off());
    plugins::resolve(project);
    const qint64 start = value("--render-start-ms").toLongLong(), length = value("--render-duration-ms").toLongLong();
    if (raw) {
        const double fps = value("--render-frame-rate").toDouble();
        return video(project, *sequence, fps > 0 ? fps : sequence->rate.fps(), start, length);
    }
    const QString out = value("--render-audio-output");
    if (out.isEmpty())
        return fail(2, QStringLiteral("--render-audio-output is missing."));
    return audio(project, *sequence, start, length, out);
}
