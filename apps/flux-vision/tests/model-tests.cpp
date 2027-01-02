#include "check.h"

#include "core/model/edit.h"
#include "core/model/exchange.h"
#include "core/model/multicam.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <random>

using namespace flux::vision;
using namespace flux::vision::edit;

namespace {

/* A project with a 100 s file "a", a still "s", and a 25 fps sequence with two
 * video and two audio tracks. */
struct Fixture {
    Project project;
    Fixture()
    {
        MediaItem file;
        file.id = "a";
        file.name = "a.mp4";
        file.duration = 100;
        file.fps = 25;
        file.video = file.audio = true;
        MediaItem still;
        still.id = "s";
        still.kind = MediaKind::Image;
        still.video = true;
        project.media = {file, still};
        project.sequences.append(make_sequence(project, "Main", 1920, 1080, {25, 1}, 2, 2));
        project.current = project.sequences.first().id;
    }
    Sequence &q() { return *project.active(); }
    qint64 v(int n) { return q().tracks[q().rows(true)[n]].id; }
    qint64 a(int n) { return q().tracks[q().rows(false)[n]].id; }
    qint64 put(qint64 track, qint64 start, qint64 length, double in = 10, const char *media = "a", bool insert = false,
               qint64 link = 0)
    {
        Clip clip;
        clip.media = media;
        clip.start = start;
        clip.length = length;
        clip.in = in;
        clip.link = link;
        const Ids made = place(project, q(), {{track, clip}}, insert);
        return made.isEmpty() ? 0 : *made.begin();
    }
    /* "0-50 60-100" */
    std::string layout(qint64 track)
    {
        QStringList list;
        for (const Clip &c : std::as_const(q()).track(track)->clips)
            list << QString("%1-%2").arg(c.start).arg(c.end());
        return list.join(' ').toStdString();
    }
};

bool whole(const Sequence &q)
{
    for (const Track &t : q.tracks) {
        for (int i = 0; i < t.clips.size(); ++i) {
            if (t.clips[i].length < 1 || t.clips[i].start < 0)
                return false;
            if (i && t.clips[i].start < t.clips[i - 1].end())
                return false;
        }
        for (int i = 0; i < t.transitions.size(); ++i) {
            const Transition &x = t.transitions[i];
            const Clip *l = x.left ? t.find(x.left) : nullptr, *r = x.right ? t.find(x.right) : nullptr;
            if (!l && !r)
                return false;
            if ((l && (l->end() != x.at || x.before > l->length)) || (r && (r->start != x.at || x.after > r->length)))
                return false;
            if (i && x.start() < t.transitions[i - 1].end())
                return false;
        }
    }
    return true;
}

} // namespace

TEST(rates)
{
    CHECK(Rate::of(29.97) == (Rate{30000, 1001}));
    CHECK(Rate::of(23.976) == (Rate{24000, 1001}));
    CHECK(Rate::of(25) == (Rate{25, 1}));
    CHECK(Rate::of(59.94) == (Rate{60000, 1001}));
    CHECK(Rate::of(12.5) == (Rate{12500, 1000}));
    const Rate ntsc{30000, 1001};
    for (qint64 f : {0, 1, 17981, 17982, 107892, 1000003})
        CHECK_EQ(ntsc.framesFloor(ntsc.seconds(f)), f);
}

TEST(timecodes)
{
    const Rate pal{25, 1}, ntsc{30000, 1001};
    CHECK_EQ(timecode(90061 * 25 + 7, pal).toStdString(), "25:01:01:07");
    CHECK_EQ(timecode(1799, ntsc).toStdString(), "00:00:59;29");
    CHECK_EQ(timecode(1800, ntsc).toStdString(), "00:01:00;02");
    CHECK_EQ(timecode(17981, ntsc).toStdString(), "00:09:59;29");
    CHECK_EQ(timecode(17982, ntsc).toStdString(), "00:10:00;00");
    for (qint64 f = 0; f < 250000; f += 37)
        if (parse_timecode(timecode(f, ntsc), ntsc, 0) != f) {
            CHECK_EQ(parse_timecode(timecode(f, ntsc), ntsc, 0), f);
            break;
        }
    CHECK_EQ(parse_timecode("1:00", pal, 0), 25);
    CHECK_EQ(parse_timecode("10200", pal, 0), 62 * 25);
    CHECK_EQ(parse_timecode("+12", pal, 100), 112);
    CHECK_EQ(parse_timecode("-200", pal, 10), 0);
    CHECK_EQ(parse_timecode("x", pal, 0), -1);
}

TEST(keyframes)
{
    Param p(5);
    CHECK_EQ(p.at(3), 5);
    p.addKey(1, 10, Ease::Linear);
    p.addKey(3, 20, Ease::Hold);
    p.addKey(5, 0, Ease::Smooth);
    p.addKey(7, 100);
    CHECK_EQ(p.at(0), 10);
    CHECK_EQ(p.at(2), 15);
    CHECK_EQ(p.at(4.9), 20);
    CHECK_EQ(p.at(6), 50);
    CHECK(p.at(5.5) < 25);
    CHECK_EQ(p.at(9), 100);
    p.set(3, 30);
    CHECK_EQ(p.keys.size(), 4);
    CHECK_EQ(p.at(3), 30);
    for (double t : {1., 3., 5.})
        CHECK(p.removeKey(t));
    CHECK(p.removeKey(7));
    CHECK_EQ(p.value, 100);
    CHECK(!p.animated());
}

TEST(overwrite_and_insert)
{
    Fixture f;
    f.put(f.v(0), 0, 100);
    f.put(f.v(0), 40, 20);
    CHECK_EQ(f.layout(f.v(0)), "0-40 40-60 60-100");
    /* The right part goes on from its own picture. */
    CHECK_NEAR(f.q().track(f.v(0))->clips[2].in, 10 + 60 / 25.0, 1e-9);
    f.put(f.a(0), 0, 100);
    f.q().markers.append({f.project.newId(), 50, 0});
    f.put(f.v(0), 20, 10, 10, "a", true);
    CHECK_EQ(f.layout(f.v(0)), "0-20 20-30 30-50 50-70 70-110");
    CHECK_EQ(f.layout(f.a(0)), "0-20 30-110");
    CHECK_EQ(f.q().markers[0].frame, 60);
    /* A locked track does not move and takes nothing. */
    f.q().track(f.a(0))->locked = true;
    f.put(f.v(0), 0, 10, 10, "a", true);
    CHECK_EQ(f.layout(f.a(0)), "0-20 30-110");
    CHECK_EQ(f.put(f.a(0), 0, 10), 0);
    CHECK(whole(f.q()));
}

TEST(razor_keeps_links_apart)
{
    Fixture f;
    const qint64 v = f.put(f.v(0), 0, 100, 10, "a", false, 77), a = f.put(f.a(0), 0, 100, 10, "a", false, 77);
    CHECK(razors(*f.q().track(f.v(0)), 30, {v}));
    CHECK(!razors(*f.q().track(f.a(0)), 30, {v}));
    CHECK(!razors(*f.q().track(f.v(0)), 0, {v}));
    CHECK(!razors(*f.q().track(f.v(0)), 100, {v}));
    const Ids right = razor(f.project, f.q(), 30, linked(f.q(), {v}));
    CHECK_EQ(right.size(), 2);
    CHECK_EQ(linked(f.q(), {v}).size(), 2);
    CHECK(linked(f.q(), {v}).contains(a));
    CHECK(linked(f.q(), right) == right);
    CHECK(razor(f.project, f.q(), 30, {v}).isEmpty());
}

TEST(trims)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 50), b = f.put(f.v(0), 50, 50), c = f.put(f.v(0), 120, 30);
    /* Normal: stops at the neighbour, and at the media's end. */
    CHECK_EQ(trim(f.project, f.q(), a, Edge::End, 10, Trim::Normal, true), 0);
    CHECK_EQ(trim(f.project, f.q(), b, Edge::End, 100, Trim::Normal, true), 20);
    CHECK_EQ(trim(f.project, f.q(), b, Edge::End, -20, Trim::Normal, true), -20);
    CHECK_EQ(trim(f.project, f.q(), c, Edge::Start, 5, Trim::Normal, true), 5);
    CHECK_NEAR(f.q().clip(c)->in, 10.2, 1e-9);
    CHECK_EQ(trim(f.project, f.q(), c, Edge::Start, 500, Trim::Normal, true), 24);
    /* Roll: the two together. */
    CHECK_EQ(trim(f.project, f.q(), a, Edge::End, 10, Trim::Roll, true), 10);
    CHECK_EQ(f.layout(f.v(0)), "0-60 60-100 149-150");
    CHECK_NEAR(f.q().clip(b)->in, 10.4, 1e-9);
    CHECK_EQ(trim(f.project, f.q(), b, Edge::Start, -10, Trim::Roll, true), -10);
    CHECK_EQ(f.layout(f.v(0)), "0-50 50-100 149-150");
    /* Ripple: what follows, follows. */
    CHECK_EQ(trim(f.project, f.q(), a, Edge::End, -20, Trim::Ripple, true), -20);
    CHECK_EQ(f.layout(f.v(0)), "0-30 30-80 129-130");
    CHECK_EQ(trim(f.project, f.q(), b, Edge::Start, 10, Trim::Ripple, true), 10);
    CHECK_EQ(f.layout(f.v(0)), "0-30 30-70 119-120");
    CHECK_EQ(trim(f.project, f.q(), a, Edge::Start, -5, Trim::Ripple, true), -5);
    CHECK_EQ(f.layout(f.v(0)), "0-35 35-75 124-125");
    CHECK_NEAR(f.q().clip(a)->in, 9.8, 1e-9);
    CHECK(whole(f.q()));
}

TEST(trims_stop_at_the_media)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 1000, 50, 1);
    CHECK_EQ(trim(f.project, f.q(), a, Edge::Start, -100, Trim::Normal, true), -25);
    const qint64 b = f.put(f.v(1), 0, 50, 97);
    CHECK_EQ(trim(f.project, f.q(), b, Edge::End, 100, Trim::Normal, true), 25);
    const qint64 s = f.put(f.a(0), 0, 50, 0, "s");
    CHECK_EQ(trim(f.project, f.q(), s, Edge::End, 100000, Trim::Normal, true), 100000);
    f.q().clip(a)->speed = 2;
    f.q().clip(a)->length = 50;
    const Handles room = handles(f.project, f.q(), *f.q().clip(a));
    CHECK_EQ(room.before, 0);
    CHECK_EQ(room.after, 1200);
}

TEST(linked_trim_moves_both)
{
    Fixture f;
    const qint64 v = f.put(f.v(0), 0, 100, 10, "a", false, 5);
    f.put(f.a(0), 0, 100, 10, "a", false, 5);
    trim(f.project, f.q(), v, Edge::End, -30, Trim::Normal, true);
    CHECK_EQ(f.layout(f.a(0)), "0-70");
    trim(f.project, f.q(), v, Edge::End, -10, Trim::Normal, false);
    CHECK_EQ(f.layout(f.a(0)), "0-70");
    CHECK_EQ(f.layout(f.v(0)), "0-60");
}

TEST(slip_and_slide)
{
    Fixture f;
    f.put(f.v(0), 0, 50);
    const qint64 b = f.put(f.v(0), 50, 50, 1);
    const qint64 c = f.put(f.v(0), 100, 50);
    CHECK_EQ(slip(f.project, f.q(), {b}, -100), -25);
    CHECK_NEAR(f.q().clip(b)->in, 0, 1e-9);
    CHECK_EQ(slide(f.project, f.q(), b, 20), 20);
    CHECK_EQ(f.layout(f.v(0)), "0-70 70-120 120-150");
    CHECK_NEAR(f.q().clip(c)->in, 10.8, 1e-9);
    CHECK_EQ(slide(f.project, f.q(), b, 500), 29);
    CHECK(whole(f.q()));
}

TEST(speed_and_reverse)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 100, 20);
    f.put(f.v(0), 100, 50);
    set_speed(f.project, f.q(), {a}, 2, false, true);
    CHECK_EQ(f.layout(f.v(0)), "0-50 50-100");
    const Rate rate = f.q().rate;
    CHECK_NEAR(f.q().clip(a)->mediaTime(50, rate), 24, 1e-9);
    set_speed(f.project, f.q(), {a}, 2, true, false);
    CHECK_NEAR(f.q().clip(a)->mediaTime(0, rate), 24, 1e-9);
    CHECK_NEAR(f.q().clip(a)->mediaTime(50, rate), 20, 1e-9);
    set_speed(f.project, f.q(), {a}, 2, false, false);
    CHECK_NEAR(f.q().clip(a)->in, 20, 1e-9);
    stretch(f.project, f.q(), a, Edge::End, -25, true);
    CHECK_NEAR(f.q().clip(a)->speed, 4, 1e-9);
    CHECK_NEAR(f.q().clip(a)->mediaTime(25, rate), 24, 1e-9);
}

TEST(transitions_follow_their_cut)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 50), b = f.put(f.v(0), 50, 50);
    const qint64 x = add_transition(f.project, f.q(), f.v(0), 53, "dissolve", 20, 0, 10);
    CHECK(x != 0);
    const auto first = [&] { return f.q().track(f.v(0))->transitions.value(0); };
    CHECK_EQ(first().start(), 40);
    CHECK_EQ(first().end(), 60);
    trim(f.project, f.q(), a, Edge::End, 5, Trim::Roll, true);
    CHECK_EQ(first().at, 55);
    move(f.project, f.q(), {a, b}, 100, 0, 0, false);
    CHECK_EQ(first().at, 155);
    /* Up a track, with its clips. */
    move(f.project, f.q(), {a, b}, 0, 1, 0, false);
    CHECK_EQ(f.q().track(f.v(1))->transitions.size(), 1);
    CHECK_EQ(f.q().track(f.v(0))->transitions.size(), 0);
    move(f.project, f.q(), {b}, 10, 0, 0, false);
    CHECK_EQ(f.q().track(f.v(1))->transitions.size(), 0);
    /* Alone at the ends: a fade. */
    add_transition(f.project, f.q(), f.v(1), 100, "dissolve", 500, 0, 5);
    CHECK_EQ(f.q().track(f.v(1))->transitions.value(0).after, 55);
    CHECK_EQ(f.q().track(f.v(1))->transitions.value(0).left, 0);
    remove(f.project, f.q(), {a}, false);
    CHECK_EQ(f.q().track(f.v(1))->transitions.size(), 0);
    CHECK(whole(f.q()));
}

TEST(fades_of_a_clip)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 50), b = f.put(f.v(0), 50, 50);
    const auto fades = [&] { return f.q().track(f.v(0))->transitions; };
    /* Out of one and into the next, on the same cut. */
    CHECK_EQ(set_fade(f.project, f.q(), b, Edge::Start, 12, "dissolve"), 12);
    CHECK_EQ(set_fade(f.project, f.q(), a, Edge::End, 10, "dissolve"), 10);
    CHECK_EQ(fades().size(), 2);
    CHECK_EQ(fades().value(0).start(), 40);
    CHECK_EQ(fades().value(0).end(), 50);
    CHECK_EQ(fades().value(1).start(), 50);
    CHECK_EQ(fades().value(1).end(), 62);
    /* The two of a clip do not meet. */
    CHECK_EQ(set_fade(f.project, f.q(), a, Edge::Start, 80, "dissolve"), 40);
    CHECK_EQ(set_fade(f.project, f.q(), a, Edge::Start, 5, "dissolve"), 5);
    /* It stays with the edge as that moves, and with the clip. */
    trim(f.project, f.q(), a, Edge::End, -10, Trim::Normal, true);
    CHECK_EQ(fade_of(*f.q().track(f.v(0)), a, Edge::End)->at, 40);
    move(f.project, f.q(), {b}, 100, 0, 0, false);
    CHECK_EQ(fade_of(*f.q().track(f.v(0)), b, Edge::Start)->at, 150);
    /* Cut in two: in at the first piece, out at the second. */
    const Ids right = razor(f.project, f.q(), 20, {a});
    CHECK(fade_of(*f.q().track(f.v(0)), a, Edge::Start) && !fade_of(*f.q().track(f.v(0)), a, Edge::End));
    CHECK(!right.isEmpty() && fade_of(*f.q().track(f.v(0)), *right.begin(), Edge::End));
    CHECK(whole(f.q()));
    QTemporaryDir folder;
    QString error;
    Project back;
    CHECK(save_project(folder.filePath("p.fxvp"), f.project, &error) && load_project(folder.filePath("p.fxvp"), back, &error));
    CHECK(back.sequences.value(0).tracks == f.project.sequences.value(0).tracks);
    CHECK_EQ(set_fade(f.project, f.q(), b, Edge::Start, 0, "dissolve"), 0);
    CHECK(!fade_of(*f.q().track(f.v(0)), b, Edge::Start));
    /* A fade, and a transition with the clip beside it. */
    const qint64 piece = *right.begin();
    set_fade(f.project, f.q(), a, Edge::End, 6, "film_dissolve");
    set_fade(f.project, f.q(), piece, Edge::Start, 8, "dissolve");
    const qint64 out = fade_of(*f.q().track(f.v(0)), a, Edge::End)->id;
    CHECK(join_fade(f.q(), out));
    const auto joined = [&] {
        for (const Transition &x : fades())
            if (x.id == out)
                return x;
        return Transition{};
    };
    CHECK(joined().left == a && joined().right == piece && !joined().alone && joined().kind == "film_dissolve");
    CHECK_EQ(joined().before, 6);
    CHECK_EQ(joined().after, 8);
    CHECK(whole(f.q()));
    CHECK(part_transition(f.project, f.q(), out));
    CHECK_EQ(fade_of(*f.q().track(f.v(0)), a, Edge::End)->before, 6);
    CHECK_EQ(fade_of(*f.q().track(f.v(0)), piece, Edge::Start)->after, 8);
    /* One fade only: half of it on each side. Nothing beside it: no. */
    set_fade(f.project, f.q(), piece, Edge::Start, 0, {});
    CHECK(join_fade(f.q(), out));
    CHECK_EQ(joined().before, 3);
    CHECK_EQ(joined().after, 3);
    set_fade(f.project, f.q(), b, Edge::End, 5, "dissolve");
    CHECK(!join_fade(f.q(), fade_of(*f.q().track(f.v(0)), b, Edge::End)->id));
    /* Its curve: fuller all along, whichever way it goes, and the same once
     * it has been a transition and back. */
    CHECK(part_transition(f.project, f.q(), out));
    set_fade(f.project, f.q(), a, Edge::End, 6, {}, 50.0);
    const auto own = [&] { return *fade_of(*f.q().track(f.v(0)), a, Edge::End); };
    CHECK(1 - own().through(0.5) > 0.6);
    CHECK_NEAR(own().through(0), 0, 1e-9);
    CHECK_NEAR(own().through(1), 1, 1e-9);
    const double was = own().through(0.3);
    join_fade(f.q(), own().id);
    part_transition(f.project, f.q(), out);
    CHECK_NEAR(own().through(0.3), was, 1e-9);
    set_fade(f.project, f.q(), a, Edge::End, 7, {});
    CHECK_EQ(own().curve, 50);
    Transition rise;
    rise.right = 1;
    rise.curve = 50;
    CHECK(rise.through(0.5) > 0.6);
    /* A cut that two clips share is not a fade. */
    add_transition(f.project, f.q(), f.v(0), 20, "dissolve", 10, 0, 1);
    bool shared = false;
    CHECK(!fade_of(*f.q().track(f.v(0)), a, Edge::End, &shared) && shared);
    CHECK_EQ(set_fade(f.project, f.q(), a, Edge::End, 9, "dissolve"), 0);
}

TEST(razor_through_a_transition_clip)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 50);
    f.put(f.v(0), 50, 50);
    add_transition(f.project, f.q(), f.v(0), 50, "dissolve", 10, 0, 1);
    razor(f.project, f.q(), 20, {a});
    CHECK_EQ(f.q().track(f.v(0))->transitions.size(), 1);
    CHECK_EQ(f.q().track(f.v(0))->transitions.value(0).at, 50);
    CHECK(whole(f.q()));
}

TEST(lift_extract_and_gaps)
{
    Fixture f;
    f.put(f.v(0), 0, 100);
    f.put(f.a(0), 0, 100);
    extract(f.project, f.q(), 20, 50);
    CHECK_EQ(f.layout(f.v(0)), "0-20 20-70");
    CHECK_EQ(f.layout(f.a(0)), "0-20 20-70");
    remove(f.project, f.q(), {f.q().track(f.v(0))->clips[0].id}, false);
    CHECK_EQ(f.layout(f.v(0)), "20-70");
    CHECK(!close_gap(f.project, f.q(), f.v(0), 5)); /* the sound is there */
    remove(f.project, f.q(), {f.q().track(f.a(0))->clips[0].id}, false);
    CHECK(close_gap(f.project, f.q(), f.v(0), 5));
    CHECK_EQ(f.layout(f.v(0)), "0-50");
    CHECK_EQ(f.layout(f.a(0)), "0-50");
}

TEST(ripple_delete)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 40), b = f.put(f.a(0), 0, 40);
    f.put(f.v(0), 40, 10);
    f.put(f.a(0), 40, 10);
    remove(f.project, f.q(), {a, b}, true);
    CHECK_EQ(f.layout(f.v(0)), "0-10");
    CHECK_EQ(f.layout(f.a(0)), "0-10");
}

TEST(moves_stay_on_the_tracks)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 10, 40);
    CHECK(move(f.project, f.q(), {a}, -50, 9, 0, false));
    CHECK_EQ(f.layout(f.v(1)), "0-40");
    f.put(f.v(1), 40, 40);
    move(f.project, f.q(), {a}, 20, 0, 0, false);
    CHECK_EQ(f.layout(f.v(1)), "20-60 60-80");
    CHECK(whole(f.q()));
}

TEST(nesting_is_seen)
{
    Fixture f;
    const QString outer = f.q().id;
    const Sequence inner = make_sequence(f.project, "Inner", 1920, 1080, {25, 1}, 1, 1);
    f.project.sequences.append(inner);
    MediaItem item;
    item.id = "q";
    item.kind = MediaKind::Sequence;
    item.sequence = inner.id;
    f.project.media.append(item);
    f.put(f.v(0), 0, 40, 0, "q");
    CHECK(f.project.nests(inner.id, outer));
    CHECK(!f.project.nests(outer, inner.id));
    CHECK(f.project.nests(outer, outer));
}

TEST(file_round_trip)
{
    Fixture f;
    const qint64 a = f.put(f.v(0), 0, 40);
    f.put(f.v(0), 40, 40);
    add_transition(f.project, f.q(), f.v(0), 40, "dissolve", 10, 0, 1);
    Clip *clip = f.q().clip(a);
    clip->params["scale"].addKey(1, 50, Ease::Hold);
    clip->params["scale"].addKey(2, 150);
    clip->effects.append({f.project.newId(), "blur", false, {{"size", Param(4)}}, {{"file", "x.png"}}});
    clip->settings["blend"] = "screen";
    clip->speed = 1.5;
    clip->reverse = true;
    f.q().markers.append({f.project.newId(), 5, 3, "n", "c", "#ff0000"});
    f.project.media[0].angles.append({"a", "Camera 1", -1.25});
    QTemporaryDir folder;
    QString error;
    const QString path = folder.filePath("p.fxvp");
    CHECK(save_project(path, f.project, &error));
    Project back;
    CHECK(load_project(path, back, &error));
    CHECK(back == f.project);
    CHECK(!Project::fromJson({{"application", "other"}}, back, &error));
}

TEST(moved_folder_still_opens)
{
    QTemporaryDir folder;
    QDir(folder.path()).mkpath("one/media");
    QFile media(folder.filePath("one/media/a.mov"));
    CHECK(media.open(QIODevice::WriteOnly));
    media.close();
    Fixture f;
    f.project.media[0].path = folder.filePath("one/media/a.mov");
    QString error;
    CHECK(save_project(folder.filePath("one/p.fxvp"), f.project, &error));
    CHECK(QDir(folder.path()).rename("one", "two"));
    Project back;
    CHECK(load_project(folder.filePath("two/p.fxvp"), back, &error));
    CHECK_EQ(back.media[0].path.toStdString(), folder.filePath("two/media/a.mov").toStdString());
}

namespace {
/* Two cameras and a recorder, the second 1.3 s and the recorder half a second
 * after the first; the sequence has a shot of each camera and the sound of the
 * recorder. */
struct Cameras : Fixture {
    QString id;
    Cameras()
    {
        MediaItem two = project.media[0], mic = project.media[0];
        two.id = "b";
        two.name = "b.mp4";
        mic.id = "c";
        mic.name = "c.wav";
        mic.video = false;
        MediaItem item;
        item.id = "m";
        item.name = "Talk";
        item.kind = MediaKind::Multicam;
        item.video = item.audio = true;
        item.width = 1280;
        item.height = 720;
        item.fps = 25;
        item.angles = {{"a", "One", 0}, {"b", "Two", 1.3}, {"c", "Mic", 0.51}};
        item.settings["audio"] = "2";
        project.media << two << mic << item;
        put(v(0), 0, 100, 4, "m");
        const qint64 second = put(v(0), 100, 100, 8, "m");
        q().clip(second)->angle = 1;
        const qint64 sound = put(a(0), 0, 200, 4, "m");
        q().clip(sound)->settings["audio_angle"] = "2";
    }
    const MediaItem &item() { return *std::as_const(project).item("m"); }
    Sequence &own() { return *project.sequence(item().sequence); }
    QString names()
    {
        QStringList list;
        for (const Angle &a : item().angles)
            list << a.name + (a.video ? "v" : "") + (a.audio ? "a" : "");
        return list.join(' ');
    }
    int angle(int n) { return q().track(v(0))->clips[n].angle; }
    QString sound() { return q().track(a(0))->clips[0].settings.value("audio_angle"); }
};
} // namespace

TEST(multicam_opens_as_a_timeline)
{
    Cameras f;
    const Project closed = f.project;
    const QString id = open_multicam(f.project, "m");
    CHECK(!id.isEmpty());
    CHECK_EQ(open_multicam(f.project, "m"), id);
    CHECK_EQ(f.names(), QString("Oneva Twova Mica"));
    CHECK_EQ(int(f.own().rows(true).size()), 2);
    CHECK_EQ(int(f.own().rows(false).size()), 3);
    CHECK_EQ(f.own().tracks[1].name, QString("Two"));
    CHECK(whole(f.own()));
    /* Every camera is where it was, to the sample. */
    for (double t : {2.0, 7.32, 50.0})
        for (int i = 0; i < 3; ++i)
            for (const bool video : {true, false}) {
                const AngleAt was = angle_at(closed, *closed.item("m"), i, t, video), is = angle_at(f.project, f.item(), i, t, video);
                CHECK_EQ(was.media ? was.media->id : QString(), is.media ? is.media->id : QString());
                if (was.media) {
                    CHECK_NEAR(was.time, is.time, 1e-9);
                }
            }
    CHECK_NEAR(f.project.durationOf(f.item()), 101.3, 0.05);
    /* Not inside itself. */
    CHECK(f.project.nests(id, id));
    CHECK(f.project.nests(id, f.q().id));
    CHECK(!f.project.nests(f.q().id, id));
    /* As a file, and back. */
    Project back;
    QString error;
    CHECK(Project::fromJson(f.project.toJson(), back, &error));
    CHECK(back == f.project);
}

TEST(multicam_follows_its_tracks)
{
    Cameras f;
    open_multicam(f.project, "m");
    /* An empty track is no camera; with a clip it is, with the sound linked to it. */
    const qint64 video = add_track(f.project, f.own(), true), audio = add_track(f.project, f.own(), false);
    update_multicams(f.project);
    CHECK_EQ(int(f.item().angles.size()), 3);
    Clip clip;
    clip.media = "a";
    clip.length = 50;
    clip.link = f.project.newId();
    place(f.project, f.own(), {{video, clip}, {audio, clip}}, false);
    update_multicams(f.project);
    CHECK_EQ(f.names(), QString("Oneva Twova ava Mica"));
    /* The recorder is the fourth now, and still what is heard. */
    CHECK_EQ(f.sound(), QString("3"));
    CHECK_EQ(f.item().settings.value("audio"), QString("3"));
    CHECK_EQ(f.angle(1), 1);
    /* A name given to the track is the camera's. */
    f.own().track(video)->name = "Guest";
    update_multicams(f.project);
    CHECK_EQ(f.item().angles[2].name, QString("Guest"));
    /* Without the first camera the second is first, and the shot shows it still. */
    const qint64 first = f.item().angles[0].video;
    f.own().tracks.removeIf([&](const Track &t) { return t.id == first; });
    update_multicams(f.project);
    CHECK_EQ(f.names(), QString("Twova Guestva Onea Mica"));
    CHECK_EQ(f.angle(1), 0);
    CHECK_EQ(f.angle(0), 0);
    CHECK_EQ(f.sound(), QString("3"));
    const Project before = f.project;
    update_multicams(f.project);
    CHECK(before == f.project);
}

TEST(multicam_to_plain_clips)
{
    Cameras closed;
    Clip *shot = closed.q().clip(closed.q().track(closed.v(0))->clips[1].id);
    shot->params["scale"].addKey(8, 100, Ease::Linear);
    shot->params["scale"].addKey(10, 200, Ease::Linear);
    CHECK_EQ(flatten_multicams(closed.project, closed.q(), {}), 3);
    const Clip plain = closed.q().track(closed.v(0))->clips[1];
    CHECK_EQ(plain.media, QString("b"));
    CHECK_NEAR(plain.in, 6.7, 1e-9);
    /* The keyframes stay on their moments. */
    CHECK_NEAR(plain.param("scale", 6.7), 100, 1e-6);
    CHECK_NEAR(plain.param("scale", 7.7), 150, 1e-6);

    Cameras f;
    open_multicam(f.project, "m");
    /* The second camera: cut at 10 s of the multicam (frame 150 of the
     * sequence), the rest faster, dissolving, with a gap from 11 s on. */
    const qint64 track = f.own().tracks[1].id;
    const Ids rest = razor(f.project, f.own(), 250, {f.own().track(track)->clips[0].id});
    Clip *second = f.own().clip(*rest.begin());
    second->length = 25;
    second->speed = 2;
    second->params["scale"] = Param(50);
    add_transition(f.project, f.own(), track, 250, "dissolve", 10, 0, 1);
    update_multicams(f.project);
    f.q().clip(f.q().track(f.v(0))->clips[1].id)->params["scale"] = Param(120);
    CHECK_EQ(flatten_multicams(f.project, f.q(), {f.q().track(f.v(0))->clips[1].id}), 1);
    CHECK(whole(f.q()));
    const Track &row = *std::as_const(f.q()).track(f.v(0));
    CHECK_EQ(f.layout(f.v(0)), std::string("0-100 100-150 150-175"));
    CHECK_EQ(row.clips[0].media, QString("m"));
    CHECK_EQ(row.clips[1].media, QString("b"));
    CHECK_NEAR(row.clips[1].in, 6.7, 1e-6);
    CHECK_NEAR(row.clips[2].in, 8.7, 1e-6);
    CHECK_NEAR(row.clips[2].speed, 2, 1e-9);
    CHECK_NEAR(row.clips[1].param("scale", 7), 120, 1e-9);
    CHECK_NEAR(row.clips[2].param("scale", 9), 60, 1e-9);
    CHECK_EQ(int(row.transitions.size()), 1);
    if (!row.transitions.isEmpty()) {
        CHECK_EQ(row.transitions[0].at, 150);
        CHECK_EQ(row.transitions[0].start(), 145);
    }
    /* Backwards, and at half its speed. */
    Cameras r;
    open_multicam(r.project, "m");
    razor(r.project, r.own(), 250, {r.own().tracks[0].clips[0].id});
    Clip *back = r.q().clip(r.q().track(r.v(0))->clips[0].id);
    back->reverse = true;
    back->speed = 0.5;
    back->in = 11;
    CHECK_EQ(flatten_multicams(r.project, r.q(), {back->id}), 1);
    CHECK_EQ(r.layout(r.v(0)), std::string("0-50 50-100 100-200"));
    CHECK_NEAR(r.q().track(r.v(0))->clips[0].in, 11, 1e-6);
    CHECK_NEAR(r.q().track(r.v(0))->clips[1].in, 10, 1e-6);
    CHECK(r.q().track(r.v(0))->clips[1].reverse);
}

/* Whatever is done, in whatever order, the sequence stays whole. */
TEST(random_edits_leave_it_whole)
{
    for (unsigned seed = 1; seed <= 300; ++seed) {
        std::mt19937 random(seed);
        const auto r = [&](int n) { return int(random() % unsigned(n)); };
        Fixture f;
        for (int step = 0; step < 60; ++step) {
            Ids ids;
            QList<qint64> all;
            for (const Track &t : std::as_const(f.q().tracks))
                for (const Clip &c : t.clips)
                    all << c.id;
            for (int i = 0; i < 1 + r(3) && !all.isEmpty(); ++i)
                ids.insert(all[r(int(all.size()))]);
            const qint64 one = all.isEmpty() ? 0 : all[r(int(all.size()))];
            const qint64 track = f.q().tracks[r(4)].id;
            const int kind = r(15), by = r(121) - 60;
            const Edge edge = r(2) ? Edge::Start : Edge::End;
            switch (kind) {
            case 0:
            case 1: f.put(track, r(400), 1 + r(90), r(90), r(4) ? "a" : "s", r(2), r(3) ? 0 : 1000 + r(4)); break;
            case 2: razor(f.project, f.q(), r(400), linked(f.q(), ids)); break;
            case 3: move(f.project, f.q(), linked(f.q(), ids), by, r(3) - 1, r(3) - 1, r(2)); break;
            case 4: remove(f.project, f.q(), ids, r(2)); break;
            case 5: trim(f.project, f.q(), one, edge, by, Trim(r(3)), r(2)); break;
            case 6: slip(f.project, f.q(), ids, by); break;
            case 7: if (one) slide(f.project, f.q(), one, by); break;
            case 8: if (one) stretch(f.project, f.q(), one, edge, by, r(2)); break;
            case 9: set_speed(f.project, f.q(), ids, 0.25 + r(12) / 4.0, r(2), r(2)); break;
            case 10: add_transition(f.project, f.q(), track, r(400), "dissolve", 1 + r(60), r(3) - 1, 40); break;
            case 11: extract(f.project, f.q(), r(200), 200 + r(100)); break;
            case 14:
                for (const Track &t : QList<Track>(f.q().tracks))
                    if (!t.transitions.isEmpty()) {
                        const qint64 x = t.transitions[r(int(t.transitions.size()))].id;
                        r(2) ? join_fade(f.q(), x) : part_transition(f.project, f.q(), x);
                    }
                break;
            case 13: if (one) set_fade(f.project, f.q(), one, edge, r(80), "dissolve"); break;
            case 12: close_gap(f.project, f.q(), track, r(400)); break;
            }
            if (!whole(f.q())) {
                std::printf("  seed %u, step %d, edit %d\n", seed, step, kind);
                CHECK(whole(f.q()));
                return;
            }
        }
    }
}

TEST(captions_go_along)
{
    Fixture f;
    f.put(f.v(0), 0, 500);
    const auto words = [&](std::initializer_list<std::pair<int, int>> times) {
        f.q().captions.clear();
        for (const auto &[start, length] : times)
            f.q().captions.append(Caption{f.project.newId(), start, length, "x"});
    };
    words({{0, 50}, {80, 60}, {150, 20}, {190, 60}, {300, 50}});
    extract(f.project, f.q(), 100, 200);
    /* Before; its end cut; gone; its start cut; moved. */
    const QList<Caption> &c = f.q().captions;
    CHECK_EQ(c.size(), 4);
    CHECK_EQ(c[0].end(), 50);
    CHECK_EQ(c[1].start, 80);
    CHECK_EQ(c[1].end(), 100);
    CHECK_EQ(c[2].start, 100);
    CHECK_EQ(c[2].end(), 150);
    CHECK_EQ(c[3].start, 200);
    words({{50, 100}});
    extract(f.project, f.q(), 80, 100);
    CHECK_EQ(f.q().captions[0].start, 50);
    CHECK_EQ(f.q().captions[0].length, 80);
    CHECK(f.q().captionAt(129) != nullptr);
    CHECK(f.q().captionAt(130) == nullptr);
}

TEST(captions_and_eases_are_kept)
{
    Fixture f;
    const qint64 id = f.put(f.v(0), 0, 50);
    Clip *clip = f.q().clip(id);
    clip->speed = 1e-6; /* a frozen picture */
    Param &across = clip->params["x"];
    across.addKey(0, 0, Ease::Start);
    across.addKey(1, 100, Ease::End);
    across.addKey(2, 200, Ease::Linear);
    CHECK_NEAR(across.at(0.5), 25, 1e-6);
    CHECK_NEAR(across.at(1.5), 175, 1e-6);
    clip->settings["text"] = "Γεια\nσου";
    f.q().captions.append(Caption{f.project.newId(), 5, 20, "Ένα\nδύο"});
    f.q().captionLook["size"] = "60";
    f.q().captionsShown = false;
    QTemporaryDir folder;
    QString error;
    CHECK(save_project(folder.filePath("p.fxvp"), f.project, &error));
    Project back;
    CHECK(load_project(folder.filePath("p.fxvp"), back, &error));
    CHECK(back == f.project);
}

TEST(subtitles_read_and_written)
{
    const Rate rate{25, 1};
    const QList<Caption> read = read_captions("\ufeff1\r\n00:00:01,000 --> 00:00:03,000\r\n<i>One</i>\r\ntwo\r\n\r\n"
                                              "2\r\n00:00:02,500 --> 00:00:04,000\r\nThree\r\n", rate);
    CHECK_EQ(read.size(), 2);
    CHECK_EQ(read[0].text, QString("One\ntwo"));
    CHECK_EQ(read[0].start, 25);
    CHECK_EQ(read[0].end(), read[1].start); /* not over one another */
    CHECK_EQ(read_captions("WEBVTT\n\n00:01.000 --> 00:02.000 align:start\nHi\n", rate).size(), 1);
    Fixture f;
    f.q().captions = read;
    for (const QString &text : {write_srt(f.q()), write_vtt(f.q())}) {
        const QList<Caption> again = read_captions(text, rate);
        CHECK(again == read);
    }
}

TEST(what_other_programs_open)
{
    Fixture f;
    f.project.media[0].path = "C:/Βίντεο & <x>/a b.mp4";
    f.put(f.v(0), 0, 100, 2, "a", false, 77);
    f.put(f.a(0), 0, 100, 2, "a", false, 77);
    const qint64 fast = f.put(f.v(0), 100, 50, 10);
    set_speed(f.project, f.q(), {fast}, 2, true, false);
    add_transition(f.project, f.q(), f.v(0), 100, "dissolve", 20, 0, 40);
    MediaItem title;
    title.id = "t";
    title.kind = MediaKind::Title;
    title.video = true;
    f.project.media.append(title);
    f.put(f.v(1), 10, 20, 0, "t");
    int skipped = 0;
    const QByteArray xml = write_xml(f.project, f.q(), &skipped);
    CHECK_EQ(skipped, 1);
    QXmlStreamReader reader(xml);
    int clips = 0, links = 0, transitions = 0;
    while (!reader.atEnd())
        if (reader.readNext() == QXmlStreamReader::StartElement) {
            clips += reader.name() == QLatin1String("clipitem");
            links += reader.name() == QLatin1String("linkclipref");
            transitions += reader.name() == QLatin1String("transitionitem");
        }
    CHECK(!reader.hasError());
    CHECK_EQ(clips, 3);
    CHECK_EQ(links, 4);
    CHECK_EQ(transitions, 1);
    const QString edl = write_edl(f.project, f.q(), f.v(0));
    CHECK(edl.contains("001  AX       V     C        00:00:02:00 00:00:06:00 00:00:00:00 00:00:04:00"));
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    return run_tests(argc, argv);
}
