#include "check.h"

#include "core/media/look.h"
#include "core/media/probe.h"
#include "core/media/proxy.h"
#include "core/model/edit.h"
#include "core/model/multicam.h"
#include "core/render/renderer.h"

#include "flux-render/sets.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <cstdio>
#include <QGuiApplication>
#include <QProcess>
#include <QTemporaryDir>

#include <cmath>

using namespace flux::vision;
using namespace flux::vision::edit;

namespace {

/* Pictures whose brightness says which frame they are: frame n has luma
 * 16 + 2 * (n % 100), so an exact reader can be told from one that is off. */
QTemporaryDir *g_folder = nullptr;
std::shared_ptr<flux::broadcaster::engine::D3D12Context> g_context;

QString make(const QString &name, const QStringList &arguments)
{
    const QString path = g_folder->filePath(name);
    if (QFile::exists(path))
        return path;
    QProcess ffmpeg;
    ffmpeg.start(QStringLiteral(FLUX_TEST_FFMPEG), QStringList{"-y", "-loglevel", "error"} + arguments + QStringList{path});
    ffmpeg.waitForFinished(60000);
    if (ffmpeg.exitCode() != 0)
        std::printf("  ffmpeg: %s\n", ffmpeg.readAllStandardError().constData());
    return path;
}
const QString kCount = "geq=lum='16+2*mod(N,100)':cb=128:cr=128";

/* 10 s, 25 fps, key pictures far apart, with B-frames. */
QString counted()
{
    return make("counted.mp4", {"-f", "lavfi", "-i", "color=black:s=1280x720:r=25:d=10", "-vf", kCount + ",format=yuv420p",
                                "-c:v", "mpeg4", "-g", "120", "-bf", "2", "-q:v", "2"});
}
/* Which frame a picture is, by its luma. */
int number(const FramePtr &frame)
{
    if (!frame || frame->data.empty())
        return -1;
    const std::size_t middle = std::size_t(frame->width) * (frame->height / 2) + frame->width / 2;
    const double y = frame->format == DXGI_FORMAT_P010
                         ? (reinterpret_cast<const std::uint16_t *>(frame->data.data())[middle] >> 6) / 4.0
                         : frame->data[middle];
    return int(std::lround((y - 16) / 2));
}

struct Scene_ {
    Project project;
    Renderer renderer{g_context};
    Scene_(int w = 320, int h = 180)
    {
        project.sequences.append(make_sequence(project, "Main", w, h, {25, 1}, 3, 2));
        project.current = project.sequences.first().id;
    }
    Sequence &q() { return *project.active(); }
    qint64 v(int n) { return q().tracks[n].id; }
    QString color(const char *value)
    {
        MediaItem item;
        item.id = QString("color ") + value;
        item.kind = MediaKind::Color;
        item.video = true;
        item.settings["color"] = value;
        if (!project.item(item.id))
            project.media.append(item);
        return item.id;
    }
    QString file(const QString &path)
    {
        MediaItem item;
        QString error;
        if (!probe_media(path, item, &error))
            std::printf("  %s: %s\n", qPrintable(path), qPrintable(error));
        item.id = path;
        if (!project.item(path))
            project.media.append(item);
        return path;
    }
    Clip *put(int track, const QString &media, qint64 start, qint64 length, double in = 0)
    {
        Clip clip;
        clip.media = media;
        clip.start = start;
        clip.length = length;
        clip.in = in;
        const Ids made = place(project, q(), {{v(track), clip}}, false);
        return q().clip(*made.begin());
    }
    QImage at(qint64 frame, bool alpha = false)
    {
        Shot shot;
        shot.project = project;
        shot.id = project.current;
        shot.frame = frame;
        shot.width = q().width;
        shot.height = q().height;
        shot.alpha = alpha;
        return renderer.image(shot);
    }
};

/* Within a few steps of 8 bits. */
bool close(QRgb a, QRgb b, int by = 3)
{
    return std::abs(qRed(a) - qRed(b)) <= by && std::abs(qGreen(a) - qGreen(b)) <= by &&
           std::abs(qBlue(a) - qBlue(b)) <= by && std::abs(qAlpha(a) - qAlpha(b)) <= by;
}
#define CHECK_PIXEL(image, x, y, color)                                                                                \
    do {                                                                                                               \
        const QRgb got = (image).pixel(x, y), want = QColor(color).rgba();                                             \
        if (!close(got, want)) {                                                                                       \
            ++failures();                                                                                              \
            std::printf("  %s:%d: (%d, %d) is #%08x, not #%08x\n", __FILE__, __LINE__, x, y, got, want);              \
        }                                                                                                              \
    } while (0)

} // namespace

TEST(reader_exact_in_any_order)
{
    for (const bool hardware : {false, true}) {
        FrameReader reader(counted(), hardware);
        for (int n : {0, 1, 2, 3, 40, 41, 39, 38, 99, 5, 118, 119, 120, 121, 200, 249, 60, 61})
            CHECK_EQ(number(reader.frame(n / 25.0, true)), n % 100);
        /* Past the end: the last one. */
        CHECK_EQ(number(reader.frame(60, true)), 49);
        for (int n = 130; n > 60; --n)
            CHECK_EQ(number(reader.frame(n / 25.0, true, true)), n % 100);
    }
}

/* As a camera writes it, decoded by the graphics card. The FFmpeg of the suite
 * has no H.264 encoder of its own: one on the PATH, if there is any. */
TEST(reader_exact_on_the_card)
{
    const QString path = g_folder->filePath("camera.mp4");
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", {"-y", "-loglevel", "error", "-f", "lavfi", "-i", "color=black:s=1920x1080:r=25:d=10", "-vf",
                            kCount + ",format=yuv420p", "-c:v", "libx264", "-g", "120", "-bf", "3", "-qp", "6",
                            "-preset", "ultrafast", path});
    if (!ffmpeg.waitForFinished(60000) || ffmpeg.exitCode() != 0) {
        std::printf("  skipped: no ffmpeg with libx264 on the PATH\n");
        return;
    }
    FrameReader reader(path, true);
    for (int n : {0, 1, 2, 40, 41, 39, 5, 119, 120, 121, 249, 60, 61, 62})
        CHECK_EQ(number(reader.frame(n / 25.0, true)), n % 100);
    for (int n = 130; n > 90; --n)
        CHECK_EQ(number(reader.frame(n / 25.0, true, true)), n % 100);
}

/* HDR as phones and cameras write it (BT.2020, 10 bits), shown on an SDR
 * timeline: 50 nits are a quarter of SDR white (203 nits), in both kinds. */
TEST(hdr_shown_as_sdr)
{
    const auto pq = [](double nits) {
        const double y = std::pow(nits / 10000, 2610.0 / 16384);
        return std::pow((3424.0 / 4096 + 2413.0 / 128 * y) / (1 + 2392.0 / 128 * y), 2523.0 / 32);
    };
    const auto hlg = [](double e) {
        return e <= 1.0 / 12 ? std::sqrt(3 * e) : 0.17883277 * std::log(12 * e - 0.28466892) + 0.55991073;
    };
    /* Grey, red, green and blue of BT.709, in BT.2020's light. */
    const double light[][3] = {{1, 1, 1}, {0.6274, 0.0691, 0.0164}, {0.3293, 0.9195, 0.0880}, {0.0433, 0.0114, 0.8956}};
    const char *const shown[] = {"#888888", "#880000", "#008800", "#000088"};
    for (const bool is_pq : {true, false}) {
        for (int i = 0; i < 4; ++i) {
            double e[3];
            const double nits = 50, y = 0.2627 * light[i][0] + 0.6780 * light[i][1] + 0.0593 * light[i][2];
            for (int c = 0; c < 3; ++c)
                e[c] = is_pq ? pq(nits * light[i][c]) : hlg(nits / 1000 * light[i][c] * std::pow(nits / 1000 * y, -0.2 / 1.2));
            const double luma = 0.2627 * e[0] + 0.6780 * e[1] + 0.0593 * e[2];
            const QString path = make(QString("hdr%1%2.mkv").arg(is_pq).arg(i),
                {"-f", "lavfi", "-i", "color=black:s=320x180:r=25:d=0.2", "-vf",
                 QString("format=yuv420p10le,geq=lum=%1:cb=%2:cr=%3,setparams=range=tv:color_primaries=bt2020:colorspace=bt2020nc:color_trc=%4")
                     .arg(qRound(64 + 876 * luma)).arg(qRound(512 + 896 * (e[2] - luma) / 1.8814))
                     .arg(qRound(512 + 896 * (e[0] - luma) / 1.4746)).arg(is_pq ? "smpte2084" : "arib-std-b67"),
                 "-c:v", "ffv1"});
            Scene_ s;
            s.put(0, s.file(path), 0, 4);
            const QRgb got = s.at(1).pixel(160, 90);
            if (!close(got, QColor(shown[i]).rgba(), 6)) {
                ++failures();
                std::printf("  %s %s: #%08x\n", is_pq ? "PQ" : "HLG", shown[i], got);
            }
        }
    }
}

TEST(reader_ten_bits_and_other_shapes)
{
    const QString deep = make("deep.mkv", {"-f", "lavfi", "-i", "color=black:s=640x360:r=25:d=2", "-vf",
                                           "format=yuv422p10le," + QString("geq=lum='64+8*mod(N,100)':cb=512:cr=512"),
                                           "-c:v", "ffv1"});
    FrameReader reader(deep, true);
    const FramePtr frame = reader.frame(17 / 25.0, true);
    CHECK(frame && frame->format == DXGI_FORMAT_P010);
    CHECK_EQ(number(frame), 17);
    const QString turned = make("plain.mp4", {"-f", "lavfi", "-i", "testsrc=s=640x360:r=25:d=1", "-pix_fmt", "yuv420p"});
    const QString side = make("side.mp4", {"-display_rotation", "90", "-i", turned, "-c", "copy"});
    MediaItem item;
    QString error;
    CHECK(probe_media(side, item, &error));
    CHECK_EQ(item.width, 360);
    FrameReader sideways(side, true);
    const FramePtr upright = sideways.frame(0, true);
    CHECK(upright && upright->width == 360 && upright->height == 640);
    FrameReader nothing(g_folder->filePath("none.mp4"));
    CHECK(!nothing.frame(0, true));
    CHECK(!nothing.error().isEmpty());
}

TEST(layers_and_motion)
{
    Scene_ s;
    s.put(0, s.color("#204060"), 0, 100);
    Clip *top = s.put(1, s.color("#ff8000"), 10, 20);
    top->params["scale"] = Param(50);
    top->params["x"] = Param(40);
    CHECK_PIXEL(s.at(5), 160, 90, "#204060");
    QImage image = s.at(15);
    CHECK_PIXEL(image, 200, 90, "#ff8000");
    CHECK_PIXEL(image, 125, 90, "#ff8000");
    CHECK_PIXEL(image, 110, 90, "#204060");
    CHECK_PIXEL(image, 200, 30, "#204060");
    CHECK_PIXEL(s.at(30), 200, 90, "#204060");
    /* A quarter turn about the anchor at its left edge's middle. */
    top = s.q().clip(top->id);
    top->params["x"] = Param(0);
    top->params["rotation"] = Param(90);
    top->params["anchor_x"] = Param(-160);
    image = s.at(15);
    CHECK_PIXEL(image, 160, 140, "#ff8000");
    CHECK_PIXEL(image, 160, 80, "#204060");
    /* Moving with keyframes: gone from left to right. */
    top->params.clear();
    top->params["scale"] = Param(20);
    top->params["x"].addKey(0, -100, Ease::Linear);
    top->params["x"].addKey(0.8, 100, Ease::Linear);
    CHECK_PIXEL(s.at(10), 60, 90, "#ff8000");
    CHECK_PIXEL(s.at(20), 160, 90, "#ff8000");
    CHECK_PIXEL(s.at(20), 60, 90, "#204060");
    /* Crop takes a side off and leaves the rest where it is. */
    top->params.clear();
    top->params["crop_left"] = Param(50);
    image = s.at(15);
    CHECK_PIXEL(image, 150, 90, "#204060");
    CHECK_PIXEL(image, 170, 90, "#ff8000");
    s.q().tracks[1].hidden = true;
    CHECK_PIXEL(s.at(15), 170, 90, "#204060");
}

TEST(files_play_at_their_time)
{
    Scene_ s;
    Clip *clip = s.put(0, s.file(counted()), 10, 50, 2.0);
    const auto shown = [&](qint64 frame) {
        /* Luma back from the sRGB grey. */
        const int grey = qRed(s.at(frame).pixel(160, 90));
        return int(std::lround(grey * 219.0 / 255.0 / 2.0));
    };
    CHECK_EQ(shown(10), 50);
    CHECK_EQ(shown(20), 60);
    CHECK_EQ(shown(59), 99);
    CHECK_EQ(shown(60), 0);
    clip = s.q().clip(clip->id);
    clip->speed = 2;
    clip->in = 0;
    CHECK_EQ(shown(20), 20);
    clip->reverse = true;
    clip->in = 3.6;
    CHECK_EQ(shown(20), 70);
}

TEST(every_transition_begins_and_ends_right)
{
    Scene_ s;
    s.put(0, s.color("#c02020"), 0, 50);
    s.put(0, s.color("#2040c0"), 50, 50);
    for (const TransitionKind &kind : transition_kinds()) {
        s.q().tracks[0].transitions.clear();
        /* Long: its first and last frame are next to its two ends. */
        const qint64 id = add_transition(s.project, s.q(), s.v(0), 50, kind.id, 100, 0, 1);
        CHECK(id != 0);
        const QImage first = s.at(0), middle = s.at(50), last = s.at(99);
        const auto share = [](const QImage &image, const char *color, int by) {
            int same = 0;
            for (int y = 5; y < image.height(); y += 10)
                for (int x = 5; x < image.width(); x += 10)
                    same += close(image.pixel(x, y), QColor(color).rgba(), by);
            return double(same) / (18 * 32);
        };
        if (share(first, "#c02020", 14) < 0.9 || share(last, "#2040c0", 14) < 0.9) {
            std::printf("  %s: %.2f of the first, %.2f of the last\n", qPrintable(kind.id),
                        share(first, "#c02020", 14), share(last, "#2040c0", 14));
            CHECK(share(first, "#c02020", 14) >= 0.9 && share(last, "#2040c0", 14) >= 0.9);
        }
        CHECK(!middle.isNull());
        if (share(middle, "#c02020", 2) > 0.99 || share(middle, "#2040c0", 2) > 0.99) {
            std::printf("  %s does nothing in its middle\n", qPrintable(kind.id));
            CHECK(false);
        }
        if (!qEnvironmentVariableIsEmpty("FLUX_VISION_TEST_PICTURES"))
            middle.save(QDir(qEnvironmentVariable("FLUX_VISION_TEST_PICTURES")).filePath(kind.id + ".png"));
    }
}

TEST(fades_effects_and_adjustments)
{
    Scene_ s;
    s.put(0, s.color("#808080"), 0, 100);
    add_transition(s.project, s.q(), s.v(0), 0, "film_dissolve", 50, 0, 1);
    CHECK_PIXEL(s.at(60), 160, 90, "#808080");
    CHECK(qRed(s.at(2).pixel(160, 90)) < 40);
    /* Nothing under it is nothing when alpha is kept. */
    CHECK(qAlpha(s.at(2, true).pixel(160, 90)) < 20);
    /* An adjustment clip changes what is under it, not what is over it. */
    MediaItem item;
    item.id = "adjust";
    item.kind = MediaKind::Adjustment;
    s.project.media.append(item);
    Clip *adjust = s.put(1, "adjust", 60, 40);
    adjust->effects.append({s.project.newId(), "color_correction", true, {{"saturation", Param(0)}, {"multiply", Param(0xff0000)}}, {}});
    Clip *over = s.put(2, s.color("#00ff00"), 60, 40);
    over->params["scale"] = Param(20);
    const QImage image = s.at(70);
    CHECK_PIXEL(image, 20, 20, "#800000");
    CHECK_PIXEL(image, 160, 90, "#00ff00");
    CHECK_PIXEL(s.at(59), 20, 20, "#808080");
}

TEST(fades_beside_another_clip)
{
    Scene_ s;
    s.put(0, s.color("#0000ff"), 0, 100);
    const qint64 a = s.put(1, s.color("#ffffff"), 0, 50)->id, b = s.put(1, s.color("#ffffff"), 50, 50)->id;
    set_fade(s.project, s.q(), a, Edge::End, 20, "dissolve");
    set_fade(s.project, s.q(), b, Edge::Start, 20, "dissolve");
    /* What is under them is seen at the cut, and not the other clip. */
    CHECK(qRed(s.at(49).pixel(160, 90)) < 12 && qRed(s.at(50).pixel(160, 90)) < 12);
    CHECK_PIXEL(s.at(28), 160, 90, "#ffffff");
    CHECK_PIXEL(s.at(72), 160, 90, "#ffffff");
    const int half = qRed(s.at(40).pixel(160, 90));
    CHECK(half > 100 && half < 155);
    set_fade(s.project, s.q(), a, Edge::End, 20, {}, 60.0);
    CHECK(qRed(s.at(40).pixel(160, 90)) > half + 20);
    set_fade(s.project, s.q(), a, Edge::End, 20, {}, 0.0);
    /* It goes on blending as it does. */
    s.q().clip(a)->settings["blend"] = "multiply";
    CHECK_PIXEL(s.at(40), 160, 90, "#0000ff");
}

TEST(nested_and_missing)
{
    Scene_ s;
    Sequence inner = make_sequence(s.project, "Inner", 320, 180, {50, 1}, 1, 1);
    const QString innerId = inner.id;
    s.project.sequences.append(inner);
    Clip clip;
    clip.media = s.color("#10a0f0");
    clip.length = 50;
    place(s.project, *s.project.sequence(innerId), {{s.project.sequence(innerId)->tracks[0].id, clip}}, false);
    MediaItem item;
    item.id = "nest";
    item.kind = MediaKind::Sequence;
    item.sequence = innerId;
    s.project.media.append(item);
    s.put(0, "nest", 0, 60);
    CHECK_PIXEL(s.at(24), 160, 90, "#10a0f0");
    CHECK_PIXEL(s.at(26), 160, 90, "#000000");
    MediaItem gone;
    gone.id = "gone";
    gone.name = "gone.mp4";
    gone.path = "C:/none/gone.mp4";
    gone.video = true;
    s.project.media.append(gone);
    s.put(1, "gone", 0, 10);
    s.at(5);
    CHECK_EQ(s.renderer.problems().join(",").toStdString(), "gone.mp4");
}

/* A sequence inside one of another size and shape fills it as a picture of its
 * own size would. */
TEST(nested_of_another_size)
{
    for (const bool effect : {false, true}) {
        Scene_ s(320, 180);
        /* Twice as large, and square. */
        Sequence inner = make_sequence(s.project, "Inner", 720, 720, {25, 1}, 2, 1);
        const QString innerId = inner.id;
        s.project.sequences.append(inner);
        MediaItem adjust;
        adjust.id = "adjust";
        adjust.kind = MediaKind::Adjustment;
        s.project.media.append(adjust);
        Sequence &in = *s.project.sequence(innerId);
        const auto lay = [&](int track, const QString &media, qint64 from, const char *x, double value) {
            Clip clip;
            clip.media = media;
            clip.start = from;
            clip.length = 50;
            if (x) {
                clip.params["scale"] = Param(50);
                clip.params[x] = Param(value);
            }
            if (effect)
                clip.effects.append({s.project.newId(), "color_correction", true, {{"saturation", Param(0)}}, {}});
            place(s.project, in, {{in.tracks[track].id, clip}}, false);
        };
        lay(0, s.color("#808080"), 0, nullptr, 0);
        /* The right half of the square, at half its height. */
        lay(1, s.color("#ffffff"), 0, "x", 180);
        MediaItem item;
        item.id = "nest";
        item.kind = MediaKind::Sequence;
        item.sequence = innerId;
        s.project.media.append(item);
        Clip *clip = s.put(0, "nest", 0, 50);
        QImage image = s.at(5);
        CHECK_PIXEL(image, 30, 90, "#000000");
        CHECK_PIXEL(image, 80, 90, "#808080");
        CHECK_PIXEL(image, 80, 5, "#808080");
        CHECK_PIXEL(image, 200, 90, "#ffffff");
        CHECK_PIXEL(image, 200, 20, "#808080");
        CHECK_PIXEL(image, 290, 90, "#000000");
        /* Half of it cut away, then twice as large. */
        clip->params["crop_left"] = Param(50);
        CHECK_PIXEL(s.at(5), 100, 90, "#000000");
        CHECK_PIXEL(s.at(5), 200, 90, "#ffffff");
        clip = s.q().clip(clip->id);
        clip->params = {{"scale", Param(177.8)}};
        CHECK_PIXEL(s.at(5), 5, 90, "#808080");
        CHECK_PIXEL(s.at(5), 230, 90, "#ffffff");
    }
}

/* A camera shows what its track in the multicam's timeline has. */
TEST(multicam_timeline)
{
    Scene_ s;
    const QString file = s.file(counted());
    MediaItem item;
    item.id = "multi";
    item.name = "Multi";
    item.kind = MediaKind::Multicam;
    item.width = 1280;
    item.height = 720;
    item.fps = 25;
    item.video = true;
    item.angles = {{file, "One", 0}, {file, "Two", 0.8}};
    s.project.media.append(item);
    s.put(0, "multi", 0, 100);
    const auto shown = [&](qint64 frame, int angle) {
        for (Track &track : s.q().tracks)
            for (Clip &clip : track.clips)
                if (clip.media == "multi")
                    clip.angle = angle;
        return int(std::lround(qRed(s.at(frame).pixel(160, 90)) * 219.0 / 255.0 / 2.0));
    };
    CHECK_EQ(shown(30, 0), 30);
    CHECK_EQ(shown(30, 1), 10);
    const QString id = open_multicam(s.project, "multi");
    CHECK(!id.isEmpty());
    CHECK_EQ(shown(30, 0), 30);
    CHECK_EQ(shown(30, 1), 10);
    /* The second camera moves ten frames later, is hidden in its own timeline
     * and gets a red tint; the clip shows it so. */
    Track &two = s.project.sequence(id)->tracks[1];
    two.clips[0].start += 10;
    two.hidden = true;
    CHECK_EQ(shown(35, 1), 5);
    two.clips[0].effects.append({s.project.newId(), "color_correction", true, {{"multiply", Param(0xff0000)}}, {}});
    CHECK_EQ(shown(60, 1), 30);
    CHECK_EQ(qGreen(s.at(60).pixel(160, 90)), 0);
    CHECK_EQ(shown(60, 0), 60);
    /* Before it begins there is nothing. */
    CHECK_EQ(qAlpha(s.at(12, true).pixel(160, 90)), 255);
    shown(12, 1);
    CHECK_EQ(qAlpha(s.at(12, true).pixel(160, 90)), 0);
    /* The grid has both, the changed one too. */
    Shot shot;
    shot.what = Shot::What::Angles;
    shot.project = s.project;
    shot.id = "multi";
    shot.seconds = 60 / 25.0;
    shot.width = 640;
    shot.height = 180;
    const QImage grid = s.renderer.image(shot);
    CHECK_NEAR(qGreen(grid.pixel(160, 90)) * 219.0 / 255.0 / 2.0, 60, 1);
    CHECK_NEAR(qRed(grid.pixel(480, 90)) * 219.0 / 255.0 / 2.0, 30, 1);
    CHECK_EQ(qGreen(grid.pixel(480, 90)), 0);
}

TEST(virtual_set_with_a_track_in_it)
{
    Scene_ s(1280, 720);
    MediaItem set;
    set.id = "set";
    set.kind = MediaKind::VirtualSet;
    set.settings["set"] = QString::fromStdString(flux::render::builtin_sets().front().id);
    s.project.media.append(set);
    s.put(1, s.color("#ff00ff"), 0, 50);
    Clip *clip = s.put(0, "set", 0, 50);
    QElapsedTimer clock;
    clock.start();
    const QImage plain = s.at(10);
    CHECK_PIXEL(plain, 640, 360, "#ff00ff"); /* the track over it, by itself */
    clip = s.q().clip(clip->id);
    const auto &place = flux::render::builtin_sets().front().places.front();
    clip->settings["place." + QString::fromStdString(place.id)] = "track:" + QString::number(s.v(1));
    const QImage inside = s.at(10);
    CHECK_PIXEL(inside, 5, 5, inside.pixelColor(5, 5));
    CHECK(!close(inside.pixel(5, 5), 0xffff00ff, 20));
    int magenta = 0, other = 0;
    for (int y = 0; y < 720; y += 8)
        for (int x = 0; x < 1280; x += 8) {
            const QRgb c = inside.pixel(x, y);
            (qRed(c) > 120 && qBlue(c) > 120 && qGreen(c) < 70 ? magenta : other)++;
        }
    CHECK(magenta > 50);
    CHECK(other > magenta);
    std::printf("  %d of %d points show the presenter; %lld ms\n", magenta, magenta + other, clock.elapsed());
    if (!qEnvironmentVariableIsEmpty("FLUX_VISION_TEST_PICTURES"))
        inside.save(QDir(qEnvironmentVariable("FLUX_VISION_TEST_PICTURES")).filePath("virtual-set.png"));
}

/* How much of a part of the picture is nearly white. */
static int white(const QImage &image, const QRect &part)
{
    int count = 0;
    for (int y = part.top(); y <= part.bottom(); ++y)
        for (int x = part.left(); x <= part.right(); ++x)
            count += qGray(image.pixel(x, y)) > 220;
    return count;
}

TEST(text_and_captions)
{
    Scene_ s(640, 360);
    s.put(0, s.color("#204060"), 0, 100);
    MediaItem item;
    item.id = "text";
    item.kind = MediaKind::Text;
    item.video = true;
    s.project.media.append(item);
    Clip *clip = s.put(1, "text", 10, 20);
    clip->settings["text"] = "ΑΒΓ";
    s.q().captions.append(Caption{900, 50, 20, "Υπότιτλος"});
    const QRect middle(200, 130, 240, 100), bottom(160, 290, 320, 60);
    CHECK_EQ(white(s.at(5), middle), 0);
    QImage image = s.at(15);
    CHECK(white(image, middle) > 400);
    CHECK_PIXEL(image, 20, 20, "#204060");
    CHECK_EQ(white(image, bottom), 0);
    image = s.at(55);
    CHECK_EQ(white(image, middle), 0);
    CHECK(white(image, bottom) > 100);
    CHECK_EQ(white(s.at(70), bottom), 0);
    s.q().captionsShown = false;
    CHECK_EQ(white(s.at(55), bottom), 0);
}

TEST(cuts_found)
{
    const QString path = make("shots.mp4", {"-f", "lavfi", "-i", "testsrc2=s=640x360:r=25:d=2", "-f", "lavfi", "-i", "mandelbrot=s=640x360:r=25",
                                            "-f", "lavfi", "-i", "smptebars=s=640x360:r=25:d=2", "-filter_complex",
                                            "[1]trim=duration=3,setpts=PTS-STARTPTS[m];[0][m][2]concat=n=3", "-t", "7", "-c:v", "mpeg4", "-q:v", "3"});
    const std::vector<double> cuts = find_cuts(path, 0, 7, 25, 0.5, {});
    CHECK_EQ(cuts.size(), 2);
    if (cuts.size() == 2) {
        CHECK_NEAR(cuts[0], 2, 0.001);
        CHECK_NEAR(cuts[1], 5, 0.001);
    }
}

TEST(cameras_that_move)
{
    /* A wall with something on it, seen by a camera that stands, goes along it
     * (quickly or very slowly), zooms, or stands with somebody walking by. */
    const QString wall = "nullsrc=s=960x540:r=25,trim=end_frame=1,geq=lum='128+50*sin(X/23)*cos(Y/17)+35*sin((X+2*Y)/41)+25*cos(X/9)*sin(Y/11)':cb=128:cr=128,"
                         "loop=-1:1,setpts=N/25/TB";
    const auto film = [&](const char *name, const QString &move) {
        return make(name, {"-f", "lavfi", "-i", wall, "-f", "lavfi", "-i", "color=white:s=130x260:r=25", "-filter_complex", move, "-t", "6", "-c:v", "mpeg4", "-q:v", "3"});
    };
    const auto count = [](const std::vector<bool> &moves) { return int(std::count(moves.begin(), moves.end(), true)); };
    const std::vector<bool> stands = camera_moves(film("stands.mp4", "[0]crop=640:360:100:90,noise=alls=6:allf=t"), 0, 5.4, {});
    CHECK_EQ(int(stands.size()), 11);
    CHECK_EQ(count(stands), 0);
    CHECK_EQ(count(camera_moves(film("walks.mp4", "[0]crop=640:360:100:90[a];[a][1]overlay=x='t*100':y=100"), 0, 5.4, {})), 0);
    const std::vector<bool> pan = camera_moves(film("pan.mp4", "[0]crop=640:360:'clip((t-2)*60,0,120)':90"), 0, 5.4, {});
    for (std::size_t i = 0; i < pan.size(); ++i)
        if (i != 3 && i != 8 && i != 9) /* as near as its key pictures are */
            CHECK_EQ(bool(pan[i]), i >= 4 && i < 8);
    CHECK(count(camera_moves(film("slow.mp4", "[0]crop=640:360:'t*10':90"), 0, 5.4, {})) >= 10);
    CHECK(count(camera_moves(film("fast.mp4", "[0]crop=640:360:'160+160*sin(t*3)':90"), 0, 5.4, {})) >= 9);
    CHECK(count(camera_moves(film("zoom.mp4", "[0]scale=w='960*(1+t*0.05)':h='540*(1+t*0.05)':eval=frame,crop=640:360"), 0, 5.4, {})) >= 10);
}

/* FLUX_TEST_MOVES="file|from|to": how long a real file takes, and how often the
 * quick way and the thorough one agree (with "|both"). */
TEST(cameras_that_move_in_a_real_file)
{
    const QStringList of = qEnvironmentVariable("FLUX_TEST_MOVES").split('|');
    if (of.size() < 3)
        return;
    QElapsedTimer timer;
    timer.start();
    const std::vector<bool> quick = camera_moves(of[0], of[1].toDouble(), of[2].toDouble(), {});
    std::printf("quick %lld ms, %d of %d move\n", timer.restart(), int(std::count(quick.begin(), quick.end(), true)), int(quick.size()));
    if (of.size() < 4)
        return;
    const std::vector<bool> all = camera_moves(of[0], of[1].toDouble(), of[2].toDouble(), {}, true);
    int missed = 0, more = 0;
    for (std::size_t i = 0; i < all.size(); ++i)
        missed += all[i] && !quick[i], more += !all[i] && quick[i];
    for (const auto *one : {&quick, &all}) {
        for (const bool moves : *one)
            std::putchar(moves ? '#' : '.');
        std::putchar('\n');
    }
    std::printf("every %lld ms, %d move; missed %d, more %d\n", timer.elapsed(), int(std::count(all.begin(), all.end(), true)), missed, more);
}

TEST(interest_follows_what_moves)
{
    const QString path = make("moves.mp4", {"-f", "lavfi", "-i", "color=0x202020:s=640x360:r=25:d=4", "-f", "lavfi", "-i", "color=white:s=60x60:r=25:d=4",
                                            "-filter_complex", "[0][1]overlay=x='40+t*120':y=150", "-c:v", "mpeg4", "-q:v", "3"});
    const std::vector<Interest> seen = find_interest(path, 0, 4, {});
    CHECK(seen.size() >= 15);
    if (seen.size() >= 15) {
        CHECK(seen[3].x < 0.4);
        CHECK(seen[seen.size() - 3].x > 0.6);
        CHECK_NEAR(seen[7].y, 0.5, 0.1);
    }
}

TEST(proxy_in_place_of_a_file)
{
    Scene_ s(640, 360);
    const QString path = make("bars.mp4", {"-f", "lavfi", "-i", "smptehdbars=s=1280x720:r=25:d=2", "-c:v", "mpeg4", "-q:v", "2",
                                           "-colorspace", "bt709", "-color_range", "tv"});
    s.put(0, s.file(path), 0, 50);
    const QImage own = s.at(10);
    const QString small_one = g_folder->filePath("bars.mov");
    QString error;
    CHECK(make_proxy(path, small_one, 360, 25, 2, {}, &error));
    CHECK_EQ(error, QString());
    MediaItem proxy;
    CHECK(probe_media(small_one, proxy, &error));
    CHECK_EQ(proxy.height, 360);
    CHECK_NEAR(proxy.duration, 2, 0.05);
    s.project.item(path)->settings["proxy"] = small_one;
    Shot shot;
    shot.project = s.project;
    shot.id = s.project.current;
    shot.frame = 10;
    shot.width = 640;
    shot.height = 360;
    shot.proxies = true;
    const QImage image = s.renderer.image(shot);
    /* The same colours, within what JPEG loses. */
    for (const int x : {30, 130, 230, 320, 410, 500, 610})
        CHECK(close(image.pixel(x, 100), own.pixel(x, 100), 6));
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal");
    QGuiApplication app(argc, argv);
    QTemporaryDir folder;
    g_folder = &folder;
    g_context = std::make_shared<flux::broadcaster::engine::D3D12Context>();
    const int result = run_tests(argc, argv);
    g_context.reset();
    return result;
}
