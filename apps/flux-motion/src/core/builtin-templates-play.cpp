#include "builtin-templates-kit.h"

/* Two collections for the lighter side of a channel: Gaming (streams and
 * tournaments, built from stepped blocks) and Retro (television of the
 * seventies, built from stripes that turn corners). The names, people and
 * figures are examples. */
namespace fxm::templates::kit {

namespace {

/* ── Gaming ──────────────────────────────────────────────────────── */
namespace gaming {
constexpr const char *kFace = "Bahnschrift";
constexpr const char *kTight = "Bold Condensed";
constexpr const char *kStrong = "Bold SemiCondensed";
constexpr uint32_t kInk0 = 0xFF101215, kCoal = 0xFF1D2126, kStone = 0xFF2C3239, kYellow = 0xFFF7DF1E,
                   kChalk = 0xFFF3F3EE, kDust = 0xFFA9B0B8, kBlue = 0xFF2FB8E6, kRed0 = 0xFFFF5436;

/* A box with one square bitten out of its lower right corner. */
Item stepped(Builder &b, const std::string &name, double left, double top, double w, double h, double step, uint32_t color)
{
    const double x = 1.0 - step / w, y = 1.0 - step / h;
    return poly(b, name, left, top, w, h, {{0, 0}, {1, 0}, {1, y}, {x, y}, {x, 1}, {0, 1}}, color, 0.0, 0.0);
}

/* The same with the lower left corner bitten out. */
Item stepped_left(Builder &b, const std::string &name, double left, double top, double w, double h, double step, uint32_t color)
{
    const double x = step / w, y = 1.0 - step / h;
    return poly(b, name, left, top, w, h, {{0, 0}, {1, 0}, {1, 1}, {x, 1}, {x, y}, {0, y}}, color, 0.0, 0.0);
}

/* A heart drawn on a grid of 7 by 6 squares. */
Item heart(Builder &b, const std::string &name, double x, double y, double cell, uint32_t color)
{
    constexpr double w = 7, h = 6;
    return poly(b, name, x, y, cell * w, cell * h,
                {{1 / w, 0}, {3 / w, 0}, {3 / w, 1 / h}, {4 / w, 1 / h}, {4 / w, 0}, {6 / w, 0}, {6 / w, 1 / h}, {1, 1 / h},
                 {1, 3 / h}, {6 / w, 3 / h}, {6 / w, 4 / h}, {5 / w, 4 / h}, {5 / w, 5 / h}, {4 / w, 5 / h}, {4 / w, 1},
                 {3 / w, 1}, {3 / w, 5 / h}, {2 / w, 5 / h}, {2 / w, 4 / h}, {1 / w, 4 / h}, {1 / w, 3 / h}, {0, 3 / h},
                 {0, 1 / h}, {1 / w, 1 / h}}, color);
}

/* Blocks drop into place, one column after the other. */
void blocks(Builder &b, double left, double floor, double size, std::initializer_list<int> heights, double delay)
{
    const uint32_t colors[3] = {kCoal, kStone, 0xFF23282E};
    int column = 0, index = 0;
    for (const int height : heights) {
        for (int row = 0; row < height; ++row, ++index) {
            const bool lit = row == height - 1 && (column == 2 || column == 4);
            auto block = b.box(numbered("Block", index), left + column * size, floor - (row + 1) * size, size, size,
                               lit ? kYellow : colors[(column + row * 2) % 3]);
            b.slide(block, Dir::Up, delay + column * 0.04 + row * 0.09, 0.0, floor, 0.45);
        }
        ++column;
    }
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto block = b.box("Team Block", 96, 820, 172, 172, kYellow);
        b.wipe(block, 0.0, 0.0, Dir::Up, 0.35);
        auto tag = b.text("Team Tag", "PHX", 182, 909, 160, 110, kFace, kTight, 92, kInk0, Center);
        b.rise(tag, 0.2, 0.1, 0.4);
        auto plate = stepped(b, "Name Plate", 268, 820, 860, 172, 34, kInk0);
        b.wipe(plate, 0.1, 0.05, Dir::Left, 0.45);
        auto name = b.text("Player", main, 304, 876, 780, 112, kFace, kTight, 100, kChalk);
        b.rise(name, 0.3, 0.15, 0.45);
        auto detail = b.text("Details", "Nikos Vardas, support", 306, 952, 740, 54, kFace, kStrong, 40, kYellow);
        b.rise(detail, 0.4, 0.1, 0.45);
        break;
    }
    case 2: {
        hold_at(t, 8.0, 2.5);
        const char *teams[2] = {"Phoenix", "Titans"};
        const char *rounds[2] = {"11", "8"};
        const uint32_t sides[2] = {kBlue, kRed0};
        const int wins[2] = {1, 0};
        for (int i = 0; i < 2; ++i) {
            const Dir from = i ? Dir::Left : Dir::Right; /* out of the middle */
            auto plate = i ? stepped(b, "Team 2 Plate", 1170, 40, 380, 96, 24, kInk0)
                           : stepped_left(b, "Team 1 Plate", 370, 40, 380, 96, 24, kInk0);
            b.wipe(plate, 0.2, 0.0, from, 0.4);
            auto team = b.text(numbered("Team", i), i ? teams[i] : main, i ? 1200 : 720, 90, 320, 80, kFace, kStrong, 58, kChalk, i ? Left : Right);
            b.rise(team, 0.4, 0.1, 0.4);
            auto score = b.box(numbered("Round Box", i), i ? 1058 : 750, 40, 112, 96, sides[i]);
            b.wipe(score, 0.1, 0.0, from, 0.3);
            auto value = b.text(numbered("Rounds", i), rounds[i], i ? 1114 : 806, 91, 104, 92, kFace, kTight, 84, kInk0, Center);
            b.rise(value, 0.3, 0.1, 0.4);
            /* Maps won in a best of three. */
            for (int m = 0; m < 2; ++m) {
                auto pip = b.box(numbered("Team", i) + " Map " + std::to_string(m + 1), i ? 1170 + m * 58 : 698 - m * 58, 144, 52, 14,
                                 m < wins[i] ? sides[i] : kStone);
                b.fade(pip, 0.45 + m * 0.06, 0.05, 0.3);
            }
        }
        auto middle = b.box("Clock Plate", 862, 40, 196, 140, kYellow);
        b.wipe(middle, 0.0, 0.0, Dir::Up, 0.3);
        fact(b, "Round Time", "1:24", 960, 88, 184, 84, kFace, kTight, 82, kInk0, Center, 0.2, 0.1);
        fact(b, "Round", "Round 20", 960, 150, 184, 46, kFace, kStrong, 34, kInk0, Center, 0.25, 0.1);
        break;
    }
    case 3: {
        hold_at(t, 10.0, 3.5);
        background(b, kInk0, kInk0);
        feed(b, "Window 1 (Game)", 0, 0, 1536, 864, 0.1, Dir::Left, kStone);
        feed(b, "Window 2 (Player)", 1552, 0, 368, 368, 0.2, Dir::Right, kStone);
        auto goal = b.text("Goal", "Follower goal", 1552, 424, 340, 54, kFace, kStrong, 42, kChalk);
        b.rise(goal, 0.5, 0.15, 0.4);
        auto count = b.text("Goal Count", "820 of 1,000", 1552, 482, 340, 64, kFace, kTight, 56, kYellow);
        b.rise(count, 0.55, 0.15, 0.4);
        for (int i = 0; i < 10; ++i) {
            auto cell = b.box(numbered("Goal Cell", i), 1552 + i * 34, 530, 28, 28, i < 8 ? kYellow : kStone);
            b.fade(cell, 0.6 + i * 0.04, 0.1, 0.2);
        }
        const char *what[2] = {"Newest follower", "Top supporter"};
        const char *who[2] = {"pixel_panda", "Captain Moss"};
        for (int i = 0; i < 2; ++i) {
            const double y = 640 + i * 130;
            auto kind = label(b.text(what[i], what[i], 1552, y, 340, 48, kFace, kStrong, 36, kDust));
            b.rise(kind, 0.65 + i * 0.1, 0.15, 0.4);
            auto name = b.text(std::string(what[i]) + " Name", who[i], 1552, y + 52, 340, 60, kFace, kStrong, 48, kChalk);
            b.rise(name, 0.7 + i * 0.1, 0.15, 0.4);
        }
        auto band = b.box("Title Band", 0, 880, 1536, 200, kYellow);
        b.wipe(band, 0.25, 0.05, Dir::Left, 0.5);
        auto title = b.text("Title", main, 40, 986, 1450, 180, kFace, kTight, 160, kInk0, Left, -2.0);
        b.rise(title, 0.5, 0.15);
        auto corner = b.box("Channel Block", 1552, 880, 368, 200, kCoal);
        b.wipe(corner, 0.35, 0.05, Dir::Right, 0.4);
        auto place = b.text("Channel", "Ranked, season 9", 1580, 982, 320, 60, kFace, kStrong, 44, kChalk);
        b.rise(place, 0.6, 0.15, 0.4);
        break;
    }
    case 4: {
        loop_between(t, 11.0, 2.5, 9.0);
        background(b, kInk0, kInk0);
        blocks(b, 1056, 984, 144, {1, 2, 1, 3, 4, 6}, 0.1);
        auto detail = b.text("Details", "Ranked with viewers at 21:00", 96, 132, 1200, 80, kFace, kStrong, 60, kYellow);
        b.rise(detail, 0.6, 0.25);
        auto title = b.text("Title", main, 84, 690, 1740, 400, kFace, kTight, 350, kChalk, Left, -6.0);
        b.rise(title, 0.7, 0.25, 0.7);
        /* The loading bar fills square by square over the loop. */
        for (int i = 0; i < 20; ++i) {
            auto cell = b.box(numbered("Load Cell", i), i * 96.0, 984, 96, 96, kStone);
            b.wipe(cell, 0.5 + i * 0.02, 0.1, Dir::Down, 0.2);
        }
        for (int i = 0; i < 20; ++i) {
            auto lit = b.box(numbered("Loaded Cell", i), i * 96.0, 984, 97, 96, kYellow);
            lit->in_time = 0.0;
            const double at = t.loop_start + 0.2 + i * (t.loop_end - t.loop_start - 0.9) / 20.0;
            keys(lit->opacity, {{0.0, 0.0}, {at, 0.0}, {at + 0.08, 1.0}, {t.loop_end - 0.3, 1.0}, {t.loop_end, 0.0}});
        }
        break;
    }
    case 5: {
        hold_at(t, 9.0, 3.5);
        /* The two sides meet along a staircase. */
        auto left = b.box("Left Side", 0, 0, 1924, 1080, 0xFF0F5F80);
        b.slide(left, Dir::Left, 0.0, 0.0, 1920, 0.6);
        auto right = poly(b, "Right Side", 600, 0, 1320, 1080,
                          {{6 / 11.0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 5 / 6.0}, {1 / 11.0, 5 / 6.0}, {1 / 11.0, 4 / 6.0}, {2 / 11.0, 4 / 6.0},
                           {2 / 11.0, 3 / 6.0}, {3 / 11.0, 3 / 6.0}, {3 / 11.0, 2 / 6.0}, {4 / 11.0, 2 / 6.0}, {4 / 11.0, 1 / 6.0}, {6 / 11.0, 1 / 6.0}},
                          0xFFB9341C, 0.0, 0.0);
        b.slide(right, Dir::Right, 0.1, 0.0, 1400, 0.6);
        auto versus = b.box("Versus Block", 840, 420, 240, 240, kYellow);
        b.pop(versus, 0.55, 0.15, 0.3);
        auto word = label(b.text("Versus", "vs", 960, 532, 220, 210, kFace, kTight, 180, kInk0, Center));
        b.pop(word, 0.6, 0.15, 0.3);
        auto first = b.text("Player 1", main, 88, 220, 1040, 300, kFace, kTight, 250, kWhite, Left, -4.0);
        b.rise(first, 0.45, 0.2, 0.6);
        auto first_team = b.text("Team 1", "Phoenix, first seed", 96, 384, 760, 76, kFace, kStrong, 56, 0xFFBDEBFA);
        b.rise(first_team, 0.6, 0.15);
        auto second = b.text("Player 2", "Ironfox", 1832, 900, 1040, 300, kFace, kTight, 250, kWhite, Right, -4.0);
        b.rise(second, 0.55, 0.2, 0.6);
        auto second_team = b.text("Team 2", "Titans, fourth seed", 1824, 736, 760, 76, kFace, kStrong, 56, 0xFFFFD3C9, Right);
        b.rise(second_team, 0.7, 0.15);
        break;
    }
    case 6: {
        hold_at(t, 6.0, 2.5);
        auto block = b.box("Heart Block", 610, 72, 200, 200, kYellow);
        b.pop(block, 0.0, 0.05, 0.25);
        auto shape = heart(b, "Heart", 710, 174, 20, kRed0);
        b.fade(shape, 0.12, 0.1, 0.1);
        /* Two beats, then it rests. */
        keys_scale(*shape, {{0.0, 0.0}, {0.2, 1.2}, {0.36, 1.0}, {0.9, 1.0}, {1.02, 1.22}, {1.2, 1.0}, {1.34, 1.22}, {1.56, 1.0}});
        auto plate = stepped(b, "Alert Plate", 810, 72, 660, 200, 40, kInk0);
        b.wipe(plate, 0.15, 0.05, Dir::Left, 0.4);
        auto name = b.text("Name", main, 848, 144, 600, 110, kFace, kTight, 100, kChalk);
        b.rise(name, 0.35, 0.15, 0.45);
        auto what = b.text("Message", "is now following", 850, 226, 560, 56, kFace, kStrong, 44, kYellow);
        b.rise(what, 0.45, 0.1, 0.4);
        break;
    }
    case 7: {
        hold_at(t, 14.0, 4.5);
        background(b, kInk0, kInk0);
        auto heading = b.text("Heading", main, 90, 120, 1200, 160, kFace, kTight, 140, kChalk, Left, -2.0);
        b.rise(heading, 0.2, 0.2, 0.6);
        const char *phase[3] = {"Quarter-finals", "Semi-finals", "Final"};
        struct Game {
            const char *a, *b, *sa, *sb;
            int winner; /* 0, 1 or 2 for a match still to play */
        };
        const Game games[7] = {{"Phoenix", "Nomads", "2", "0", 0}, {"Moss Crew", "Titans", "1", "2", 1},
                               {"Lagoon", "Kestrel", "2", "1", 0}, {"Ember", "Northside", "0", "2", 1},
                               {"Phoenix", "Titans", "2", "1", 0}, {"Lagoon", "Northside", "1", "2", 1},
                               {"Phoenix", "Northside", "", "", 2}};
        constexpr double top = 266, row = 82, gap = 38, w = 500, h = row * 2;
        const double lefts[3] = {96, 710, 1324};
        const double middles[7] = {top + h * 0.5, top + h * 1.5 + gap, top + h * 2.5 + gap * 2, top + h * 3.5 + gap * 3,
                                   top + h + gap * 0.5, top + h * 3 + gap * 2.5, top + h * 2 + gap * 1.5};
        for (int p = 0; p < 3; ++p) {
            auto name = b.text(numbered("Phase", p), phase[p], lefts[p], middles[p == 0 ? 0 : (p == 1 ? 4 : 6)] - row - 32, w, 50, kFace, kStrong, 38, kDust);
            b.rise(name, 0.4 + p * 0.3, 0.15, 0.4);
        }
        for (int g = 0; g < 7; ++g) {
            const int p = g < 4 ? 0 : (g < 6 ? 1 : 2);
            const double left = lefts[p], y = middles[g] - row, delay = 0.45 + p * 0.35 + (g % 4) * 0.06;
            /* The line from this match to the next one. */
            if (g < 6) {
                const int next = g < 4 ? 4 + g / 2 : 6;
                const double mid = left + w + 57, to = middles[next] + (g % 2 ? row * 0.5 : -row * 0.5);
                const double from = middles[g];
                auto out = b.box(numbered("Line Out", g), left + w, from - 2, 57, 4, kStone);
                b.wipe(out, delay + 0.25, 0.1, Dir::Left, 0.15);
                auto turn = b.box(numbered("Line Turn", g), mid - 2, std::min(from, to) - 2, 4, std::abs(to - from) + 4, kStone);
                b.wipe(turn, delay + 0.35, 0.1, to < from ? Dir::Up : Dir::Down, 0.15);
                auto in = b.box(numbered("Line In", g), mid, to - 2, 57, 4, kStone);
                b.wipe(in, delay + 0.45, 0.1, Dir::Left, 0.15);
            }
            const Game &game = games[g];
            for (int s = 0; s < 2; ++s) {
                const bool won = game.winner == s, open = game.winner == 2;
                const std::string n = "Match " + std::to_string(g + 1) + (s ? " Second" : " First");
                auto plate = b.box(n + " Plate", left, y + s * row, w, row - 4, open ? kYellow : (won ? kStone : kCoal));
                b.wipe(plate, delay, 0.1, Dir::Left, 0.35);
                const uint32_t ink = open ? kInk0 : (won ? kChalk : 0xFF858D96);
                auto team = b.text(n, s ? game.b : game.a, left + 24, y + s * row + 40, w - 120, 64, kFace, kStrong, 50, ink);
                b.rise(team, delay + 0.15, 0.15, 0.35);
                if (!open)
                    fact(b, n + " Score", s ? game.sb : game.sa, left + w - 44, y + s * row + 40, 70, 68, kFace, kTight, 60,
                         won ? kYellow : 0xFF858D96, Center, delay + 0.2);
            }
        }
        auto when = b.text("Final Time", "Sunday at 20:00", lefts[2], middles[6] + row + 40, w, 60, kFace, kStrong, 46, kYellow);
        b.rise(when, 1.5, 0.15, 0.4);
        break;
    }
    }
}

/* Columns of blocks drop, yellow first and ink behind it. */
void stinger(Builder &b, const std::string &main)
{
    constexpr int count = 10;
    const double w = 1920.0 / count;
    const int order[count] = {3, 6, 1, 8, 4, 0, 7, 2, 9, 5};
    for (int wave = 0; wave < 2; ++wave)
        for (int i = 0; i < count; ++i) {
            const double x = w * (i + 0.5), lag = order[i] * 0.018 + wave * 0.12;
            auto column = b.rect(numbered(wave ? "Ink Column" : "Yellow Column", i), x, -600, w + 2, 1140,
                                 wave ? (i % 2 ? kCoal : kInk0) : kYellow);
            keys(column->position, {{0.02 + lag, x, -600}, {0.36 + lag, x, 540}, {0.92 + lag * 0.6, x, 540},
                                    {1.28 + lag * 0.8, x, 1700}});
        }
    auto title = b.text("Channel Name", main, 960, 552, 1800, 420, kFace, kTight, 370, kYellow, Center, -6.0);
    mark(title, 0.62);
}
} // namespace gaming

/* ── Retro ───────────────────────────────────────────────────────── */
namespace retro {
constexpr const char *kFace = "Arial Black";
constexpr const char *kText = "Arial";
constexpr uint32_t kBrown = 0xFF35190F, kBark = 0xFF52291A, kCream0 = 0xFFF7E6C4, kMustard = 0xFFEDAE2F,
                   kOrange = 0xFFE4702A, kRust = 0xFFB53A22, kTealBlue = 0xFF2C8C85, kSand = 0xFFD9B98A;
constexpr uint32_t kStripes[4] = {kMustard, kOrange, kRust, kTealBlue};

/* A quarter of a ring. `corner` tells where the centre lies in the bend's
 * box: 0 top left, 1 top right, 2 bottom right, 3 bottom left. */
Item bend(Builder &b, const std::string &name, double cx, double cy, double outer, double inner, int corner, uint32_t color)
{
    const double x = cx + (corner == 0 || corner == 3 ? 0.5 : -0.5) * outer;
    const double y = cy + (corner == 0 || corner == 1 ? 0.5 : -0.5) * outer;
    auto layer = b.rect(name, x, y, outer, outer, color);
    layer->type = LayerType::Shape;
    layer->shape_type = ShapeType::Path;
    layer->path_closed = true;
    constexpr double k = 0.5522847498;
    const double r = inner / outer;
    const auto point = [](double px, double py) {
        BezierPathPoint p;
        p.x = p.in_x = p.out_x = px;
        p.y = p.in_y = p.out_y = py;
        return p;
    };
    auto a = point(1, 0), c = point(0, 1), d = point(0, r), e = point(r, 0);
    a.out_y = k, a.has_out = true;
    c.in_x = k, c.has_in = true;
    d.out_x = k * r, d.has_out = true;
    e.in_y = k * r, e.has_in = true;
    layer->path_points = {a, c, d, e};
    layer->rotation.static_value = corner * 90.0;
    return layer;
}

/* The stripes take each other's colour while the screen is up. */
void flow(const Item &layer, int index, const Title &t)
{
    const double start = t.loop_start - layer->in_time, step = (t.loop_end - t.loop_start) / 4.0;
    AnimatedProperty *channels[3] = {&layer->fill_color_r, &layer->fill_color_g, &layer->fill_color_b};
    for (int c = 0; c < 3; ++c) {
        const auto value = [&](int turn) { return double((kStripes[(index + 4 - turn % 4) % 4] >> (16 - c * 8)) & 0xFF); };
        keys(*channels[c], {{0.0, value(0)}, {start, value(0)}, {start + step, value(1)}, {start + 2 * step, value(2)},
                            {start + 3 * step, value(3)}, {start + 4 * step, value(0)}});
    }
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        /* The stripes run under the name, then turn out of the picture. */
        auto plate = b.box("Name Plate", 0, 790, 1000, 166, kBrown);
        b.wipe(plate, 0.1, 0.05, Dir::Left, 0.5);
        for (int i = 0; i < 4; ++i) {
            auto line = b.box(numbered("Stripe", i), 0, 956 + i * 18, 1001, 18, kStripes[i]);
            b.wipe(line, i * 0.05, 0.0, Dir::Left, 0.4);
            auto turn = bend(b, numbered("Stripe Bend", i), 1000, 1080, 124 - i * 18, 106 - i * 18, 3, kStripes[i]);
            b.wipe(turn, 0.38 + i * 0.05, 0.0, Dir::Left, 0.2);
        }
        auto name = b.text("Name", main, 92, 848, 880, 98, kFace, "Regular", 72, kCream0, Left, -4.0);
        b.rise(name, 0.35, 0.15);
        auto role = b.text("Role", "your host tonight", 96, 916, 880, 50, kText, "Bold", 38, kMustard);
        b.rise(role, 0.45, 0.1);
        break;
    }
    case 2: {
        loop_between(t, 11.0, 2.5, 9.0);
        background(b, kBrown, kBrown);
        for (int i = 0; i < 4; ++i) {
            auto line = b.box(numbered("Stripe", i), 0, 760 + i * 70, 1001, 70, kStripes[i]);
            b.wipe(line, 0.1 + i * 0.08, 0.0, Dir::Left, 0.6);
            /* The bend climbs out of the top of the frame. */
            auto turn = bend(b, numbered("Stripe Bend", i), 1000, 280, 480 + (i + 1) * 70, 480 + i * 70, 0, kStripes[i]);
            b.wipe(turn, 0.68 + i * 0.08, 0.0, Dir::Left, 0.5);
            auto up = b.box(numbered("Stripe Exit", i), 1000 + 480 + i * 70, -4, 70, 285, kStripes[i]);
            b.wipe(up, 1.1 + i * 0.08, 0.0, Dir::Up, 0.3);
            for (const Item &layer : {line, turn, up})
                flow(layer, i, t);
        }
        auto title = b.text("Title", main, 84, 390, 1400, 640, kFace, "Regular", 214, kCream0, Left, -14.0);
        Builder::wrap(*title, -98);
        /* Set too tight for a line to come up behind its own baseline. */
        b.wipe(title, 0.7, 0.25, Dir::Left, 0.8);
        break;
    }
    case 3: {
        loop_between(t, 12.0, 2.0, 10.0);
        auto plate = b.box("Song Plate", 0, 780, 1240, 212, kBrown);
        b.wipe(plate, 0.0, 0.05, Dir::Left, 0.5);
        for (int i = 0; i < 4; ++i) {
            auto line = b.box(numbered("Stripe", i), 1240 + i * 18, 780, 18, 212, kStripes[i]);
            b.wipe(line, 0.4 + i * 0.05, 0.02, Dir::Down, 0.3);
        }
        auto shell = b.box("Cassette", 96, 752, 380, 240, kCream0, 16);
        b.slide(shell, Dir::Down, 0.2, 0.05, 400, 0.6);
        auto card = b.box("Cassette Label", 118, 774, 336, 156, kOrange, 6);
        b.slide(card, Dir::Down, 0.2, 0.05, 400, 0.6);
        auto card_line = b.box("Cassette Label Stripe", 118, 800, 336, 22, kMustard);
        b.slide(card_line, Dir::Down, 0.2, 0.05, 400, 0.6);
        auto hole = b.box("Cassette Window", 158, 838, 256, 74, kBrown, 37);
        b.slide(hole, Dir::Down, 0.2, 0.05, 400, 0.6);
        auto foot_shape = poly(b, "Cassette Foot", 286, 971, 250, 42, {{0.08, 0}, {0.92, 0}, {1, 1}, {0, 1}}, kSand);
        b.slide(foot_shape, Dir::Down, 0.2, 0.05, 400, 0.6);
        for (int i = 0; i < 2; ++i) {
            const double x = i ? 377 : 195;
            auto reel = star(b, numbered("Reel", i), x, 875, 62, kCream0, 6, 0.32);
            b.slide(reel, Dir::Down, 0.2, 0.05, 400, 0.6);
            keys(reel->rotation, {{0.0, 0.0}, {t.loop_start - 0.2, 0.0}, {t.loop_end - 0.2, 720.0}}, EasingType::Linear);
        }
        auto song = b.text("Song", main, 520, 852, 690, 110, kFace, "Regular", 76, kCream0, Left, -4.0);
        b.rise(song, 0.45, 0.15);
        auto artist = b.text("Artist", "the paper lanterns, 1978", 524, 934, 690, 56, kText, "Bold", 42, kMustard);
        b.rise(artist, 0.55, 0.1);
        break;
    }
    case 4: {
        hold_at(t, 12.0, 4.0);
        background(b, kBrown, kBrown);
        /* From the right edge, along the heading, then down the margin. */
        for (int i = 0; i < 4; ++i) {
            auto line = b.box(numbered("Stripe", i), 340, 206 + i * 26, 1580, 26, kStripes[i]);
            b.wipe(line, 0.1 + i * 0.06, 0.0, Dir::Right, 0.6);
            auto turn = bend(b, numbered("Stripe Bend", i), 341, 450, 244 - i * 26, 218 - i * 26, 2, kStripes[i]);
            b.wipe(turn, 0.68 + i * 0.06, 0.0, Dir::Right, 0.3);
            auto down = b.box(numbered("Stripe Down", i), 97 + i * 26, 449, 26, 635, kStripes[i]);
            b.wipe(down, 0.95 + i * 0.06, 0.0, Dir::Down, 0.4);
        }
        auto heading = b.text("Heading", main, 84, 102, 1740, 180, kFace, "Regular", 124, kCream0, Left, -8.0);
        b.rise(heading, 0.4, 0.2, 0.6);
        const char *times[5] = {"19:00", "19:30", "20:15", "21:45", "23:10"};
        const char *shows[5] = {"cartoon half hour", "the gardener’s week", "variety with danae", "film: the last tram", "news and weather"};
        for (int i = 0; i < 5; ++i) {
            const double y = 420 + i * 136, delay = 0.6 + i * 0.08;
            const bool now = i == 2;
            if (now) {
                auto block = b.box("Now Block", 260, y - 62, 1660, 124, kMustard);
                b.wipe(block, 0.9, 0.1, Dir::Left, 0.5);
            }
            fact(b, numbered("Time", i), times[i], 300, y, 260, 90, kFace, "Regular", 62, now ? kBrown : kOrange, Left, delay);
            auto show = b.text(numbered("Programme", i), shows[i], 580, y, 1240, 100, kFace, "Regular", 72, now ? kBrown : kCream0, Left, -4.0);
            b.rise(show, delay + 0.05, 0.15);
        }
        break;
    }
    case 5: {
        loop_between(t, 10.0, 1.5, 9.0);
        const uint32_t bars[7] = {kCream0, kMustard, kTealBlue, 0xFF7F9A3B, kOrange, kRust, 0xFF2D4F7C};
        const double w = 1920.0 / 7.0;
        for (int i = 0; i < 7; ++i) {
            auto bar = b.box(numbered("Colour Bar", i), i * w, 0, w + 1, 640, bars[i]);
            b.fade(bar, i * 0.03, 0.0, 0.1);
            auto low = b.box(numbered("Reverse Bar", i), i * w, 640, w + 1, 72, i % 2 ? kBrown : bars[6 - i]);
            b.fade(low, i * 0.03, 0.0, 0.1);
        }
        auto base = b.box("Base", 0, 712, 1920, 368, kBrown);
        b.fade(base, 0.0, 0.0, 0.1);
        auto message = b.text("Message", main, 84, 890, 1380, 250, kFace, "Regular", 150, kCream0, Left, -9.0);
        b.fade(message, 0.3, 0.1, 0.2);
        auto time = clock(b, "Clock", 1824, 892, 340, 110, kFace, "Regular", 78, kMustard, Right);
        b.fade(time, 0.3, 0.1, 0.2);
        auto channel = b.text("Channel", "channel 5", 960, 320, 660, 170, kFace, "Regular", 96, kCream0, Center, -5.0);
        Builder::plate(*channel, kBrown, 0, 0);
        b.fade(channel, 0.3, 0.1, 0.2);
        break;
    }
    case 6: {
        hold_at(t, 10.0, 3.5);
        background(b, kBrown, kBrown);
        /* The stripes pass behind the two sets. */
        for (int i = 0; i < 4; ++i) {
            auto line = b.box(numbered("Stripe", i), 0, 330 + i * 44, 1920, 44, kStripes[i]);
            b.wipe(line, 0.05 + i * 0.06, 0.0, i % 2 ? Dir::Right : Dir::Left, 0.6);
        }
        const char *names[2] = {"danae ralli", "spyros kall"};
        for (int i = 0; i < 2; ++i) {
            const double left = i ? 1000 : 96;
            auto set = b.box(numbered("Set", i), left, 72, 824, 640, kBark, 72);
            b.wipe(set, 0.15 + i * 0.12, 0.1, i ? Dir::Right : Dir::Left, 0.5);
            const std::string window_name = i ? "Window 2 (Right)" : "Window 1 (Left)";
            feed(b, window_name, left + 32, 104, 760, 576, 0.2 + i * 0.12, i ? Dir::Right : Dir::Left, kSand);
            for (std::size_t n = b.title.layers.size() - 2; n < b.title.layers.size(); ++n) {
                auto &screen = *b.title.layers[n];
                screen.corner_radius = screen.corner_radius_tl = screen.corner_radius_tr = screen.corner_radius_br =
                    screen.corner_radius_bl = 48.0f;
            }
            auto who = b.text(i ? "Right Name" : "Left Name", names[i], left + 4, 768, 820, 80, kFace, "Regular", 56, kMustard, Left, -3.0);
            b.rise(who, 0.5 + i * 0.1, 0.2);
        }
        auto subject = b.text("Topic", main, 84, 934, 1744, 200, kFace, "Regular", 146, kCream0, Left, -9.0);
        b.rise(subject, 0.6, 0.2, 0.6);
        break;
    }
    case 7: {
        hold_at(t, 6.0, 2.0);
        /* A small rainbow of the four stripes, then the channel's name. */
        auto plate = b.box("Mark Plate", 1700, 72, 124, 84, kBrown);
        b.wipe(plate, 0.0, 0.0, Dir::Right, 0.3);
        for (int i = 0; i < 4; ++i)
            for (int side = 0; side < 2; ++side) {
                auto arc = bend(b, numbered(side ? "Right Arc" : "Left Arc", i), 1762, 140, 48 - i * 11, 37 - i * 11 + (i == 3 ? -4 : 0), side ? 3 : 2, kStripes[i]);
                b.fade(arc, 0.2 + i * 0.05, 0.1, 0.2);
            }
        auto name = b.hug("Channel", main, 1674, 114, 84, kFace, "Regular", 44, kCream0, Right, -2.0, 700);
        Builder::plate(*name, kBrown, 26, 0);
        b.wipe(name, 0.2, 0.08, Dir::Right, 0.4);
        break;
    }
    }
}

/* Round-headed stripes run across, one after the other. */
void stinger(Builder &b, const std::string &main)
{
    const uint32_t colors[5] = {kMustard, kOrange, kRust, kTealBlue, kBark};
    for (int i = 0; i < 5; ++i) {
        const double y = 108 + i * 216;
        auto stripe = b.rect(numbered("Stripe", i), 0, y, 2400, 218, colors[i], 109);
        across(stripe, -1240, 960, 3160, y, i * 0.03);
    }
    auto title = b.text("Channel Name", main, 960, 530, 1780, 300, kFace, "Regular", 226, kCream0, Center, -16.0);
    mark(title, 0.68);
}
} // namespace retro

} // namespace

void build_play(Builder &b, int id, const std::string &main)
{
    const bool game = id < 3000;
    if (id % 100 >= 90) {
        stinger_document(b.title);
        (game ? gaming::stinger : retro::stinger)(b, main);
    } else {
        (game ? gaming::build : retro::build)(b, id % 100, main);
    }
}

} // namespace fxm::templates::kit
