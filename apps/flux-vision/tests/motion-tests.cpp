#include "check.h"

#include "core/audio/audio-mix.h"
#include "core/model/edit.h"
#include "core/motion/motion-server.h"
#include "core/motion/new-title.h"
#include "core/motion/title-parts.h"
#include "core/render/renderer.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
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

/* What is marked on a clip is what is seen: still between the two, moving
 * before the first and after the second. */
TEST(where_a_graphic_comes_and_goes)
{
    Stage s;
    const MediaItem *item = s.title("broadcast-breaking");
    const TitleParts parts = title_parts(item->path);
    CHECK(parts.any() && parts.begin > 0 && parts.end < parts.length);
    Clip *clip = s.put(0, "broadcast-breaking", 10, 300);
    const TitleSpan span = title_span(parts, *clip, s.q().rate);
    CHECK_NEAR(span.in, 10 + parts.begin * 25, 0.01);
    CHECK_NEAR(span.out, 310 - (parts.length - parts.end) * 25, 0.01);
    const QImage held = s.at(qint64(span.in) + 2);
    CHECK(different(held, s.at(qint64(span.out) - 2)) == 0);
    CHECK(different(held, s.at(14)) > 0.001);
    CHECK(different(held, s.at(307)) > 0.001);
    /* Cut in two: each piece has its own. */
    const qint64 first = clip->id;
    razor(s.project, s.q(), 100, {first});
    const Clip one = s.q().tracks[0].clips[0], two = s.q().tracks[0].clips[1];
    CHECK_NEAR(title_span(parts, one, s.q().rate).in, span.in, 0.01);
    CHECK_NEAR(title_span(parts, one, s.q().rate).out, 100, 0.01);
    CHECK_NEAR(title_span(parts, two, s.q().rate).in, 100, 0.01);
    CHECK_NEAR(title_span(parts, two, s.q().rate).out, span.out, 0.01);
    /* Too short for both: the exit is whole. */
    Clip brief = one;
    brief.settings.clear();
    brief.length = 20;
    const TitleSpan tight = title_span(parts, brief, s.q().rate);
    CHECK(tight.in <= tight.out && tight.in >= double(brief.start) && tight.out <= double(brief.end()));
    /* All of them can be read. */
    int marked = 0;
    for (const QJsonValue &entry : g_templates)
        marked += title_parts(entry["path"].toString()).any();
    std::printf("  %d of %d templates come and go\n", marked, int(g_templates.size()));
    CHECK(marked > 20);
    if (const QString packed = qEnvironmentVariable("FLUX_VISION_TEST_PACKED"); !packed.isEmpty()) {
        const TitleParts inside = title_parts(packed);
        std::printf("  packed: %g to %g of %g\n", inside.begin, inside.end, inside.length);
    }
}

/* A text clip, and the graphic made of it: the same picture. */
TEST(a_text_as_a_graphic)
{
    QFile file(QStringLiteral(FLUX_TEST_BLANK_TITLE));
    CHECK(file.open(QIODevice::ReadOnly));
    const QByteArray blank = file.readAll();
    const QList<std::pair<QString, TextLook>> looks{
        {"Ένας τίτλος", {{"shadow", "0"}}},
        {"Δύο γραμμές\nαριστερά", {{"shadow", "0"}, {"align", "left"}, {"leading", "130"}, {"tracking", "8"}, {"size", "70"}, {"bold", "0"}, {"color", "#ffcc33"}}},
        {"Περίγραμμα", {{"shadow", "0"}, {"stroke", "8"}, {"stroke_color", "#c02020"}, {"size", "140"}}},
        {"Με φόντο", {{"shadow", "0"}, {"box", "1"}, {"box_color", "#203080"}, {"box_opacity", "70"}}},
        {"Με σκιά", {{"shadow", "90"}, {"size", "160"}}},
        {"Μια πρόταση τόσο μεγάλη που δεν χωρά σε μία γραμμή της εικόνας και συνεχίζει στην επόμενη", {{"shadow", "0"}, {"align", "right"}}},
    };
    QTemporaryDir folder;
    int number = 0;
    for (const auto &[text, look] : looks) {
        Stage s;
        MediaItem words, title;
        words.id = "words";
        words.kind = MediaKind::Text;
        words.video = true;
        title.id = title.name = "title";
        title.path = folder.filePath(QStringLiteral("%1.fxmproj").arg(number));
        QFile out(title.path);
        CHECK(out.open(QIODevice::WriteOnly));
        out.write(text_title(blank, "Name", text, look, 1920, 1080, 25));
        out.close();
        QString error;
        CHECK(g_server->describe(title, &error));
        CHECK_EQ(title.settings["mode"], QString("2"));
        const QJsonArray fields = QJsonDocument::fromJson(title.settings["fields"].toUtf8()).array();
        CHECK_EQ(fields.size(), 1);
        CHECK_EQ(fields[0]["value"].toString(), text);
        s.project.media << words << title;
        s.put(0, s.color("#507060"), 0, 400);
        Clip *clip = s.put(1, "words", 0, 200);
        clip->settings = look;
        clip->settings["text"] = text;
        s.put(1, "title", 200, 200);
        const QImage a = s.at(100, qPrintable(QStringLiteral("text-%1a.png").arg(number)));
        const QImage b = s.at(300, qPrintable(QStringLiteral("text-%1b.png").arg(number)));
        const double off = different(a, b);
        std::printf("  text %d: %.4f differ\n", number, off);
        /* Flux Motion counts the space a line was broken at: a little to the left. */
        CHECK(off < (number == 5 ? 0.04 : 0.012));
        CHECK(!title_parts(title.path).any()); /* nothing in it moves */
        /* There from its first frame to its last. */
        CHECK(different(b, s.at(200)) < 0.001);
        CHECK(different(b, s.at(399)) < 0.001);
        ++number;
    }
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
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts");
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
