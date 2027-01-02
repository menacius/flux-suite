#include "builtin-templates-kit.h"

/* Live Events (concerts, festivals, award shows), set like gig posters, and
 * Seminars (one-day conferences, academic and professional seminars), set
 * like a printed programme. */
namespace fxm::templates::kit {

namespace {

/* ── Live Events palette ─────────────────────────────────────────── */
constexpr const char *kLiveFont = "Bahnschrift";
constexpr const char *kPoster = "Bold Condensed";
constexpr const char *kDetail = "Bold SemiCondensed";
constexpr uint32_t kNight = 0xFF120A1C;
constexpr uint32_t kNightSoft = 0xFF3A2352;
constexpr uint32_t kHot = 0xFFFF2E88;
constexpr uint32_t kAmber = 0xFFFFB627;
constexpr uint32_t kHaze = 0xFFD9C8F5;

/* ── Seminars palette ────────────────────────────────────────────── */
constexpr const char *kSerif = "Georgia";
constexpr const char *kSans = "Segoe UI";
constexpr uint32_t kSemNavy = 0xFF15294D;
constexpr uint32_t kSemOrange = 0xFFD9641E;
constexpr uint32_t kSemPaper = 0xFFFAFBFC;
constexpr uint32_t kSemGrey = 0xFF566274;
constexpr uint32_t kSemLine = 0xFFC9D0DB;
constexpr uint32_t kSemMist = 0xFFC3CEE2;

void flat(Builder &b, uint32_t color)
{
    auto background = b.box("Background", 0, 0, 1920, 1080, color);
    b.fade(background, 0.0, 0.0, 0.35);
}

} // namespace

void build_live_events(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1601: {
        hold_at(t, 8.0, 3.0);
        auto name = b.hug("Artist", main, 128, 846, 136, kLiveFont, kPoster, 118, kNight, Left, -1.0);
        Builder::plate(*name, kHot, 32, 0);
        b.wipe(name, 0.0, 0.08, Dir::Left, 0.45);
        auto detail = b.hug("Stage and Time", "Now on the Main Stage", 128, 951, 74, kLiveFont, kDetail, 46, kNight);
        Builder::plate(*detail, kAmber, 32, 0);
        b.wipe(detail, 0.15, 0.0, Dir::Left, 0.45);
        break;
    }
    case 1602: {
        hold_at(t, 7.0, 2.5);
        auto block = b.box("Level Box", 1702, 72, 122, 138, kHot);
        b.wipe(block, 0.0, 0.0, Dir::Right, 0.35);
        b.meter(1763, 176, 4, 14, 8, 72, kNight, 0.25, 0.1, false, 0.0);
        auto song = b.hug("Song", main, 1676, 110, 76, kLiveFont, kPoster, 60, kWhite, Right, 0.0, 1000);
        Builder::plate(*song, kNight, 26, 0);
        b.wipe(song, 0.15, 0.08, Dir::Right, 0.45);
        auto artist = b.hug("Artist", "Nova & The Echoes", 1676, 179, 62, kLiveFont, kDetail, 38, kNight, Right, 0.0, 1000);
        Builder::plate(*artist, kAmber, 26, 0);
        b.wipe(artist, 0.28, 0.0, Dir::Right, 0.45);
        break;
    }
    case 1603: {
        loop_between(t, 10.0, 2.0, 8.0);
        flat(b, kHot);
        auto headline = b.text("Headline", main, 82, 430, 1760, 820, kLiveFont, kPoster, 400, kNight, Left, -8.0);
        Builder::wrap(*headline, -96);
        b.rise(headline, 0.2, 0.3, 0.8);
        auto band = b.box("Night Band", 0, 880, 1920, 200, kNight);
        b.wipe(band, 0.1, 0.05, Dir::Left, 0.6);
        /* The details keep running while the hall fills up. */
        auto detail = b.text("Details", "Doors 20:00     Show 21:00     Arena Stage     Summer Nights", 0, 980, 1920, 130, kLiveFont, kDetail, 92, kAmber);
        detail->type = LayerType::Ticker;
        detail->ticker_speed = 150.0;
        b.fade(detail, 0.6, 0.2, 0.4);
        break;
    }
    case 1604: {
        hold_at(t, 12.0, 4.0);
        flat(b, kNight);
        auto heading = b.text("Heading", main, 96, 112, 1300, 96, kLiveFont, kDetail, 68, kAmber);
        b.rise(heading, 0.25, 0.2);
        auto event = label(b.text("Event Name", "Summer Nights", 1824, 112, 700, 96, kLiveFont, kDetail, 68, kAmber, Right));
        b.rise(event, 0.3, 0.2);
        const char *times[5] = {"20:30", "21:30", "22:45", "23:30", "00:30"};
        const char *acts[5] = {"Lights Over Water", "Nova & The Echoes", "The Midnight Choir", "DJ Solace", "Closing set"};
        const char *stages[5] = {"Garden Stage", "Main Stage", "Main Stage", "Club Tent", "Main Stage"};
        double top = 204;
        for (int i = 0; i < 5; ++i) {
            const bool now = i == 1;
            const double h = now ? 236 : 150, y = top + h * 0.5, delay = 0.35 + i * 0.09;
            if (now) {
                auto row = b.box("Current Row", 0, top, 1920, h, kHot);
                b.wipe(row, 0.3, 0.05, Dir::Left, 0.6);
            }
            const uint32_t ink = now ? kNight : kWhite;
            auto when = b.text(numbered("Time", i), times[i], 96, y, 200, 80, kLiveFont, kDetail, 56, now ? kNight : kHaze);
            b.rise(when, delay, 0.15);
            auto act = b.text(numbered("Act", i), acts[i], 320, y, 1130, h, kLiveFont, kPoster, now ? 196 : 122, ink, Left, now ? -3.0 : -1.0);
            b.rise(act, delay + 0.05, 0.15, 0.6);
            auto stage = b.text(numbered("Stage", i), stages[i], 1824, y, 350, 80, kLiveFont, kDetail, 48, now ? kNight : kHaze, Right);
            b.rise(stage, delay + 0.1, 0.15);
            top += h;
        }
        break;
    }
    case 1605: {
        hold_at(t, 9.0, 3.5);
        auto bar = b.box("Award Bar", 0, 826, 1920, 190, kNight);
        b.wipe(bar, 0.1, 0.05, Dir::Left, 0.55);
        auto block = b.box("Status Block", 0, 826, 420, 190, kAmber);
        b.wipe(block, 0.0, 0.0, Dir::Left, 0.4);
        auto tag = b.text("Status", "Nominee", 96, 921, 300, 110, kLiveFont, kPoster, 84, kNight);
        b.rise(tag, 0.3, 0.15);
        auto name = b.text("Name", main, 470, 894, 960, 120, kLiveFont, kPoster, 96, kWhite);
        b.rise(name, 0.4, 0.2);
        auto category = b.text("Category", "Best New Artist", 472, 972, 960, 56, kLiveFont, kDetail, 40, kAmber);
        b.rise(category, 0.5, 0.15);
        auto show = label(b.text("Show Name", "Music Awards 2027", 1824, 972, 440, 56, kLiveFont, kDetail, 40, kHaze, Right));
        b.rise(show, 0.55, 0.15);
        break;
    }
    case 1606: {
        hold_at(t, 7.0, 2.5);
        auto live = b.box("Live Box", 96, 72, 122, 76, kHot);
        b.wipe(live, 0.0, 0.0, Dir::Left, 0.3);
        auto word = label(b.text("Live Label", "Live", 157, 110, 110, 66, kLiveFont, kPoster, 56, kNight, Center));
        b.rise(word, 0.2, 0.1, 0.35);
        auto event = b.hug("Event Name", main, 244, 110, 76, kLiveFont, kPoster, 56, kWhite, Left, 0.0, 900);
        Builder::plate(*event, kNight, 26, 0);
        b.wipe(event, 0.25, 0.1, Dir::Left, 0.4);
        break;
    }
    case 1607: {
        hold_at(t, 10.0, 3.5);
        flat(b, kNight);
        feed(b, "Window 1 (Stage Camera)", 40, 40, 1360, 765, 0.1, Dir::Left, kNightSoft);
        auto artist = b.text("Artist", main, 1440, 40, 440, 420, kLiveFont, kPoster, 138, kAmber, Left, -2.0);
        artist->origin_y = 0.0f;
        artist->origin_prop.static_value.y = 0.0;
        artist->align_v = 0;
        Builder::wrap(*artist, -30);
        b.rise(artist, 0.45, 0.2, 0.7);
        auto song = b.text("Song", "Midnight Satellites", 1442, 706, 440, 60, kLiveFont, kDetail, 44, kWhite);
        b.rise(song, 0.6, 0.2);
        auto hashtag = b.text("Hashtag", "#summernights", 1442, 772, 440, 60, kLiveFont, kDetail, 44, kHaze);
        b.rise(hashtag, 0.68, 0.2);
        auto bar = b.box("Message Band", 0, 845, 1920, 235, kHot);
        b.wipe(bar, 0.35, 0.05, Dir::Left, 0.6);
        auto message = b.text("Message", "Text your song requests to 55 55 55", 38, 962, 1844, 150, kLiveFont, kPoster, 124, kNight, Left, -1.0);
        b.rise(message, 0.7, 0.2, 0.6);
        break;
    }
    }
}

void build_seminars(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1701:
    case 1702: {
        const bool chair = id == 1702;
        hold_at(t, 8.0, 3.0);
        /* The chair strap mirrors the speaker strap for the right side. */
        const Align side = chair ? Right : Left;
        const Dir from = chair ? Dir::Right : Dir::Left;
        const double left = chair ? 764 : 96, x = chair ? 1784 : 136;
        auto plate = b.box("Name Plate", left, 784, 1060, 148, kSemPaper);
        b.wipe(plate, 0.0, 0.08, from, 0.5);
        auto strip = b.box("Talk Strip", left, 932, 1060, 64, kSemNavy);
        b.wipe(strip, 0.15, 0.0, from, 0.5);
        auto name = b.text("Name", main, x, 834, 980, 80, kSerif, "Regular", 60, kSemNavy, side);
        b.rise(name, 0.3, 0.2);
        auto affiliation = b.text("Affiliation", chair ? "Dean, School of Engineering" : "Associate Professor, University of Crete",
                                  x, 895, 980, 46, kSans, "Regular", 33, kSemGrey, side);
        b.rise(affiliation, 0.4, 0.15);
        auto talk = b.text(chair ? "Session" : "Talk Title", chair ? "Chairs the morning session" : "Data-driven public health",
                           x, 963, 980, 48, kSans, "Semibold", 33, kWhite, side);
        b.rise(talk, 0.5, 0.1);
        break;
    }
    case 1703: {
        hold_at(t, 9.0, 3.5);
        flat(b, kSemPaper);
        auto block = b.box("Side Block", 0, 0, 600, 1080, kSemNavy);
        b.slide(block, Dir::Left, 0.0, 0.1, 600, 0.65);
        auto kind = label(b.text("Kind", "One-day seminar", 96, 116, 470, 56, kSans, "Semibold", 40, kWhite));
        b.rise(kind, 0.45, 0.2);
        auto date = b.text("Date", "Thursday 18 March 2027", 94, 840, 470, 200, kSerif, "Regular", 60, kWhite);
        date->align_v = 2;
        Builder::wrap(*date, -4);
        b.rise(date, 0.5, 0.2);
        auto venue = b.text("Venue", "Main Auditorium, Heraklion", 96, 984, 470, 56, kSans, "Regular", 34, kSemMist);
        b.rise(venue, 0.6, 0.2);
        auto title = b.text("Seminar Title", main, 690, 440, 1130, 620, kSerif, "Regular", 144, kSemNavy, Left, -2.0);
        Builder::wrap(*title, -10);
        b.rise(title, 0.4, 0.25, 0.8);
        auto rule = b.box("Rule", 696, 904, 1128, 2, kSemNavy);
        b.wipe(rule, 0.6, 0.15, Dir::Left, 0.8);
        auto organiser = b.text("Organiser", "Institute of Applied Research", 696, 984, 1128, 56, kSans, "Regular", 40, kSemGrey);
        b.rise(organiser, 0.7, 0.2);
        break;
    }
    case 1704: {
        hold_at(t, 12.0, 4.0);
        flat(b, kSemPaper);
        auto block = b.box("Side Block", 0, 0, 600, 1080, kSemNavy);
        b.slide(block, Dir::Left, 0.0, 0.1, 600, 0.65);
        auto heading = b.text("Heading", main, 92, 142, 480, 130, kSerif, "Regular", 86, kWhite, Left, -1.0);
        b.rise(heading, 0.45, 0.2);
        auto day = b.text("Day", "Thursday 18 March", 96, 984, 470, 56, kSans, "Regular", 36, kSemMist);
        b.rise(day, 0.55, 0.2);
        const char *times[5] = {"09:30", "10:00", "11:00", "11:30", "13:00"};
        const char *sessions[5] = {"Registration and welcome", "Health data in practice",
                                   "Coffee break", "Privacy by design", "Workshops and closing remarks"};
        const char *people[5] = {"Organising committee", "Keynote, Prof. Eleni Markaki", "Foyer, first floor", "Panel, chaired by Dr. Nikos Pappas", "All speakers"};
        for (int i = 0; i < 5; ++i) {
            const double top = 60 + i * 192, delay = 0.4 + i * 0.09;
            auto when = b.text(numbered("Time", i), times[i], 690, top + 74, 210, 72, kSans, "Semibold", 52, kSemOrange);
            b.rise(when, delay, 0.15);
            auto what = b.text(numbered("Session", i), sessions[i], 920, top + 70, 910, 76, kSerif, "Regular", 56, kSemNavy);
            b.rise(what, delay + 0.05, 0.15);
            auto who = b.text(numbered("Speaker", i), people[i], 922, top + 128, 910, 48, kSans, "Regular", 34, kSemGrey);
            b.rise(who, delay + 0.1, 0.15);
            if (i < 4) {
                auto line = b.box(numbered("Line", i), 696, top + 184, 1128, 2, kSemLine);
                b.wipe(line, delay + 0.05, 0.1, Dir::Left, 0.6);
            }
        }
        break;
    }
    case 1705: {
        loop_between(t, 10.0, 2.0, 8.0);
        flat(b, kSemNavy);
        auto kind = label(b.text("Seminar Name", "Applied Research Seminar", 96, 116, 1728, 60, kSans, "Semibold", 42, kWhite));
        b.rise(kind, 0.35, 0.2);
        auto headline = b.text("Headline", main, 86, 752, 1750, 300, kSerif, "Regular", 236, kWhite, Left, -5.0);
        b.rise(headline, 0.4, 0.3, 0.8);
        auto next = b.text("Resume Time", "We resume at 11:30 with the panel on privacy by design", 96, 946, 1728, 64, kSans, "Regular", 44, kSemMist);
        b.rise(next, 0.6, 0.25);
        auto track = b.box("Progress Track", 0, 1056, 1920, 24, 0xFF2A4272);
        b.fade(track, 0.6, 0.2);
        auto fill = b.box("Progress Fill", 0, 1056, 1920, 24, kSemOrange);
        b.fade(fill, 0.6, 0.2);
        /* Keyframes count from the In point: fill the bar over the loop. */
        const double start = t.loop_start - fill->in_time;
        const double end = t.loop_end - fill->in_time;
        keys_scale_x(*fill, {{0.0, 0.0}, {start, 0.0}, {end, 1.0}}, EasingType::Linear);
        break;
    }
    case 1706: {
        hold_at(t, 10.0, 3.5);
        flat(b, kSemPaper);
        auto heading = label(b.text("Heading", "Questions and answers", 96, 116, 1728, 60, kSans, "Semibold", 42, kSemOrange));
        b.rise(heading, 0.3, 0.2);
        auto question = b.text("Question", main, 90, 460, 1640, 560, kSerif, "Regular", 108, kSemNavy, Left, -1.0);
        Builder::wrap(*question, -8);
        b.rise(question, 0.4, 0.2, 0.8);
        auto asker = b.text("Asked By", "Maria, from Athens", 96, 836, 1640, 60, kSans, "Regular", 42, kSemGrey);
        b.rise(asker, 0.65, 0.2);
        auto band = b.box("Prompt Band", 0, 930, 1920, 150, kSemNavy);
        b.wipe(band, 0.15, 0.05, Dir::Left, 0.6);
        auto prompt = b.text("Prompt", "Send your questions at example.org/ask", 96, 1005, 1728, 64, kSans, "Regular", 44, kWhite);
        b.rise(prompt, 0.6, 0.15);
        break;
    }
    case 1707: {
        hold_at(t, 10.0, 3.5);
        flat(b, kSemPaper);
        feed(b, "Window 1 (Slides)", 40, 40, 1328, 747, 0.1, Dir::Left, 0xFFB9C4D6);
        feed(b, "Window 2 (Speaker)", 1384, 40, 496, 279, 0.25, Dir::Right, 0xFFB9C4D6);
        auto name = b.text("Speaker Name", "Prof. Eleni Markaki", 1384, 370, 496, 64, kSerif, "Regular", 46, kSemNavy);
        b.rise(name, 0.55, 0.2);
        auto role = b.text("Speaker Role", "University of Crete", 1385, 422, 496, 48, kSans, "Regular", 34, kSemGrey);
        b.rise(role, 0.62, 0.2);
        auto seminar = label(b.text("Seminar Name", "Applied Research Seminar", 1385, 762, 496, 48, kSans, "Semibold", 34, kSemOrange));
        b.rise(seminar, 0.7, 0.2);
        auto band = b.box("Title Band", 0, 827, 1920, 253, kSemNavy);
        b.wipe(band, 0.35, 0.05, Dir::Left, 0.6);
        auto session = b.text("Session Title", main, 36, 952, 1844, 160, kSerif, "Regular", 108, kWhite, Left, -2.0);
        b.rise(session, 0.65, 0.2, 0.6);
        break;
    }
    case 1708: {
        hold_at(t, 9.0, 3.5);
        flat(b, kSemPaper);
        auto heading = b.text("Heading", main, 92, 156, 700, 96, kSerif, "Regular", 64, kSemNavy);
        b.rise(heading, 0.3, 0.25);
        for (int i = 0; i < 2; ++i) {
            const double delay = 0.4 + i * 0.1;
            auto name = b.text(numbered("Organiser", i), numbered("Organiser", i), 720, 156 + i * 124, 1104, 130, kSerif, "Regular", 104, kSemNavy, Left, -1.0);
            b.rise(name, delay, 0.2, 0.6);
        }
        auto rule = b.box("Rule", 96, 470, 1728, 2, kSemNavy);
        b.wipe(rule, 0.4, 0.15, Dir::Left, 0.8);
        auto support = label(b.text("Support Heading", "With the support of", 92, 562, 620, 90, kSerif, "Regular", 56, kSemNavy));
        b.rise(support, 0.55, 0.2);
        for (int i = 0; i < 4; ++i) {
            auto name = b.text(numbered("Partner", i), numbered("Partner", i), 724 + (i % 2) * 560, 562 + (i / 2) * 110, 520, 84, kSans, "Regular", 56, kSemGrey);
            b.rise(name, 0.6 + i * 0.07, 0.2);
        }
        auto footer = b.text("Footer", "seminar.example.org", 96, 984, 1200, 56, kSans, "Regular", 40, kSemOrange);
        b.rise(footer, 0.9, 0.2);
        break;
    }
    }
}

} // namespace fxm::templates::kit
