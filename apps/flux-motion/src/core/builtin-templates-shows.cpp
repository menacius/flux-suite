#include "builtin-templates-kit.h"

/* Eight collections after kinds of television programmes, news and current
 * affairs first: Evening News, Morning Show, Debate Night, Investigation,
 * Sports Studio, Quiz Show, Talent Show and Cooking Show. Six graphics and a
 * stinger each. The names, people and figures are examples. */
namespace fxm::templates::kit {

namespace {

/* ── Evening News ────────────────────────────────────────────────── */
namespace news {
constexpr const char *kHead = "Franklin Gothic Medium";
constexpr const char *kText = "Segoe UI";
constexpr uint32_t kDeep = 0xFF061226, kBlue = 0xFF0E3A7D, kSky = 0xFF2C7BE0, kCrimson = 0xFFC8102E,
                   kBright = 0xFFFFFFFF, kMuted = 0xFFA9C3EA, kText0 = 0xFF0A1B36, kIdle = 0xFF274C86;

/* The world drawn in lines, leaning as it does on its axis. */
void globe(Builder &b, double x, double y, double r, double width, uint32_t color, double delay)
{
    constexpr double tilt = 20.0, turn = tilt * 3.14159265358979 / 180.0;
    int index = 0;
    const auto line = [&](double px, double py, double w, double h) {
        auto layer = ring(b, numbered("Globe Line", index), px, py, w, h, width, color);
        layer->rotation.static_value = tilt;
        b.fade(layer, delay + index * 0.05, 0.05, 0.6);
        ++index;
    };
    line(x, y, 2 * r, 2 * r);
    for (const double part : {0.36, 0.76})
        line(x, y, 2 * r * part, 2 * r);
    for (const double latitude : {-52.0, -27.0, 0.0, 27.0, 52.0}) {
        const double angle = latitude * 3.14159265358979 / 180.0, d = r * std::sin(angle) * 0.97;
        const double w = 2 * r * std::cos(angle);
        line(x + d * std::sin(turn), y - d * std::cos(turn), w, w * 0.2);
    }
}

void backdrop(Builder &b)
{
    background(b, 0xFF0D3270, kDeep);
    globe(b, 1500, 600, 760, 3, 0x3D6FA8F0, 0.1);
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto block = b.box("Crimson Block", 96, 816, 104, 104, kCrimson);
        b.wipe(block, 0.0, 0.0, Dir::Up, 0.35);
        globe(b, 148, 868, 34, 3, kBright, 0.15);
        auto name = b.hug("Name", main, 232, 868, 104, kHead, "Regular", 68, kText0);
        Builder::plate(*name, kBright, 32, 0);
        b.wipe(name, 0.12, 0.1, Dir::Left, 0.45);
        auto role = b.hug("Role", "Diplomatic correspondent", 128, 954, 68, kText, "Semibold", 38, kWhite);
        Builder::plate(*role, kBlue, 32, 0);
        b.wipe(role, 0.26, 0.05, Dir::Left, 0.45);
        break;
    }
    case 2: {
        hold_at(t, 14.0, 4.0);
        auto bar = grad(b.box("Headline Bar", 0, 820, 1920, 144, kBlue), 0xFF0A2A5E, 0xFF1650A8);
        b.wipe(bar, 0.0, 0.05, Dir::Left, 0.5);
        auto tag = b.box("Tag Plate", 96, 756, 268, 64, kCrimson);
        b.wipe(tag, 0.3, 0.05, Dir::Down, 0.35);
        auto kind = b.text("Tag", "Top story", 230, 788, 240, 56, kHead, "Regular", 42, kWhite, Center);
        b.rise(kind, 0.45, 0.15, 0.35);
        auto headline = b.text("Headline", main, 96, 892, 1728, 116, kHead, "Regular", 78, kWhite);
        b.rise(headline, 0.35, 0.2, 0.5);
        auto strip = b.box("Ticker Strip", 0, 964, 1920, 72, kBright);
        b.wipe(strip, 0.18, 0.0, Dir::Left, 0.5);
        auto ticker = b.text("Ticker", "Parliament votes on the new budget on Thursday          Ferries return to normal service          Rain in the west, sunshine in the islands",
                             250, 1000, 1670, 68, kText, "Semibold", 38, kText0);
        ticker->type = LayerType::Ticker;
        ticker->ticker_speed = 130.0;
        b.fade(ticker, 0.5, 0.1, 0.4);
        auto box = b.box("Clock Box", 0, 964, 250, 72, kText0);
        b.wipe(box, 0.25, 0.0, Dir::Left, 0.4);
        auto time = clock(b, "Clock", 96, 1000, 150, 66, kHead, "Regular", 46, kWhite, Left);
        b.fade(time, 0.45, 0.1, 0.3);
        break;
    }
    case 3: {
        hold_at(t, 10.0, 3.5);
        backdrop(b);
        feed(b, "Window 1 (Studio)", 40, 60, 908, 681, 0.15, Dir::Left, kIdle);
        feed(b, "Window 2 (Reporter)", 972, 60, 908, 681, 0.25, Dir::Right, kIdle);
        const char *places[2] = {"Athens, studio", "Brussels"};
        for (int i = 0; i < 2; ++i) {
            const double left = 40 + i * 932;
            auto bar = b.box(numbered("Place Bar", i), left, 741, 908, 72, kBright);
            b.wipe(bar, 0.5 + i * 0.1, 0.1, Dir::Left, 0.45);
            auto place = b.text(numbered("Place", i), places[i], left + 24, 777, 680, 60, kHead, "Regular", 44, kText0);
            b.rise(place, 0.7 + i * 0.1, 0.15, 0.4);
        }
        auto live = b.box("Live Plate", 1750, 741, 130, 72, kCrimson);
        b.wipe(live, 0.75, 0.1, Dir::Right, 0.3);
        auto word = label(b.text("Live Label", "Live", 1815, 777, 120, 60, kHead, "Regular", 44, kWhite, Center));
        b.rise(word, 0.9, 0.15, 0.35);
        auto bar = grad(b.box("Headline Bar", 0, 853, 1920, 227, kCrimson), 0xFFD5122F, 0xFFA00D25);
        b.wipe(bar, 0.4, 0.05, Dir::Left, 0.55);
        auto headline = b.text("Headline", main, 36, 966, 1844, 150, kHead, "Regular", 112, kWhite, Left, -1.0);
        b.rise(headline, 0.65, 0.2, 0.55);
        break;
    }
    case 4: {
        hold_at(t, 12.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 90, 140, 1300, 170, kHead, "Regular", 140, kWhite, Left, -2.0);
        b.rise(heading, 0.2, 0.2, 0.6);
        const char *stories[4] = {"New budget goes to parliament", "Island ferries back in service",
                                  "Schools open two weeks early", "National team flies out tonight"};
        const char *kinds[4] = {"Politics", "Transport", "Education", "Sport"};
        auto lead_row = grad(b.box("Lead Row", 0, 256, 1920, 214, kCrimson), 0xFFD5122F, 0xFFA00D25);
        b.wipe(lead_row, 0.3, 0.1, Dir::Left, 0.6);
        for (int i = 0; i < 4; ++i) {
            const double y = i ? 384 + i * 180 : 363, delay = 0.45 + i * 0.1;
            auto kind = b.text(numbered("Section", i), kinds[i], 96, y, 300, 66, kText, "Semibold", 42, i ? kMuted : kWhite);
            b.rise(kind, delay, 0.15);
            auto story = b.text(numbered("Story", i), stories[i], 400, y, 1424, 130, kHead, "Regular", i ? 74 : 96, kWhite, Left, -0.5);
            b.rise(story, delay + 0.06, 0.15);
            if (i > 1) {
                auto rule = b.box(numbered("Rule", i - 2), 96, y - 91, 1728, 2, 0xFF2D5CA6);
                b.wipe(rule, delay, 0.1, Dir::Left, 0.6);
            }
        }
        break;
    }
    case 5: {
        hold_at(t, 9.0, 3.0);
        feed(b, "Window 1 (Topic Picture)", 1152, 132, 672, 378, 0.0, Dir::Right, kIdle);
        auto bar = b.box("Topic Bar", 1152, 510, 672, 116, kBright);
        b.wipe(bar, 0.25, 0.05, Dir::Right, 0.45);
        auto end = b.box("Crimson Block", 1152, 510, 20, 116, kCrimson);
        b.wipe(end, 0.5, 0.05, Dir::Up, 0.3);
        auto topic = b.text("Topic", main, 1200, 568, 604, 90, kHead, "Regular", 64, kText0);
        b.rise(topic, 0.45, 0.15, 0.45);
        break;
    }
    case 6: {
        hold_at(t, 6.0, 2.0);
        auto time_plate = b.box("Clock Plate", 1694, 72, 130, 68, kText0);
        b.wipe(time_plate, 0.0, 0.0, Dir::Right, 0.3);
        auto time = clock(b, "Clock", 1759, 106, 120, 60, kHead, "Regular", 42, kWhite);
        b.fade(time, 0.25, 0.05, 0.3);
        auto name = b.hug("Programme", main, 1670, 106, 68, kHead, "Regular", 42, kText0, Right, 0.0, 700);
        Builder::plate(*name, kBright, 24, 0);
        b.wipe(name, 0.15, 0.05, Dir::Right, 0.4);
        break;
    }
    }
}

/* Slabs close from both sides, a crimson line runs along the middle. */
void stinger(Builder &b, const std::string &main)
{
    for (int i = 0; i < 6; ++i) {
        const bool left = i % 2 == 0;
        const double y = 90 + i * 180;
        auto slab = grad(b.rect(numbered("Slab", i), 0, y, 2100, 184, kBlue),
                         left ? 0xFF0B2C62 : 0xFF0A2450, left ? 0xFF0A2450 : 0xFF0F3C82);
        across(slab, left ? -1100 : 3020, 960, left ? 3020 : -1100, y, std::abs(i - 2.5) * 0.02);
    }
    auto band = b.rect("Crimson Band", 960, 540, 1928, 260, kCrimson);
    keys_scale_x(*band, {{0.0, 0.0}, {0.46, 0.0}, {0.72, 1.0}, {0.95, 1.0}, {1.15, 0.0}});
    auto title = b.text("Programme", main, 960, 540, 1760, 230, kHead, "Regular", 190, kWhite, Center, -3.0);
    mark(title);
}
} // namespace news

/* ── Morning Show ────────────────────────────────────────────────── */
namespace morning {
constexpr const char *kHead = "Candara";
constexpr const char *kDigits = "Trebuchet MS"; /* Candara's figures are old-style */
constexpr uint32_t kSun = 0xFFFFC22E, kPeach = 0xFFF2703F, kAqua = 0xFF0F8494, kDeep = 0xFF0C4652,
                   kMilk = 0xFFFFFFFF, kInk0 = 0xFF1C363D, kLine = 0xFFD5E3E5, kIdle = 0xFF6FB3BC;

/* The sun stands on the lower edge and warms the picture in rings. */
void backdrop(Builder &b)
{
    background(b, 0xFFFFC83D, 0xFFFFC83D);
    const double sizes[3] = {2500, 1800, 1100};
    const uint32_t colors[3] = {0xFFFFD25C, 0xFFFFDD80, 0xFFFFEBB0};
    for (int i = 0; i < 3; ++i) {
        auto disc = b.ellipse(numbered("Sun Ring", i), 1500, 1080, sizes[i], colors[i]);
        b.slide(disc, Dir::Down, 0.05 + (2 - i) * 0.08, 0.0, 700, 0.9);
    }
}

/* The sky in shapes: sun, cloud and rain. */
void sky(Builder &b, const std::string &n, int kind, double x, double y, double delay)
{
    auto sun = b.ellipse("Sun " + n, x + (kind ? 40 : 0), y - (kind ? 26 : 0), kind ? 100 : 150, kSun);
    b.fade(sun, delay, 0.15, 0.4);
    if (!kind)
        return;
    const uint32_t shade = kind == 1 ? 0xFFBFD5DA : 0xFF7FA6B1;
    auto puff = b.ellipse("Cloud Puff " + n, x - 22, y + 2, 104, shade);
    b.fade(puff, delay + 0.05, 0.15, 0.4);
    auto cloud = b.rect("Cloud " + n, x - 4, y + 30, 200, 68, shade, 34);
    b.fade(cloud, delay + 0.05, 0.15, 0.4);
    for (int d = 0; kind == 2 && d < 3; ++d) {
        auto drop = b.rect("Drop " + n + "." + std::to_string(d + 1), x - 54 + d * 50, y + 92, 9, 36, kAqua, 4.5);
        drop->rotation.static_value = 14.0;
        b.fade(drop, delay + 0.12 + d * 0.05, 0.15, 0.3);
    }
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto plate = b.box("Name Plate", 96, 816, 940, 172, kMilk, 22);
        b.slide(plate, Dir::Left, 0.0, 0.0, 1040, 0.55);
        auto sun = b.ellipse("Sun", 182, 902, 104, kSun);
        b.pop(sun, 0.35, 0.1, 0.4);
        auto name = b.text("Name", main, 268, 874, 730, 86, kHead, "Bold", 70, kInk0);
        b.rise(name, 0.35, 0.2);
        auto role = b.text("Role", "Nutritionist", 270, 940, 730, 52, kHead, "Bold", 40, kAqua);
        b.rise(role, 0.45, 0.15);
        break;
    }
    case 2: {
        hold_at(t, 9.0, 3.0);
        auto bar = b.box("Topic Card", 96, 838, 1728, 150, kMilk, 22);
        b.slide(bar, Dir::Down, 0.0, 0.0, 260, 0.55);
        auto plate = b.box("Section Plate", 112, 854, 356, 118, kAqua, 12);
        b.wipe(plate, 0.35, 0.1, Dir::Left, 0.4);
        auto section = b.text("Section", "Good to know", 290, 914, 320, 64, kHead, "Bold", 48, kWhite, Center);
        b.rise(section, 0.5, 0.15, 0.4);
        auto topic = b.text("Topic", main, 508, 914, 1276, 100, kHead, "Bold", 74, kInk0);
        b.rise(topic, 0.4, 0.15);
        break;
    }
    case 3: {
        hold_at(t, 12.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 92, 158, 1600, 160, kHead, "Bold", 134, kDeep, Left, -2.0);
        b.rise(heading, 0.25, 0.2, 0.6);
        auto card = b.box("Weather Card", 96, 286, 1728, 698, kMilk, 28);
        b.slide(card, Dir::Down, 0.2, 0.05, 820, 0.7);
        const char *cities[4] = {"Athens", "Thessaloniki", "Patras", "Heraklion"};
        const char *skies[4] = {"Sunny", "Light cloud", "Showers", "Sunny, breeze"};
        const char *highs[4] = {"24°", "19°", "18°", "23°"};
        const char *lows[4] = {"15°", "11°", "12°", "17°"};
        const int kinds[4] = {0, 1, 2, 0};
        for (int i = 0; i < 4; ++i) {
            const double left = 96 + i * 432, delay = 0.6 + i * 0.09;
            const std::string n = std::to_string(i + 1);
            if (i) {
                auto rule = b.box("Divider " + std::to_string(i), left - 1, 334, 2, 602, kLine);
                b.wipe(rule, delay, 0.15, Dir::Up, 0.4);
            }
            const double x = left + 48;
            fact(b, "City " + n, cities[i], x, 372, 350, 74, kHead, "Bold", 56, kInk0, Left, delay);
            sky(b, n, kinds[i], x + 96, 526, delay + 0.1);
            fact(b, "High " + n, highs[i], x - 4, 744, 250, 170, kDigits, "Bold", 140, kInk0, Left, delay + 0.15);
            fact(b, "Low " + n, lows[i], left + 402, 768, 130, 84, kDigits, "Regular", 64, 0xFF6C868D, Right, delay + 0.2);
            fact(b, "Sky " + n, skies[i], x, 892, 350, 60, kHead, "Regular", 44, kInk0, Left, delay + 0.2);
        }
        break;
    }
    case 4: {
        hold_at(t, 11.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 92, 158, 1600, 160, kHead, "Bold", 134, kDeep, Left, -2.0);
        b.rise(heading, 0.25, 0.2, 0.6);
        auto card = b.box("Programme Card", 96, 286, 1728, 698, kMilk, 28);
        b.slide(card, Dir::Down, 0.2, 0.05, 820, 0.7);
        const char *times[3] = {"08:30", "09:15", "10:00"};
        const char *items[3] = {"What changes on your electricity bill", "Ten minutes of exercise at home",
                                "A spring pie with chef Anna Melissa"};
        for (int i = 0; i < 3; ++i) {
            const double y = 402 + i * 233, delay = 0.6 + i * 0.1;
            auto time = b.text(numbered("Time", i), times[i], 144, y, 260, 100, kDigits, "Bold", 76, kPeach);
            b.rise(time, delay, 0.15);
            auto what = b.text(numbered("Item", i), items[i], 430, y, 1346, 100, kHead, "Bold", 74, kInk0, Left, -0.5);
            b.rise(what, delay + 0.06, 0.15);
            if (i < 2) {
                auto rule = b.box(numbered("Rule", i), 144, y + 116, 1632, 2, kLine);
                b.wipe(rule, delay, 0.15, Dir::Left, 0.6);
            }
        }
        break;
    }
    case 5: {
        hold_at(t, 6.0, 2.0);
        auto plate = b.box("Plate", 1326, 72, 498, 84, kMilk, 16);
        b.slide(plate, Dir::Right, 0.0, 0.0, 620, 0.5);
        auto time = clock(b, "Clock", 1354, 114, 150, 70, kDigits, "Bold", 50, kInk0, Left);
        b.fade(time, 0.35, 0.1, 0.3);
        auto place = b.text("City and Temperature", main, 1796, 114, 280, 64, kDigits, "Bold", 38, kAqua, Right);
        b.fade(place, 0.42, 0.1, 0.3);
        break;
    }
    case 6: {
        hold_at(t, 10.0, 3.5);
        backdrop(b);
        feed(b, "Window 1 (Studio)", 40, 60, 1200, 675, 0.2, Dir::Left, kIdle);
        feed(b, "Window 2 (Guest)", 1256, 60, 624, 499, 0.3, Dir::Right, kAqua);
        auto guest = b.text("Guest", "Dr. Eleni Marinou", 1256, 614, 624, 72, kHead, "Bold", 56, kDeep);
        b.rise(guest, 0.6, 0.15);
        auto from = b.text("Guest Detail", "On the line from Patras", 1257, 676, 624, 56, kHead, "Regular", 42, kDeep);
        b.rise(from, 0.68, 0.15);
        auto bar = b.box("Topic Band", 0, 795, 1920, 285, kMilk);
        b.wipe(bar, 0.35, 0.05, Dir::Left, 0.6);
        auto topic = b.text("Topic", main, 36, 938, 1844, 170, kHead, "Bold", 128, kDeep, Left, -2.0);
        b.rise(topic, 0.65, 0.15, 0.6);
        break;
    }
    }
}

/* The sun comes up in rings, fills the frame and sets on the show's name. */
void stinger(Builder &b, const std::string &main)
{
    const uint32_t colors[4] = {0xFFFFC22E, 0xFFFFD25C, 0xFFFFDD80, 0xFFFFEBB0};
    for (int i = 0; i < 4; ++i) {
        auto disc = b.ellipse(numbered("Sun Ring", i), 960, 1700, 2700 - i * 420, colors[i]);
        const double lag = i * 0.055, back = (3 - i) * 0.05;
        keys(disc->position, {{0.02 + lag, 960, 1500}, {0.55 + lag, 960, 540}, {0.95, 960, 540}, {1.45 + back, 960, -500}});
        keys_scale(*disc, {{0.02 + lag, 0.0}, {0.55 + lag, 1.0}, {0.95, 1.0}, {1.45 + back, 0.0}});
    }
    auto title = b.text("Show Name", main, 960, 540, 1760, 260, kHead, "Bold", 220, kDeep, Center, -4.0);
    mark(title, 0.62);
}
} // namespace morning

/* ── Debate Night ────────────────────────────────────────────────── */
namespace debate {
constexpr const char *kFace = "Bahnschrift";
constexpr const char *kStrong = "Bold SemiCondensed";
constexpr const char *kPlain = "SemiCondensed";
constexpr const char *kTight = "Bold Condensed";
constexpr uint32_t kCoal = 0xFF14161D, kCoalSoft = 0xFF2C3140, kLeft = 0xFF2563C9, kRight = 0xFFC93636,
                   kSand = 0xFFF1ECE2, kStone = 0xFFB5BAC8;

/* Two sides with a slanted seam between them. */
void backdrop(Builder &b)
{
    background(b, kCoal, kCoal);
    auto left = grad(poly(b, "Left Side", 580, 540, 1160, 1088, {{0, 0}, {1, 0}, {0.8276, 1}, {0, 1}}, kLeft), 0xFF1D4FA3, 0xFF14346C, 90.0);
    b.slide(left, Dir::Left, 0.0, 0.0, 1200, 0.6);
    auto right = grad(poly(b, "Right Side", 1440, 540, 960, 1088, {{0.2083, 0}, {1, 0}, {1, 1}, {0, 1}}, kRight), 0xFFA32B2B, 0xFF6B1B1D, 90.0);
    b.slide(right, Dir::Right, 0.0, 0.0, 1200, 0.6);
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto plate = b.box("Name Plate", 96, 812, 960, 108, kCoal);
        b.wipe(plate, 0.1, 0.05, Dir::Left, 0.45);
        auto block = b.box("Party Colour", 96, 920, 960, 72, kLeft);
        b.wipe(block, 0.0, 0.0, Dir::Left, 0.45);
        auto name = b.text("Name", main, 130, 867, 892, 96, kFace, kStrong, 74, kWhite);
        b.rise(name, 0.3, 0.15);
        auto party = b.text("Party", "Civic Alliance", 131, 957, 892, 60, kFace, kStrong, 44, kWhite);
        b.rise(party, 0.38, 0.1);
        break;
    }
    case 2: {
        hold_at(t, 11.0, 3.5);
        auto card = b.box("Question Card", 0, 768, 1920, 252, 0xF714161D);
        b.wipe(card, 0.0, 0.0, Dir::Left, 0.55);
        auto left = b.box("Left Line", 0, 1020, 960, 16, kLeft);
        b.wipe(left, 0.25, 0.05, Dir::Left, 0.5);
        auto right = b.box("Right Line", 960, 1020, 960, 16, kRight);
        b.wipe(right, 0.25, 0.05, Dir::Right, 0.5);
        auto topic = b.text("Subject", "Housing", 96, 822, 1500, 60, kFace, kStrong, 44, kStone);
        b.rise(topic, 0.4, 0.15);
        auto question = b.text("Question", main, 94, 928, 1740, 150, kFace, kStrong, 72, kWhite);
        Builder::wrap(*question, -6);
        b.rise(question, 0.4, 0.15, 0.6);
        break;
    }
    case 3: {
        hold_at(t, 9.0, 3.0);
        const char *names[2] = {"A. Morfis", "D. Lambrou"};
        const char *times[2] = {"14:20", "13:55"};
        for (int i = 0; i < 2; ++i) {
            const double side = i ? 1.0 : -1.0;
            const std::string n = std::to_string(i + 1);
            auto plate = b.rect("Plate " + n, 960 + side * 607, 948, 514, 104, kCoal);
            b.wipe(plate, 0.15, 0.0, i ? Dir::Left : Dir::Right, 0.45);
            auto time_plate = b.rect("Time Plate " + n, 960 + side * 235, 948, 230, 104, i ? kRight : kLeft);
            b.wipe(time_plate, 0.05, 0.05, i ? Dir::Left : Dir::Right, 0.35);
            fact(b, "Time " + n, times[i], 960 + side * 235, 949, 210, 92, kFace, kStrong, 78, kWhite, Center, 0.35);
            fact(b, "Name " + n, i ? names[i] : main, 960 + side * 378, 949, 460, 80, kFace, kStrong, 58, kWhite, i ? Left : Right, 0.45);
        }
        auto middle = b.rect("Middle Plate", 960, 948, 240, 104, kSand);
        b.wipe(middle, 0.0, 0.1, Dir::Down, 0.35);
        auto word = b.text("Label", "Time used", 960, 949, 220, 60, kFace, kStrong, 44, kCoal, Center);
        b.rise(word, 0.25, 0.15, 0.35);
        break;
    }
    case 4: {
        hold_at(t, 12.0, 4.0);
        background(b, 0xFF1A1D26, 0xFF101218);
        auto heading = b.text("Heading", main, 92, 142, 1740, 130, kFace, kStrong, 108, kWhite, Left, -1.0);
        b.rise(heading, 0.2, 0.2, 0.6);
        auto detail = b.text("Method", "1,204 voters asked on 11 to 13 March 2027. Margin of error 2.8 points", 96, 236, 1728, 56, kFace, kPlain, 38, kStone);
        b.rise(detail, 0.3, 0.2);
        const char *options[4] = {"Civic Alliance", "National Reform", "Green Forum", "Undecided"};
        const char *shares[4] = {"34%", "31%", "14%", "21%"};
        const double widths[4] = {34, 31, 14, 21};
        const uint32_t colors[4] = {kLeft, kRight, 0xFF3C9A5F, 0xFF6C7284};
        for (int i = 0; i < 4; ++i) {
            const double top = 324 + i * 174, delay = 0.4 + i * 0.1;
            auto option = b.text(numbered("Option", i), options[i], 96, top + 70, 430, 76, kFace, kStrong, 54, kWhite);
            b.rise(option, delay, 0.15);
            auto track = b.box(numbered("Track", i), 540, top, 1000, 140, kCoalSoft);
            b.wipe(track, delay, 0.1, Dir::Left, 0.6);
            auto bar = b.box(numbered("Bar", i), 540, top, 1000 * widths[i] / 40.0, 140, colors[i]);
            b.wipe(bar, delay + 0.15, 0.1, Dir::Left, 0.9);
            fact(b, numbered("Share", i), shares[i], 1824, top + 72, 270, 140, kFace, kTight, 134, kWhite, Right, delay + 0.4);
        }
        break;
    }
    case 5: {
        hold_at(t, 10.0, 3.5);
        backdrop(b);
        feed(b, "Window 1 (Left Speaker)", 40, 60, 900, 675, 0.2, Dir::Left, 0xFF3F78D0);
        feed(b, "Window 2 (Right Speaker)", 980, 60, 900, 675, 0.2, Dir::Right, 0xFFCB5656);
        const char *names[2] = {"Alexis Morfis", "Danai Lambrou"};
        const char *parties[2] = {"Civic Alliance", "National Reform"};
        for (int i = 0; i < 2; ++i) {
            const double left = 40 + i * 940;
            auto bar = b.box(numbered("Name Bar", i), left, 735, 900, 88, kCoal);
            b.wipe(bar, 0.5, 0.1, i ? Dir::Right : Dir::Left, 0.45);
            auto name = b.text(numbered("Name", i), names[i], left + 26, 780, 480, 76, kFace, kStrong, 58, kWhite);
            b.rise(name, 0.65 + i * 0.06, 0.15);
            auto party = b.text(numbered("Party", i), parties[i], left + 874, 780, 350, 56, kFace, kPlain, 40, kStone, Right);
            b.rise(party, 0.72 + i * 0.06, 0.15);
        }
        auto bar = b.box("Subject Band", 0, 863, 1920, 217, kSand);
        b.wipe(bar, 0.4, 0.05, Dir::Left, 0.6);
        auto subject = b.text("Subject", main, 960, 973, 1840, 160, kFace, kStrong, 124, kCoal, Center, -1.0);
        b.rise(subject, 0.65, 0.2, 0.55);
        break;
    }
    case 6: {
        loop_between(t, 10.0, 2.0, 8.0);
        backdrop(b);
        auto title = b.text("Title", main, 960, 450, 1800, 380, kFace, kTight, 340, kWhite, Center, -6.0);
        b.rise(title, 0.4, 0.3, 0.8);
        auto detail = b.text("Details", "Two leaders, six subjects, ninety minutes", 960, 668, 1700, 80, kFace, kStrong, 62, kWhite, Center);
        b.rise(detail, 0.7, 0.25);
        auto band = b.box("Time Band", 0, 900, 1920, 180, kSand);
        b.wipe(band, 0.3, 0.1, Dir::Left, 0.6);
        auto time = b.text("Start Time", "Live at 21:00", 960, 992, 1500, 110, kFace, kStrong, 86, kCoal, Center);
        b.rise(time, 0.8, 0.25);
        break;
    }
    }
}

/* Two sides meet at a slanted seam, then part up and down. */
void stinger(Builder &b, const std::string &main)
{
    auto left = poly(b, "Left Side", 0, 540, 1500, 1120, {{0, 0}, {1, 0}, {0.8, 1}, {0, 1}}, kLeft);
    auto right = poly(b, "Right Side", 0, 540, 1500, 1120, {{0.2, 0}, {1, 0}, {1, 1}, {0, 1}}, kRight);
    grad(left, 0xFF143C82, kLeft);
    grad(right, kRight, 0xFF7E1C1C);
    /* Closed, the seam crosses the middle of the frame. */
    keys(left->position, {{0.03, -760, 540}, {0.52, 372, 540}, {0.94, 372, 540}, {1.46, 372, -640}}, EasingType::EaseInOut);
    keys(right->position, {{0.03, 2680, 540}, {0.52, 1548, 540}, {0.94, 1548, 540}, {1.46, 1548, 1720}}, EasingType::EaseInOut);
    auto title = b.text("Programme", main, 960, 546, 1800, 320, kFace, kTight, 280, kWhite, Center, -4.0);
    mark(title, 0.52);
}
} // namespace debate

/* ── Quiz Show ───────────────────────────────────────────────────── */
namespace quiz {
constexpr const char *kFace = "Trebuchet MS";
constexpr uint32_t kNight = 0xFF10083A, kRoyal = 0xFF2B1A8C, kEdge = 0xFF8E7BFF, kGold = 0xFFFFCB3D,
                   kGreen = 0xFF16A35C, kPale = 0xFFD8D0FF;

/* A board of lights: hexagons in the colour of the wall. */
void backdrop(Builder &b)
{
    background(b, 0xFF24157A, 0xFF0D0630);
    const double w = 400, step_x = w * 0.75, step_y = w * 0.8660254;
    for (int column = 0; column < 7; ++column)
        for (int row = 0; row < 4; ++row) {
            const double x = 60 + column * step_x, y = row * step_y + (column % 2 ? step_y * 0.5 : 0.0) + 20;
            auto cell = hexagon(b, "Cell " + std::to_string(column + 1) + "." + std::to_string(row + 1), x, y, w - 14, 0x1F8E7BFF);
            b.fade(cell, 0.05 + (column + row) * 0.03, 0.0, 0.5);
        }
}

/* A plaque on a wire from one edge of the frame to the other. */
void wire(Builder &b, const std::string &name, double from, double to, double y, uint32_t color, double delay)
{
    auto line = b.box(name, from, y - 2.5, to - from, 5, color);
    b.wipe(line, delay, 0.05, Dir::Left, 0.4);
}

void board(Builder &b, const std::string &name, double x, double y, double w, double h, uint32_t edge,
           uint32_t top, uint32_t bottom, double delay)
{
    auto rim = plaque(b, name + " Rim", x, y, w + 18, h + 12, edge);
    b.wipe(rim, delay, 0.1, Dir::Left, 0.5);
    auto body = grad(plaque(b, name + " Plate", x, y, w, h, bottom), top, bottom, 90.0);
    b.wipe(body, delay, 0.1, Dir::Left, 0.5);
}

void question(Builder &b, const std::string &main, bool solved)
{
    hold_at(b.title, 12.0, 3.5);
    wire(b, "Question Wire", 0, 1920, 690, kGold, 0.0);
    board(b, "Question", 960, 690, 1640, 180, kGold, kRoyal, kNight, 0.05);
    auto text = b.text("Question", main, 960, 688, 1440, 160, kFace, "Bold", 58, kWhite, Center);
    Builder::wrap(*text, -4);
    b.rise(text, 0.35, 0.15, 0.5);
    const char *letters[4] = {"A", "B", "C", "D"};
    const char *answers[4] = {"Olympus", "Smolikas", "Taygetus", "Psiloritis"};
    for (int row = 0; row < 2; ++row)
        wire(b, numbered("Answer Wire", row), 0, 1920, 852 + row * 124, kEdge, 0.35 + row * 0.1);
    for (int i = 0; i < 4; ++i) {
        const double x = i % 2 ? 1381 : 539, y = i < 2 ? 852 : 976, delay = 0.45 + i * 0.1;
        const bool right = solved && i == 1;
        board(b, numbered("Answer", i), x, y, 798, 100, right ? kWhite : kEdge, right ? 0xFF1FBF6E : 0xFF3A25B4, right ? 0xFF0C7D43 : 0xFF1C1064, delay);
        auto letter = label(b.text(numbered("Letter", i), letters[i], x - 308, y, 70, 76, kFace, "Bold", 54, right ? kWhite : kGold, Center));
        b.fade(letter, delay + 0.25, 0.15, 0.3);
        auto answer = b.text(std::string("Answer ") + letters[i], answers[i], x - 246, y, 580, 76, kFace, "Bold", 52, kWhite);
        b.rise(answer, delay + 0.2, 0.15, 0.4);
    }
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        wire(b, "Wire", 0, 1920, 902, kGold, 0.0);
        board(b, "Contestant", 660, 902, 1130, 156, kGold, kRoyal, kNight, 0.05);
        auto name = b.text("Name", main, 660, 878, 920, 86, kFace, "Bold", 66, kWhite, Center);
        b.rise(name, 0.3, 0.15);
        auto detail = b.text("Details", "Teacher from Volos", 660, 942, 920, 50, kFace, "Regular", 37, kPale, Center);
        b.rise(detail, 0.4, 0.15);
        break;
    }
    case 2: question(b, main, false); break;
    case 3: question(b, main, true); break;
    case 4: {
        hold_at(t, 11.0, 4.0);
        const char *prizes[8] = {"50,000", "25,000", "12,000", "6,000", "3,000", "1,500", "500", "100"};
        auto panel = grad(b.box("Panel", 1220, 0, 700, 1080, kNight), 0xF72B1A8C, 0xF70E0733, 90.0);
        b.slide(panel, Dir::Right, 0.0, 0.0, 700, 0.6);
        auto edge = b.box("Panel Edge", 1220, 0, 6, 1080, kEdge);
        b.slide(edge, Dir::Right, 0.0, 0.0, 700, 0.6);
        auto heading = b.text("Heading", main, 1290, 104, 560, 90, kFace, "Bold", 68, kGold);
        b.rise(heading, 0.4, 0.15);
        for (int i = 0; i < 8; ++i) {
            const double y = 222 + i * 108, delay = 0.4 + (7 - i) * 0.06;
            const bool now = i == 3;
            if (now)
                board(b, "Current", 1570, y, 640, 98, kWhite, 0xFFFFC23A, 0xFFD78D0A, 0.95);
            const uint32_t ink = now ? kNight : (i % 3 == 0 ? kGold : kWhite);
            fact(b, numbered("Step", i), std::to_string(8 - i), 1326, y, 80, 70, kFace, "Bold", 42, now ? kNight : kEdge, Center, delay);
            fact(b, numbered("Prize", i), prizes[i], 1824, y, 420, 84, kFace, "Bold", 60, ink, Right, delay + 0.05);
        }
        break;
    }
    case 5: {
        hold_at(t, 10.0, 3.5);
        const char *names[3] = {"Katerina", "Petros", "Ioanna"};
        const char *scores[3] = {"1,200", "950", "1,450"};
        wire(b, "Wire", 0, 1920, 912, kEdge, 0.0);
        for (int i = 0; i < 3; ++i) {
            const double x = 363 + i * 597, delay = 0.1 + i * 0.12;
            const bool leader = i == 2;
            board(b, numbered("Player", i), x, 912, 534, 176, leader ? kGold : kEdge, leader ? 0xFF5B3DE8 : kRoyal, leader ? 0xFF2B1A8C : kNight, delay);
            auto name = b.text(numbered("Name", i), i ? names[i] : main, x, 870, 380, 60, kFace, "Bold", 42, kPale, Center);
            b.rise(name, delay + 0.25, 0.15, 0.4);
            auto score = b.text(numbered("Score", i), scores[i], x, 940, 380, 96, kFace, "Bold", 76, leader ? kGold : kWhite, Center);
            b.rise(score, delay + 0.32, 0.15, 0.4);
        }
        break;
    }
    case 6: {
        loop_between(t, 9.0, 2.0, 7.0);
        backdrop(b);
        wire(b, "Wire", 0, 1920, 560, kGold, 0.1);
        board(b, "Round", 960, 560, 1660, 340, kGold, kRoyal, kNight, 0.15);
        auto round = b.text("Round", "Round 2", 960, 262, 900, 130, kFace, "Bold", 100, kGold, Center);
        b.rise(round, 0.45, 0.2, 0.6);
        auto title = b.text("Title", main, 960, 552, 1300, 280, kFace, "Bold", 214, kWhite, Center, -4.0);
        b.rise(title, 0.5, 0.25, 0.7);
        auto detail = b.text("Details", "Ten questions, double points", 960, 846, 1500, 86, kFace, "Bold", 60, kPale, Center);
        b.rise(detail, 0.75, 0.2);
        break;
    }
    }
}

/* Hexagons fill the frame in a wave from the left. */
void stinger(Builder &b, const std::string &main)
{
    const double w = 520, step_x = w * 0.75, step_y = w * 0.8660254;
    const uint32_t colors[3] = {kRoyal, 0xFF1C1064, 0xFF3A25B4};
    for (int column = 0; column < 6; ++column)
        for (int row = 0; row < 4; ++row) {
            const double x = column * step_x - 15, y = row * step_y + (column % 2 ? 0.0 : step_y * 0.5) - 120;
            auto cell = hexagon(b, "Cell " + std::to_string(column + 1) + "." + std::to_string(row + 1), x, y,
                                w * 1.04, colors[(column + row * 2) % 3]);
            const double lag = column * 0.045 + row * 0.02;
            keys_scale(*cell, {{0.02 + lag, 0.0}, {0.36 + lag, 1.0}, {0.92 + lag, 1.0}, {1.24 + lag, 0.0}});
        }
    auto rim = plaque(b, "Gold Plaque", 960, 540, 1700, 372, kGold);
    auto core = grad(plaque(b, "Night Plaque", 960, 540, 1680, 356, kNight), kRoyal, kNight, 90.0);
    for (const Item &layer : {rim, core})
        keys_scale(*layer, {{0.0, 0.0}, {0.44, 0.0}, {0.7, 1.0}, {0.95, 1.0}, {1.15, 0.0}});
    auto title = b.text("Show Name", main, 960, 536, 1360, 270, kFace, "Bold", 210, kWhite, Center, -4.0);
    mark(title, 0.6);
}
} // namespace quiz

/* ── Talent Show ─────────────────────────────────────────────────── */
namespace talent_show {
constexpr const char *kHead = "Palatino Linotype";
constexpr const char *kText = "Segoe UI";
constexpr uint32_t kVelvet = 0xFF3B0716, kWine = 0xFF7A0F2C, kBlack = 0xFF120509, kGold = 0xFFE7B75F,
                   kLight = 0xFFFFF1D6, kRose = 0xFFF0C9D0, kIdle = 0xFF8E2A44;

/* Gilt: a gradient that catches the light in the middle. */
Item gilt(const Item &layer, double angle = 0.0)
{
    grad(layer, 0xFFB07A2C, 0xFFB07A2C, angle);
    GradientStop light;
    light.position = 0.5f;
    light.color = 0xFFFFE2A0;
    layer->gradient_stops = {light};
    return layer;
}

void backdrop(Builder &b)
{
    background(b, 0xFF5A0D24, kBlack);
    for (int i = 0; i < 3; ++i) {
        /* Follow spots from above, widening towards the stage. */
        auto beam = poly(b, numbered("Spotlight", i), 460 + i * 500, 590, 1140, 1500,
                         {{0.46, 0}, {0.54, 0}, {1, 1}, {0, 1}}, kGold);
        grad(beam, 0x4AFFE3AE, 0x00FFE3AE, 90.0);
        beam->rotation.static_value = (1 - i) * 12.0;
        b.fade(beam, 0.1 + i * 0.12, 0.05, 0.7);
    }
}

/* Velvet between two gilt edges. */
void velvet(Builder &b, const std::string &name, double left, double top, double w, double h, double delay)
{
    auto edge = gilt(b.box(name + " Gilt", left, top, w, h, kGold));
    b.wipe(edge, delay, 0.0, Dir::Left, 0.55);
    auto cloth = grad(b.box(name, left, top + 6, w, h - 12, kWine), 0xFF8C1434, kVelvet, 90.0);
    b.wipe(cloth, delay + 0.06, 0.05, Dir::Left, 0.55);
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        velvet(b, "Velvet Bar", 360, 812, 1200, 180, 0.0);
        auto name = b.text("Name", main, 960, 880, 1100, 106, kHead, "Bold", 82, kLight, Center);
        b.rise(name, 0.3, 0.15, 0.6);
        auto act = b.text("Act", "Singer from Larissa", 960, 950, 1000, 54, kText, "Semibold", 38, kRose, Center);
        b.rise(act, 0.42, 0.15);
        break;
    }
    case 2: {
        hold_at(t, 10.0, 3.0);
        velvet(b, "Velvet Bar", 96, 816, 1728, 176, 0.05);
        auto badge = gilt(b.box("Number Block", 96, 816, 250, 176, kGold), 90.0);
        b.wipe(badge, 0.0, 0.0, Dir::Left, 0.35);
        auto number = b.text("Vote Number", "07", 221, 892, 230, 160, kHead, "Bold", 132, kVelvet, Center);
        b.rise(number, 0.3, 0.1);
        auto name = b.text("Name", main, 396, 904, 800, 110, kHead, "Bold", 84, kLight);
        b.rise(name, 0.35, 0.15, 0.6);
        auto how = b.text("How to Vote", "Text 07 to 55 55 55", 1784, 906, 560, 66, kText, "Semibold", 48, kRose, Right);
        b.rise(how, 0.45, 0.15);
        break;
    }
    case 3: {
        hold_at(t, 10.0, 3.5);
        const char *judges[4] = {"Marina", "Stefanos", "Iris", "Leon"};
        const char *points[4] = {"9", "8", "10", "9"};
        velvet(b, "Velvet Bar", 96, 764, 1728, 228, 0.0);
        for (int i = 0; i < 4; ++i) {
            const double x = 96 + 173 + i * 346, delay = 0.35 + i * 0.16;
            if (i) {
                auto rule = b.box(numbered("Divider", i - 1), x - 174, 800, 2, 156, 0xFFA8465E);
                b.wipe(rule, 0.3, 0.1, Dir::Up, 0.4);
            }
            auto point = b.text(numbered("Points", i), points[i], x, 836, 300, 150, kHead, "Bold", 126, kLight, Center);
            b.rise(point, delay, 0.15);
            fact(b, numbered("Judge", i), i ? judges[i] : main, x, 946, 320, 54, kText, "Semibold", 38, kRose, Center, 0.3);
        }
        auto total = gilt(b.box("Total Block", 1480, 764, 344, 228, kGold), 90.0);
        b.wipe(total, 0.95, 0.05, Dir::Right, 0.45);
        auto sum = b.text("Total", "36", 1652, 836, 320, 150, kHead, "Bold", 126, kVelvet, Center);
        b.rise(sum, 1.2, 0.15);
        fact(b, "Total Label", "Total", 1652, 948, 320, 54, kText, "Semibold", 38, kVelvet, Center, 1.2);
        break;
    }
    case 4: {
        hold_at(t, 12.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 960, 130, 1700, 150, kHead, "Bold", 116, kLight, Center, -1.0);
        b.rise(heading, 0.25, 0.2, 0.6);
        const char *acts[5] = {"Ariadne Kosta", "The Paper Boats", "Manos Vergis", "Studio Eleven", "Lydia Faros"};
        const char *points[5] = {"96", "91", "88", "84", "79"};
        for (int i = 0; i < 5; ++i) {
            const double top = i ? 420 + (i - 1) * 142 : 240, h = i ? 134 : 172, y = top + h * 0.5, delay = 0.4 + (4 - i) * 0.12;
            auto row = b.box(numbered("Row", i), 260, top, 1400, h, kWine);
            if (i)
                grad(row, 0xF07A0F2C, 0xF04E0A1D);
            else
                gilt(row);
            b.wipe(row, delay, 0.1, Dir::Left, 0.55);
            const uint32_t ink = i ? kLight : kVelvet;
            fact(b, numbered("Place", i), std::to_string(i + 1), 344, y - (i ? 4 : 8), 110, 120, kHead, "Bold", i ? 78 : 104, i ? kGold : kVelvet, Center, delay + 0.25);
            auto act = b.text(numbered("Act", i), acts[i], 450, y, 900, 130, kHead, "Bold", i ? 70 : 94, ink);
            b.rise(act, delay + 0.2, 0.15);
            fact(b, numbered("Score", i), points[i], 1612, y - (i ? 4 : 8), 230, 130, kHead, "Bold", i ? 78 : 104, ink, Right, delay + 0.3);
        }
        break;
    }
    case 5: {
        loop_between(t, 10.0, 2.5, 8.0);
        backdrop(b);
        /* The spots sweep the stage while the winner's name stays up. */
        for (const auto &layer : b.title.layers) {
            if (layer->name.rfind("Spotlight", 0) != 0)
                continue;
            const double rest = layer->rotation.static_value, start = t.loop_start - layer->in_time, half = (t.loop_end - t.loop_start) * 0.5;
            keys(layer->rotation, {{0.0, rest}, {start, rest}, {start + half, rest * 0.2 + 5.0}, {start + 2 * half, rest}});
        }
        auto word = b.text("Label", "And the winner is", 960, 330, 1500, 100, kHead, "Italic", 74, kRose, Center);
        b.rise(word, 0.5, 0.25);
        velvet(b, "Velvet Band", 0, 420, 1920, 330, 0.6);
        auto name = b.text("Winner", main, 960, 580, 1800, 290, kHead, "Bold", 226, kLight, Center, -4.0);
        b.rise(name, 1.1, 0.25, 0.8);
        auto detail = b.text("Details", "Season 4 grand final", 960, 846, 1500, 76, kText, "Semibold", 52, kRose, Center);
        b.rise(detail, 1.4, 0.2);
        break;
    }
    case 6: {
        hold_at(t, 10.0, 3.5);
        backdrop(b);
        feed(b, "Window 1 (Stage)", 40, 40, 1280, 720, 0.15, Dir::Left, kIdle);
        feed(b, "Window 2 (Backstage)", 1344, 40, 536, 536, 0.3, Dir::Right, kIdle);
        auto where = b.text("Backstage Label", "Backstage", 1344, 632, 536, 76, kHead, "Bold", 58, kLight);
        b.rise(where, 0.55, 0.2);
        auto family = b.text("Backstage Detail", "Family and friends", 1346, 698, 536, 60, kText, "Semibold", 40, kRose);
        b.rise(family, 0.62, 0.2);
        velvet(b, "Velvet Band", 0, 806, 1920, 274, 0.3);
        auto name = b.text("Name", main, 36, 942, 1150, 180, kHead, "Bold", 138, kLight, Left, -2.0);
        b.rise(name, 0.6, 0.2, 0.6);
        auto song = b.text("Song", "sings “River Lights”", 1880, 950, 680, 90, kHead, "Italic", 62, kRose, Right);
        b.rise(song, 0.72, 0.2);
        break;
    }
    }
}

/* The curtain closes from both wings and opens on the next scene. */
void stinger(Builder &b, const std::string &main)
{
    constexpr int folds = 7;
    const double width = 1000.0 / folds;
    for (int side = -1; side <= 1; side += 2)
        for (int i = folds - 1; i >= 0; --i) {
            /* Folds bunch up at the wing and spread to the middle. */
            const double closed = 960 + side * (width * (i + 0.5) - 14), open = 960 + side * (1060 + i * 26);
            auto fold = b.rect(std::string(side < 0 ? "Left" : "Right") + " Fold " + std::to_string(i + 1),
                               open, 540, width + 34, 1120, kWine);
            grad(fold, side < 0 ? 0xFF4A0819 : 0xFFA3183D, side < 0 ? 0xFFA3183D : 0xFF4A0819);
            const double lag = i * 0.012;
            keys(fold->position, {{0.02 + lag, open, 540}, {0.62, closed, 540}, {0.95, closed, 540}, {1.52 - lag, open, 540}});
        }
    auto hem = gilt(b.rect("Gilt Hem", 960, 1036, 1928, 36, kGold));
    keys_scale_x(*hem, {{0.0, 0.0}, {0.5, 0.0}, {0.7, 1.0}, {0.93, 1.0}, {1.06, 0.0}});
    auto title = b.text("Show Name", main, 960, 530, 1760, 290, kHead, "Bold", 230, kLight, Center, -4.0);
    Builder::shadow(*title);
    mark(title, 0.6);
}
} // namespace talent_show

/* ── Cooking Show ────────────────────────────────────────────────── */
namespace cooking {
constexpr const char *kDish = "Constantia";
constexpr const char *kText = "Segoe UI";
constexpr uint32_t kLinen = 0xFFFFFFFF, kBasil = 0xFF1F5130, kLeaf = 0xFF93C572, kTomato = 0xFFD63A24,
                   kLemon = 0xFFF6CB3A, kPepper = 0xFF26302A, kLine = 0xFFD6DED6, kIdle = 0xFF4E8260;

/* The checks of a tea towel, woven: one stripe over the other. */
void towel(Builder &b, double left, double top, double w, double cell, uint32_t color, double delay)
{
    auto cloth = b.box("Towel", left, top, w, cell * 2, kLinen);
    b.wipe(cloth, delay, 0.0, Dir::Left, 0.6);
    const uint32_t thread = (color & 0x00FFFFFF) | 0x99000000;
    auto weft = b.box("Towel Weft", left, top, w, cell, thread);
    b.wipe(weft, delay, 0.0, Dir::Left, 0.6);
    const int count = static_cast<int>(w / (cell * 2));
    for (int i = 0; i < count; ++i) {
        auto warp = b.box(numbered("Towel Warp", i), left + i * cell * 2, top, cell, cell * 2, thread);
        b.fade(warp, delay + 0.6 * i / count, 0.0, 0.1);
    }
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto plate = b.box("Name Plate", 96, 806, 900, 130, kLinen);
        b.wipe(plate, 0.05, 0.05, Dir::Left, 0.5);
        towel(b, 96, 936, 900, 25, kTomato, 0.0);
        auto name = b.text("Name", main, 134, 850, 830, 80, kDish, "Bold Italic", 66, kBasil);
        b.rise(name, 0.3, 0.15);
        auto role = b.text("Role", "Chef, Taverna Melissa", 136, 905, 830, 46, kText, "Semibold", 34, kPepper);
        b.rise(role, 0.4, 0.1);
        break;
    }
    case 2: {
        hold_at(t, 9.0, 3.0);
        auto card = b.box("Card", 0, 762, 1920, 220, kLinen);
        b.wipe(card, 0.0, 0.05, Dir::Left, 0.55);
        towel(b, 0, 982, 1920, 24, kTomato, 0.1);
        auto dish = b.text("Dish", main, 92, 846, 1740, 130, kDish, "Bold Italic", 104, kBasil, Left, -1.0);
        b.rise(dish, 0.35, 0.15, 0.6);
        auto detail = b.text("Details", "45 minutes, 4 portions, easy", 96, 934, 1728, 60, kText, "Semibold", 42, kPepper);
        b.rise(detail, 0.45, 0.15);
        break;
    }
    case 3: {
        hold_at(t, 14.0, 4.0);
        auto card = b.box("Recipe Card", 1130, 0, 790, 1080, kLinen);
        b.slide(card, Dir::Right, 0.0, 0.0, 790, 0.6);
        auto head = b.box("Card Head", 1130, 0, 790, 190, kBasil);
        b.slide(head, Dir::Right, 0.05, 0.0, 790, 0.6);
        auto heading = b.text("Heading", main, 1194, 110, 660, 120, kDish, "Bold Italic", 88, kWhite);
        b.rise(heading, 0.4, 0.15);
        const char *amounts[7] = {"500 g", "200 g", "6", "3", "1 bunch", "80 ml", "1 tsp"};
        const char *names[7] = {"filo pastry", "feta cheese", "spring onions", "eggs", "fresh dill", "olive oil", "black pepper"};
        for (int i = 0; i < 7; ++i) {
            const double y = 258 + i * 114, delay = 0.45 + i * 0.07;
            auto amount = b.text(numbered("Amount", i), amounts[i], 1194, y, 220, 70, kText, "Bold", 48, kTomato);
            b.rise(amount, delay, 0.15, 0.4);
            auto name = b.text(numbered("Ingredient", i), names[i], 1430, y, 440, 70, kText, "Semibold", 48, kPepper);
            b.rise(name, delay + 0.05, 0.15, 0.4);
            if (i < 6) {
                auto line = b.box(numbered("Line", i), 1194, y + 56, 726, 2, kLine);
                b.wipe(line, delay + 0.05, 0.1, Dir::Left, 0.5);
            }
        }
        break;
    }
    case 4: {
        hold_at(t, 10.0, 3.5);
        auto card = b.box("Step Card", 96, 780, 1728, 212, kLinen);
        b.wipe(card, 0.05, 0.05, Dir::Left, 0.55);
        auto block = b.box("Step Block", 96, 780, 212, 212, kTomato);
        b.wipe(block, 0.0, 0.0, Dir::Up, 0.4);
        auto number = b.text("Step Number", "3", 202, 884, 190, 200, "Cambria", "Bold", 168, kWhite, Center);
        b.rise(number, 0.25, 0.05);
        auto step = b.text("Step", main, 352, 886, 1430, 180, kText, "Semibold", 54, kPepper);
        Builder::wrap(*step, -6);
        b.rise(step, 0.35, 0.15, 0.6);
        break;
    }
    case 5: {
        hold_at(t, 9.0, 3.0);
        const char *labels[3] = {"Oven", "Time", "Rack"};
        const char *values[3] = {"180 °C", "35 min", "Middle"};
        auto card = b.box("Card", 1224, 220, 600, 540, kLinen);
        b.wipe(card, 0.0, 0.05, Dir::Down, 0.5);
        towel(b, 1224, 760, 600, 25, kTomato, 0.1);
        for (int i = 0; i < 3; ++i) {
            const double y = 310 + i * 180, delay = 0.3 + i * 0.12;
            auto what = b.text(numbered("Label", i), i ? labels[i] : main, 1264, y, 190, 70, kText, "Semibold", 48, kBasil);
            b.rise(what, delay, 0.15, 0.4);
            auto value = b.text(numbered("Value", i), values[i], 1784, y, 330, 110, kText, "Bold", 82, kPepper, Right, -1.0);
            b.rise(value, delay + 0.06, 0.15, 0.4);
            if (i < 2) {
                auto line = b.box(numbered("Line", i), 1264, y + 89, 520, 2, kLine);
                b.wipe(line, delay, 0.1, Dir::Left, 0.5);
            }
        }
        break;
    }
    case 6: {
        hold_at(t, 10.0, 3.5);
        background(b, kBasil, kBasil);
        feed(b, "Window 1 (Chef)", 40, 40, 1060, 720, 0.15, Dir::Left, kIdle);
        feed(b, "Window 2 (Worktop)", 1116, 40, 764, 720, 0.28, Dir::Right, kIdle);
        towel(b, 0, 1020, 1920, 30, kTomato, 0.3);
        auto dish = b.text("Dish", main, 36, 886, 1150, 160, kDish, "Bold Italic", 118, kWhite, Left, -1.0);
        b.rise(dish, 0.5, 0.2, 0.6);
        auto next = b.text("Next", "Next: rolling out the pastry", 1880, 892, 660, 66, kText, "Semibold", 46, kLemon, Right);
        b.rise(next, 0.65, 0.2);
        break;
    }
    }
}

/* Plates roll through the frame: tomato, lemon, leaf and basil. */
void stinger(Builder &b, const std::string &main)
{
    const uint32_t colors[4] = {kTomato, kLemon, kLeaf, kBasil};
    const char *names[4] = {"Tomato", "Lemon", "Leaf", "Basil"};
    for (int i = 0; i < 4; ++i) {
        auto disc = b.ellipse(names[i], 0, 540, 2700, colors[i]);
        const double lag = i * 0.045;
        keys(disc->position, {{0.02 + lag, -1400, 620}, {0.6 + lag, 960, 540}, {0.93 + lag * 0.3, 960, 540},
                              {1.38 + (3 - i) * 0.05, 3320, 620}});
    }
    auto title = b.text("Show Name", main, 960, 540, 1700, 290, kDish, "Bold Italic", 230, kWhite, Center, -3.0);
    mark(title, 0.64);
}
} // namespace cooking

/* ── Sports Studio ───────────────────────────────────────────────── */
namespace sport {
constexpr const char *kFace = "Bahnschrift";
constexpr const char *kTight = "Bold Condensed";
constexpr const char *kStrong = "Bold SemiCondensed";
constexpr const char *kPlain = "SemiBold SemiCondensed";
constexpr uint32_t kPitch = 0xFF08150F, kTurf = 0xFF12382A, kLime = 0xFFC6F432, kChalk = 0xFFF4F8F2,
                   kMist = 0xFFA5BDB0, kHome = 0xFF1E6FE0, kAway = 0xFFE8542F;

/* Mown stripes and the chalk of the centre circle. */
void backdrop(Builder &b)
{
    background(b, 0xFF134031, 0xFF0D2C21);
    for (int i = 0; i < 4; ++i) {
        auto stripe = b.box(numbered("Turf Stripe", i), 240 + i * 480, 0, 240, 1080, 0x0EFFFFFF);
        b.fade(stripe, 0.05 + i * 0.05, 0.0, 0.5);
    }
    auto circle = ring(b, "Centre Circle", 1920, 540, 900, 900, 6, 0x26FFFFFF);
    b.fade(circle, 0.2, 0.0, 0.6);
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        auto bar = skew(b, "Name Bar", 82, 864, 980, 112, 28, kPitch, 0.0);
        b.wipe(bar, 0.06, 0.05, Dir::Left, 0.4);
        auto role_bar = skew(b, "Role Bar", 63, 956, 980, 72, 18, kLime, 0.0);
        b.wipe(role_bar, 0.0, 0.0, Dir::Left, 0.4);
        auto name = b.text("Name", main, 146, 866, 860, 100, kFace, kTight, 88, kChalk);
        b.rise(name, 0.25, 0.15, 0.4);
        auto role = b.text("Role", "Former national team captain", 118, 957, 860, 58, kFace, kStrong, 42, kPitch);
        b.rise(role, 0.32, 0.1, 0.4);
        break;
    }
    case 2: {
        hold_at(t, 8.0, 2.5);
        const uint32_t kits[2] = {kHome, kAway};
        const char *teams[2] = {"ARG", "KAL"};
        const char *goals[2] = {"2", "1"};
        auto time_plate = b.box("Time Plate", 96, 72, 150, 76, kChalk);
        b.wipe(time_plate, 0.0, 0.0, Dir::Left, 0.3);
        fact(b, "Match Time", "67:14", 171, 111, 140, 66, kFace, kStrong, 50, kPitch, Center, 0.25, 0.1);
        for (int i = 0; i < 2; ++i) {
            const double left = 246 + i * 262;
            auto bar = b.box(numbered("Team Bar", i), left, 72, 182, 76, kPitch);
            b.wipe(bar, 0.1 + i * 0.08, 0.0, Dir::Left, 0.35);
            auto kit = b.box(numbered("Kit", i), left, 72, 12, 76, kits[i]);
            b.wipe(kit, 0.1 + i * 0.08, 0.0, Dir::Up, 0.3);
            fact(b, numbered("Team", i), i ? teams[i] : main, left + 32, 111, 140, 66, kFace, kStrong, 54, kChalk, Left, 0.35, 0.1);
            auto score = b.box(numbered("Goal Box", i), left + 182, 72, 80, 76, kLime);
            b.wipe(score, 0.2 + i * 0.08, 0.0, Dir::Left, 0.3);
            fact(b, numbered("Goals", i), goals[i], left + 222, 111, 74, 72, kFace, kTight, 66, kPitch, Center, 0.4, 0.1);
        }
        break;
    }
    case 3: {
        hold_at(t, 10.0, 3.5);
        const char *teams[2] = {"Argonauts", "Kallisti FC"};
        const char *goals[2] = {"2", "1"};
        auto bar = b.box("Result Bar", 0, 780, 1920, 176, kPitch);
        b.wipe(bar, 0.0, 0.05, Dir::Left, 0.5);
        for (int i = 0; i < 2; ++i) {
            const double side = i ? 1.0 : -1.0;
            auto kit = b.box(numbered("Team Colour", i), i ? 1880 : 0, 780, 40, 176, i ? kAway : kHome);
            b.wipe(kit, 0.2, 0.05, i ? Dir::Right : Dir::Left, 0.4);
            auto team = b.text(numbered("Team", i), i ? teams[i] : main, 960 + side * 230, 871, 640, 140, kFace, kTight, 118, kChalk, i ? Left : Right, -1.0);
            b.rise(team, 0.35, 0.15);
        }
        auto score = skew(b, "Score Plate", 960, 868, 400, 176, 44, kLime);
        b.wipe(score, 0.15, 0.1, Dir::Left, 0.4);
        for (int i = 0; i < 2; ++i) {
            auto goal = b.text(numbered("Goals", i), goals[i], 960 + (i ? 78 : -78), 872, 140, 176, kFace, kTight, 164, kPitch, Center);
            b.rise(goal, 0.4 + i * 0.08, 0.15);
        }
        auto strip = b.box("Status Strip", 0, 956, 1920, 68, kChalk);
        b.wipe(strip, 0.2, 0.0, Dir::Left, 0.5);
        auto status = b.text("Status", "Full time, league matchday 24", 960, 991, 1500, 56, kFace, kStrong, 42, kPitch, Center);
        b.rise(status, 0.55, 0.1);
        break;
    }
    case 4: {
        hold_at(t, 12.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 92, 132, 1100, 160, kFace, kTight, 140, kChalk, Left, -2.0);
        b.rise(heading, 0.2, 0.2, 0.6);
        const double columns[5] = {1190, 1334, 1478, 1622, 1766};
        const char *heads[5] = {"P", "W", "D", "L", "Pts"};
        for (int c = 0; c < 5; ++c)
            fact(b, std::string("Column ") + heads[c], heads[c], columns[c], 192, 130, 56, kFace, kStrong, 42, kMist, Center, 0.4);
        const char *rows[6][6] = {{"Argonauts", "24", "17", "4", "3", "55"}, {"Kallisti FC", "24", "16", "3", "5", "51"},
                                  {"Pelion United", "24", "14", "6", "4", "48"}, {"Aegean Stars", "24", "12", "7", "5", "43"},
                                  {"Pindos 1928", "24", "11", "5", "8", "38"}, {"Notos City", "24", "10", "6", "8", "36"}};
        for (int i = 0; i < 6; ++i) {
            const double top = 236 + i * 126, y = top + 62, delay = 0.35 + i * 0.07;
            const bool first = i == 0;
            auto row = b.box(numbered("Row", i), 0, top, 1920, 122, first ? kLime : 0xD908150F);
            b.wipe(row, delay, 0.1, Dir::Left, 0.5);
            const uint32_t ink = first ? kPitch : kChalk;
            fact(b, numbered("Place", i), std::to_string(i + 1), 126, y, 80, 90, kFace, kStrong, 60, first ? kPitch : kLime, Center, delay + 0.2);
            auto team = b.text(numbered("Team", i), rows[i][0], 210, y, 850, 100, kFace, kStrong, 72, ink);
            b.rise(team, delay + 0.15, 0.15, 0.4);
            for (int c = 0; c < 5; ++c)
                fact(b, numbered("Team", i) + " " + heads[c], rows[i][c + 1], columns[c], y, 140, 90, kFace,
                     c == 4 ? kStrong : kPlain, c == 4 ? 72 : 58, ink, Center, delay + 0.25);
        }
        break;
    }
    case 5: {
        hold_at(t, 12.0, 4.0);
        backdrop(b);
        const char *teams[2] = {"Argonauts", "Kallisti FC"};
        for (int i = 0; i < 2; ++i) {
            auto bar = b.box(numbered("Team Bar", i), i ? 960 : 0, 0, 960, 190, i ? kAway : kHome);
            b.wipe(bar, 0.1, 0.05, i ? Dir::Right : Dir::Left, 0.5);
            auto team = b.text(numbered("Team", i), teams[i], i ? 1824 : 96, 100, 760, 140, kFace, kTight, 118, kWhite, i ? Right : Left, -1.0);
            b.rise(team, 0.35, 0.15);
        }
        auto heading = b.text("Heading", main, 960, 256, 1000, 70, kFace, kStrong, 50, kMist, Center);
        b.rise(heading, 0.4, 0.2);
        const char *names[5] = {"Possession", "Shots", "On target", "Corners", "Fouls"};
        const int values[5][2] = {{58, 42}, {14, 9}, {6, 4}, {7, 3}, {10, 13}};
        for (int i = 0; i < 5; ++i) {
            const double y = 356 + i * 146, delay = 0.45 + i * 0.08;
            auto name = b.text(numbered("Statistic", i), names[i], 960, y + 4, 700, 70, kFace, kStrong, 54, kChalk, Center);
            b.rise(name, delay, 0.15, 0.4);
            const double sum = values[i][0] + values[i][1];
            for (int s = 0; s < 2; ++s) {
                const std::string n = std::to_string(i + 1) + (s ? " Away" : " Home");
                fact(b, "Value " + n, std::to_string(values[i][s]) + (i == 0 ? "%" : ""), s ? 1824 : 96, y, 340, 100,
                     kFace, kTight, 90, kChalk, s ? Right : Left, delay + 0.1);
                const double length = 1716.0 * values[i][s] / sum;
                auto bar = b.box("Bar " + n, s ? 1824 - length : 96, y + 54, length, 22, s ? kAway : kHome);
                b.wipe(bar, delay + 0.1, 0.1, s ? Dir::Right : Dir::Left, 0.8);
            }
        }
        break;
    }
    case 6: {
        hold_at(t, 11.0, 4.0);
        backdrop(b);
        auto heading = b.text("Heading", main, 92, 132, 1700, 160, kFace, kTight, 140, kChalk, Left, -2.0);
        b.rise(heading, 0.2, 0.2, 0.6);
        const char *homes[4] = {"Argonauts", "Aegean Stars", "Notos City", "Pindos 1928"};
        const char *aways[4] = {"Pelion United", "Kallisti FC", "Rodia AC", "Delta Rovers"};
        const char *whens[4] = {"Sat 17:00", "Sat 19:30", "Sun 16:00", "Sun 21:00"};
        for (int i = 0; i < 4; ++i) {
            const double top = 236 + i * 190, y = top + 92, delay = 0.35 + i * 0.1;
            auto row = b.box(numbered("Row", i), 0, top, 1920, 182, 0xD908150F);
            b.wipe(row, delay, 0.1, Dir::Left, 0.5);
            auto plate = skew(b, numbered("Time Plate", i), 960, y - 1, 380, 182, 45, i ? kChalk : kLime);
            b.wipe(plate, delay + 0.15, 0.12, Dir::Left, 0.35);
            auto when = b.text(numbered("Time", i), whens[i], 960, y + 2, 290, 80, kFace, kStrong, 58, kPitch, Center);
            b.rise(when, delay + 0.3, 0.15, 0.4);
            auto home = b.text(numbered("Home", i), homes[i], 728, y + 2, 660, 120, kFace, kTight, 96, kChalk, Right);
            b.rise(home, delay + 0.2, 0.15, 0.4);
            auto away = b.text(numbered("Away", i), aways[i], 1192, y + 2, 660, 120, kFace, kTight, 96, kChalk);
            b.rise(away, delay + 0.2, 0.15, 0.4);
        }
        break;
    }
    }
}

/* Chevrons race through and pull the turf behind them. */
void stinger(Builder &b, const std::string &main)
{
    const uint32_t colors[4] = {kChalk, kLime, kTurf, kPitch};
    const char *names[4] = {"Chalk Chevron", "Lime Chevron", "Turf Chevron", "Night Chevron"};
    for (int i = 0; i < 4; ++i) {
        /* Point and notch are 540 px deep, so the body covers the frame. */
        auto arrow = poly(b, names[i], 0, 540, 3200, 1100,
                          {{0, 0}, {0.83125, 0}, {1, 0.5}, {0.83125, 1}, {0, 1}, {0.16875, 0.5}}, colors[i]);
        across(arrow, -1660, 1000, 3640, 540, i * 0.045);
    }
    auto title = b.text("Programme", main, 960, 550, 1800, 420, kFace, kTight, 380, kLime, Center, -6.0);
    mark(title, 0.64);
}
} // namespace sport

/* ── Investigation ───────────────────────────────────────────────── */
namespace dossier {
constexpr const char *kType = "Courier New";
constexpr const char *kSerif = "Cambria";
constexpr uint32_t kBlack = 0xFF0D0E0F, kSmoke = 0xFF1C1F21, kSheet = 0xFFE4E1D8, kFaded = 0xFFB3B0A6,
                   kStamp = 0xFFB3261E, kInk0 = 0xFF1B1B1A;

/* The top of a desk under a lamp that stands out of the picture. */
void backdrop(Builder &b)
{
    background(b, 0xFF2B2F31, 0xFF0C0D0E, 50.0);
}

void build(Builder &b, int item, const std::string &main)
{
    Title &t = b.title;
    switch (item) {
    case 1: {
        hold_at(t, 8.0, 3.0);
        foot(b, 620, 0xD8000000);
        auto name = b.text("Name", main, 94, 882, 1730, 100, kSerif, "Regular", 82, kSheet);
        b.fade(name, 0.2, 0.1, 0.8);
        auto role = b.text("Role", "Former port inspector", 96, 958, 1730, 56, kType, "Bold", 38, kSheet);
        b.wipe(role, 0.5, 0.05, Dir::Left, 0.9);
        break;
    }
    case 2: {
        hold_at(t, 8.0, 3.0);
        const char *names[3] = {"Place", "Date", "Time"};
        const char *values[3] = {"Port of Piraeus, gate E7", "14 November 2019", "03:42"};
        for (int i = 0; i < 3; ++i) {
            auto line = b.hug(names[i], i ? values[i] : main, 122, 112 + i * 80, 72, kType, "Bold", 50, i == 2 ? kWhite : kInk0);
            Builder::plate(*line, i == 2 ? kStamp : kSheet, 26, 0);
            b.wipe(line, i * 0.45, 0.1, Dir::Left, 0.6);
        }
        break;
    }
    case 3: {
        hold_at(t, 13.0, 4.0);
        backdrop(b);
        auto shade = b.rect("Sheet Shadow", 990, 590, 1420, 1040, 0x99000000);
        shade->rotation.static_value = -2.0;
        b.fade(shade, 0.2, 0.1, 0.7);
        auto sheet = b.rect("Sheet", 960, 560, 1420, 1040, kSheet);
        sheet->rotation.static_value = -2.0;
        b.slide(sheet, Dir::Down, 0.1, 0.1, 120, 0.8);
        auto source = b.text("Document", "Internal memo, page 14", 340, 158, 1200, 60, kType, "Bold", 40, 0xFF57544A);
        source->rotation.static_value = -2.0;
        b.fade(source, 0.6, 0.15);
        for (int i = 0; i < 3; ++i) {
            /* Lines the source keeps to itself. */
            auto bar = b.rect(numbered("Redaction", i), 344 + i * 2, 264 + i * 66, i == 2 ? 720 : 1240 - i * 150, 44, kInk0, 0, 0.0, 0.5);
            bar->rotation.static_value = -2.0;
            b.wipe(bar, 0.7 + i * 0.1, 0.1, Dir::Left, 0.6);
        }
        auto light = b.rect("Marker", 962, 616, 1290, 260, 0x99F2D34B);
        light->rotation.static_value = -2.0;
        b.wipe(light, 1.3, 0.1, Dir::Left, 0.9);
        auto quote = b.text("Quote", main, 962, 616, 1220, 250, kSerif, "Regular", 80, kInk0, Center);
        Builder::wrap(*quote, -4);
        quote->rotation.static_value = -2.0;
        b.fade(quote, 0.9, 0.15, 0.7);
        auto stamp_edge = outline(b.rect("Stamp Edge", 1290, 894, 560, 128, kStamp, 6), 8, kStamp);
        stamp_edge->rotation.static_value = -9.0;
        b.pop(stamp_edge, 1.8, 0.1, 0.25);
        auto stamp = b.text("Stamp", "CONFIDENTIAL", 1290, 896, 520, 100, "Arial", "Bold", 68, kStamp, Center);
        stamp->rotation.static_value = -9.0;
        b.pop(stamp, 1.8, 0.1, 0.25);
        break;
    }
    case 4: {
        hold_at(t, 13.0, 4.5);
        backdrop(b);
        auto heading = b.text("Heading", main, 92, 160, 1730, 150, kSerif, "Regular", 122, kSheet, Left, -1.0);
        b.fade(heading, 0.2, 0.2, 0.8);
        auto line = b.box("Time Line", 96, 568, 1824, 6, kStamp);
        b.wipe(line, 0.4, 0.1, Dir::Left, 1.6);
        const char *dates[4] = {"Mar 2018", "Nov 2019", "Jun 2021", "Feb 2027"};
        const char *events[4] = {"The first containers arrive without papers", "An inspector files a report",
                                 "The report disappears from the archive", "Three witnesses speak on camera"};
        for (int i = 0; i < 4; ++i) {
            const double x = 96 + i * 446, delay = 0.6 + i * 0.35;
            auto mark_line = b.box(numbered("Mark", i), x, 540, 6, 62, i == 3 ? kSheet : kStamp);
            b.wipe(mark_line, delay, 0.1, Dir::Up, 0.35);
            fact(b, numbered("Date", i), dates[i], x, 490, 410, 70, kType, "Bold", 56, kSheet, Left, delay + 0.1);
            auto event = b.text(numbered("Event", i), events[i], x, 644, 390, 360, kSerif, "Regular", 54, 0xFFD8D5CA);
            event->origin_y = 0.0f;
            event->origin_prop.static_value.y = 0.0;
            event->align_v = 0;
            Builder::wrap(*event, 2);
            b.fade(event, delay + 0.2, 0.15, 0.6);
        }
        break;
    }
    case 5: {
        loop_between(t, 10.0, 2.5, 8.0);
        backdrop(b);
        auto part = b.text("Part", "Part two", 96, 120, 900, 80, kType, "Bold", 56, kSheet);
        b.wipe(part, 0.4, 0.2, Dir::Left, 0.8);
        auto title = b.text("Title", main, 86, 740, 1750, 280, kSerif, "Regular", 226, kSheet, Left, -4.0);
        b.fade(title, 0.8, 0.25, 1.0);
        auto rule = b.box("Red Rule", 0, 892, 1920, 6, kStamp);
        b.wipe(rule, 1.0, 0.15, Dir::Left, 1.4);
        auto detail = b.text("Details", "What the harbour master’s logbook shows", 96, 972, 1728, 72, kSerif, "Regular", 54, kFaded);
        b.fade(detail, 1.4, 0.2, 0.7);
        break;
    }
    case 6: {
        loop_between(t, 12.0, 2.0, 10.0);
        auto card = b.box("Call Card", 0, 744, 1920, 280, 0xF20D0E0F);
        b.fade(card, 0.0, 0.0, 0.5);
        auto words = b.text("Words", main, 92, 850, 1300, 160, kSerif, "Regular", 66, kSheet);
        Builder::wrap(*words, -2);
        b.fade(words, 0.4, 0.15, 0.6);
        auto who = b.text("Voice", "Voice altered for the witness’s safety", 96, 976, 1300, 52, kType, "Bold", 32, kFaded);
        b.fade(who, 0.3, 0.15);
        b.meter(1634, 960, 19, 10, 10, 150, kSheet, 0.4, 0.15, true, 0.0);
        break;
    }
    }
}

/* Lines are struck out one by one until nothing is left to read. */
void stinger(Builder &b, const std::string &main)
{
    constexpr int lines = 9;
    const double h = 1080.0 / lines;
    for (int i = 0; i < lines; ++i) {
        auto bar = b.rect(numbered("Redaction", i), 0, h * (i + 0.5), 2100, h + 4, i % 2 ? kSmoke : kBlack);
        const double lag = (i * 4 % lines) * 0.022;
        const double y = h * (i + 0.5);
        keys(bar->position, {{0.02 + lag, -1080, y}, {0.46 + lag, 960, y}, {0.93 + lag, 960, y}, {1.36 + lag, 3000, y}});
    }
    auto edge = outline(b.rect("Stamp Edge", 960, 540, 1180, 330, kStamp, 10), 18, kStamp);
    auto title = b.text("Programme", main, 960, 544, 1080, 250, "Arial", "Bold", 196, kStamp, Center, -4.0);
    for (const Item &layer : {edge, title}) {
        layer->rotation.static_value = -6.0;
        keys_scale(*layer, {{0.0, 1.5}, {0.62, 1.5}, {0.72, 1.0}});
        keys(layer->opacity, {{0.0, 0.0}, {0.6, 0.0}, {0.7, 1.0}, {0.86, 1.0}, {0.96, 0.0}});
    }
}
} // namespace dossier

} // namespace

void build_show(Builder &b, int id, const std::string &main)
{
    struct Show {
        void (*build)(Builder &, int, const std::string &);
        void (*stinger)(Builder &, const std::string &);
    };
    static const Show shows[] = {
        {news::build, news::stinger},               /* 21xx */
        {morning::build, morning::stinger},         /* 22xx */
        {debate::build, debate::stinger},           /* 23xx */
        {dossier::build, dossier::stinger},         /* 24xx */
        {sport::build, sport::stinger},             /* 25xx */
        {quiz::build, quiz::stinger},               /* 26xx */
        {talent_show::build, talent_show::stinger}, /* 27xx */
        {cooking::build, cooking::stinger},         /* 28xx */
    };
    const Show &show = shows[(id - 2100) / 100];
    if (id % 100 >= 90) {
        stinger_document(b.title);
        show.stinger(b, main);
    } else {
        show.build(b, id % 100, main);
    }
}

} // namespace fxm::templates::kit
