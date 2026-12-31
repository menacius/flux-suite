#include "check.h"

#include "core/audio/audio-mix.h"
#include "core/model/edit.h"
#include "core/motion/motion-server.h"
#include "core/render/renderer.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

using namespace flux::vision;
using namespace flux::vision::edit;

namespace {

QTemporaryDir *g_folder = nullptr;
std::shared_ptr<flux::broadcaster::engine::D3D12Context> g_context;
std::shared_ptr<MotionServer> g_server;
QJsonArray g_templates;

QString file(const QString &name)
{
    for (const QJsonValue &entry : g_templates)
        if (entry["path"].toString().contains(name))
            return entry["path"].toString();
    return {};
}

struct Stage {
    Project project;
    Renderer renderer{g_context};
    Stage()
    {
        project.sequences.append(make_sequence(project, "Main", 1920, 1080, {25, 1}, 3, 1));
        project.current = project.sequences.first().id;
        renderer.setTitles(g_server);
    }
    Sequence &q() { return *project.active(); }
    MediaItem *title(const QString &name)
    {
        MediaItem item;
        item.id = name;
        item.path = file(name);
        QString error;
        if (!g_server->describe(item, &error))
            std::printf("  %s: %s\n", qPrintable(name), qPrintable(error));
        project.media.append(item);
        return project.item(name);
    }
    QString color(const char *value)
    {
        MediaItem item;
        item.id = value;
        item.kind = MediaKind::Color;
        item.video = true;
        item.settings["color"] = value;
        project.media.append(item);
        return item.id;
    }
    Clip *put(int track, const QString &media, qint64 start, qint64 length)
    {
        Clip clip;
        clip.media = media;
        clip.start = start;
        clip.length = length;
        return q().clip(*place(project, q(), {{q().tracks[track].id, clip}}, false).begin());
    }
    QImage at(qint64 frame, const char *name = nullptr)
    {
        Shot shot;
        shot.project = project;
        shot.id = project.current;
        shot.frame = frame;
        shot.width = 1920;
        shot.height = 1080;
        const QImage image = renderer.image(shot);
        const QString folder = qEnvironmentVariable("FLUX_VISION_TEST_PICTURES");
        if (name && !folder.isEmpty())
            image.save(QDir(folder).filePath(QLatin1String(name)));
        return image;
    }
};

double different(const QImage &a, const QImage &b)
{
    if (a.size() != b.size())
        return 1;
    int count = 0, all = 0;
    for (int y = 0; y < a.height(); y += 4)
        for (int x = 0; x < a.width(); x += 4, ++all)
            count += std::abs(qRed(a.pixel(x, y)) - qRed(b.pixel(x, y))) > 12 ||
                     std::abs(qBlue(a.pixel(x, y)) - qBlue(b.pixel(x, y))) > 12;
    return double(count) / all;
}

} // namespace

TEST(a_graphic_over_the_picture)
{
    Stage s;
    MediaItem *item = s.title("broadcast-breaking");
    CHECK_EQ(item->width, 1920);
    CHECK_EQ(item->settings["mode"], QString("2"));
    const QJsonArray fields = QJsonDocument::fromJson(item->settings["fields"].toUtf8()).array();
    CHECK_EQ(fields.size(), 3);
    s.put(0, s.color("#208040"), 0, 200);
    Clip *clip = s.put(1, "broadcast-breaking", 10, 150);
    /* Not yet in; there; gone at the clip's end. */
    CHECK_EQ(s.at(9).pixelColor(900, 900).name(), QString("#208040"));
    const QImage before = s.at(70, "motion-a.png");
    CHECK_EQ(before.pixelColor(900, 100).name(), QString("#208040"));
    CHECK(before.pixelColor(1800, 900).lightness() > 240);
    CHECK_EQ(s.at(159).pixelColor(1800, 900).name(), QString("#208040"));
    /* The same frame again, and the text of the clip alone. */
    CHECK(different(before, s.at(70)) == 0);
    s.q().clip(clip->id)->settings["text." + fields[1]["id"].toString()] = "ΚΑΤΙ ΑΛΛΟ";
    const double changed = different(before, s.at(70, "motion-b.png"));
    CHECK(changed > 0.001 && changed < 0.1);
    s.q().clip(clip->id)->settings.clear();
    CHECK(different(before, s.at(70)) == 0);
    /* Cutting it changes nothing. */
    const QImage late = s.at(150);
    razor(s.project, s.q(), 100, {clip->id});
    CHECK_EQ(s.q().tracks[1].clips.size(), 2);
    CHECK(different(late, s.at(150)) < 0.0005);
    CHECK(different(before, s.at(70)) < 0.0005);
}

TEST(tracks_in_its_windows)
{
    Stage s;
    MediaItem *item = s.title("panel-screen-share");
    const QJsonArray places = QJsonDocument::fromJson(item->settings["places"].toUtf8()).array();
    CHECK_EQ(places.size(), 2);
    s.put(2, s.color("#28c828"), 0, 100);
    Clip *clip = s.put(0, "panel-screen-share", 0, 100);
    clip->settings["place." + places[0]["id"].toString()] = "track:" + QString::number(s.q().tracks[2].id);
    const QImage image = s.at(50, "motion-c.png");
    CHECK_EQ(image.pixelColor(700, 400).name(), QString("#28c828"));
    CHECK(image.pixelColor(700, 1000) != QColor("#28c828"));
}

TEST(a_set_of_flux_motion_and_its_cameras)
{
    Stage s;
    MediaItem *item = s.title("virtual-news-studio");
    const QJsonArray places = QJsonDocument::fromJson(item->settings["places"].toUtf8()).array();
    const QJsonArray cameras = QJsonDocument::fromJson(item->settings["cameras"].toUtf8()).array();
    std::printf("  %d places, %d cameras\n", int(places.size()), int(cameras.size()));
    CHECK(places.size() >= 2 && cameras.size() >= 2);
    s.put(2, s.color("#ff00ff"), 0, 100);
    Clip *clip = s.put(0, "virtual-news-studio", 0, 100);
    for (const QJsonValue &place : places)
        clip->settings["place." + place["id"].toString()] = "track:" + QString::number(s.q().tracks[2].id);
    clip->settings["camera"] = cameras[0]["id"].toString();
    QElapsedTimer clock;
    clock.start();
    const QImage first = s.at(40, "motion-set-1.png");
    std::printf("  first %lld ms\n", clock.restart());
    s.q().clip(clip->id)->settings["camera"] = cameras[1]["id"].toString();
    const QImage second = s.at(40, "motion-set-2.png");
    std::printf("  then %lld ms\n", clock.restart());
    CHECK(different(first, second) > 0.2);
    int magenta = 0;
    for (int y = 0; y < 1080; y += 8)
        for (int x = 0; x < 1920; x += 8)
            magenta += qRed(first.pixel(x, y)) > 150 && qGreen(first.pixel(x, y)) < 90 && qBlue(first.pixel(x, y)) > 150;
    CHECK(magenta > 50);
}

TEST(playing_does_not_wait)
{
    Stage s;
    s.title("debate-opening");
    s.put(0, "debate-opening", 0, 250);
    Shot shot;
    shot.project = s.project;
    shot.id = s.project.current;
    shot.width = 1920;
    shot.height = 1080;
    shot.exact = false;
    shot.playing = true;
    s.at(0);
    qint64 worst = 0;
    QImage last;
    for (int frame = 0; frame < 100; ++frame) {
        shot.frame = frame;
        QElapsedTimer clock;
        clock.start();
        last = s.renderer.image(shot);
        worst = std::max(worst, clock.elapsed());
    }
    std::printf("  the slowest frame took %lld ms\n", worst);
    CHECK(worst < 60);
    CHECK(different(last, s.at(99)) < 0.02);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal");
    QGuiApplication app(argc, argv);
    if (MotionServer::rendererPath().isEmpty() || qEnvironmentVariableIsEmpty("FLUX_VISION_MOTION_RENDERER")) {
        std::printf("Flux Motion's renderer is not named: nothing tested\n");
        return 0;
    }
    QTemporaryDir folder;
    g_folder = &folder;
    if (qEnvironmentVariableIsEmpty("FLUX_VISION_MOTION_CONFIG"))
        qputenv("FLUX_VISION_MOTION_CONFIG", QDir::toNativeSeparators(folder.filePath("store")).toUtf8());
    g_context = std::make_shared<flux::broadcaster::engine::D3D12Context>();
    const LUID luid = g_context->adapterLuid();
    MotionServer store(true);
    g_templates = store.ask({{"command", "templates"}}).value("entries").toArray();
    std::printf("%d templates\n", int(g_templates.size()));
    g_server = std::make_shared<MotionServer>(
        false, QStringLiteral("%1:%2").arg(ulong(luid.HighPart), 0, 16).arg(luid.LowPart, 0, 16));
    const int result = run_tests(argc, argv);
    g_server.reset();
    g_context.reset();
    return result;
}
