#include "builtin-templates-kit.h"

/* Live Events (concerts, festivals, award shows) and Seminars (one-day
 * conferences, academic and professional seminars). */
namespace fxm::templates::kit {

namespace {

using Dir = LayerTransitionDirection;

/* ── Live Events palette ─────────────────────────────────────────── */
constexpr const char *kLiveFont = "Bahnschrift";
constexpr const char *kLiveDisplay = "Segoe UI";
constexpr uint32_t kNight = 0xFF0C0714;
constexpr uint32_t kNightSoft = 0xFF1E1233;
constexpr uint32_t kHot = 0xFFFF2E88;
constexpr uint32_t kAmber = 0xFFFFB627;
constexpr uint32_t kPurple = 0xFF8A3FFC;
constexpr uint32_t kHaze = 0xFFD9C8F5;

void live_backdrop(Builder &b)
{
    auto background = b.rect("Background", 960, 540, 1920, 1080, kNight);
    b.fade(background, 0.0, 0.0, 0.4);
    auto glow = b.ellipse("Magenta Glow", 1700, 120, 900, 0x55FF2E88);
    b.pop(glow, 0.1, 0.1, 0.9);
    auto purple = b.ellipse("Purple Glow", 160, 1000, 760, 0x558A3FFC);
    b.pop(purple, 0.2, 0.1, 0.9);
    auto line = b.rect("Amber Line", 960, 1072, 1920, 16, kAmber);
    b.wipe(line, 0.3, 0.05, Dir::Left, 0.7);
}

/* ── Seminars palette ────────────────────────────────────────────── */
constexpr const char *kSerif = "Georgia";
constexpr const char *kSans = "Segoe UI";
constexpr uint32_t kSemNavy = 0xFF15294D;
constexpr uint32_t kSemNavySoft = 0xFF223C6B;
constexpr uint32_t kSemOrange = 0xFFEF7D3C;
constexpr uint32_t kSemPaper = 0xFFF6F4EF;
constexpr uint32_t kSemInk = 0xFF1B2433;
constexpr uint32_t kSemGrey = 0xFF5D6675;
constexpr uint32_t kSemLine = 0xFFD9DDE4;
constexpr uint32_t kSemMist = 0xFFC3CEE2;

void paper_backdrop(Builder &b)
{
    auto background = b.rect("Background", 960, 540, 1920, 1080, kSemPaper);
    b.wipe(background, 0.0, 0.0, Dir::Up, 0.6);
}

} // namespace

void build_live_events(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1601: {
        hold_at(t, 8.0, 3.0);
        auto bar = b.rect("Magenta Bar", 106, 880, 12, 170, kHot, 0.0, 0.0, 0.5);
        b.wipe(bar, 0.0, 0.0, Dir::Up, 0.35);
        auto chip = label(b.hug("Chip", "NOW ON STAGE", 150, 790, 36, kLiveFont, "Bold", 22, kNight, Left, 4.0));
        Builder::plate(*chip, kAmber, 16, 3, 4);
        b.slide(chip, Dir::Up, 0.45, 0.15, 24);
        auto name = b.hug("Artist", main, 150, 866, 92, kLiveDisplay, "Black", 66, kWhite, Left, 0.5);
        Builder::plate(*name, kNight, 28, 4, 4);
        b.wipe(name, 0.15, 0.1);
        auto detail = b.hug("Stage and Time", "Main Stage  |  21:30", 150, 948, 46, kLiveFont, "SemiBold", 28, kWhite, Left, 1.0);
        Builder::plate(*detail, kHot, 28, 4, 4);
        b.wipe(detail, 0.3, 0.05);
        break;
    }
    case 1602: {
        hold_at(t, 7.0, 2.5);
        b.meter(1792, 102, 5, 8, 6, 40, kHot, 0.0, 0.0, false);
        auto caption = label(b.hug("Caption", "NOW PLAYING", 1740, 84, 30, kLiveFont, "Bold", 20, kAmber, Right, 4.0));
        Builder::shadow(*caption);
        b.slide(caption, Dir::Right, 0.1, 0.1, 40);
        auto song = b.hug("Song", main, 1820, 140, 60, kLiveDisplay, "Black", 38, kWhite, Right, 0.0, 900);
        Builder::plate(*song, kNight, 22, 4, 6);
        b.slide(song, Dir::Right, 0.2, 0.1, 60);
        auto artist = b.hug("Artist", "Nova & The Echoes", 1820, 198, 40, kLiveFont, "SemiBold", 26, kWhite, Right, 1.0, 900);
        Builder::plate(*artist, kHot, 22, 3, 6);
        b.slide(artist, Dir::Right, 0.32, 0.05, 60);
        break;
    }
    case 1603: {
        loop_between(t, 10.0, 2.0, 8.0);
        live_backdrop(b);
        auto event = b.text("Event Name", "SUMMER NIGHTS LIVE", 960, 330, 1400, 44, kLiveFont, "Bold", 30, kAmber, Center, 10.0);
        b.slide(event, Dir::Up, 0.35, 0.2, 30);
        auto headline = b.text("Headline", main, 960, 465, 1700, 150, kLiveDisplay, "Black", 112, kWhite, Center);
        Builder::shadow(*headline);
        b.slide(headline, Dir::Down, 0.45, 0.35, 40, 0.7);
        auto detail = b.text("Details", "Doors 20:00  |  Show 21:00  |  Arena Stage", 960, 590, 1500, 56, kLiveFont, "Regular", 36, kHaze, Center, 1.0);
        b.fade(detail, 0.7, 0.3);
        b.meter(960, 900, 31, 14, 10, 150, kHot, 0.8, 0.2, true);
        break;
    }
    case 1604: {
        hold_at(t, 12.0, 4.0);
        live_backdrop(b);
        auto heading = b.text("Heading", main, 160, 170, 1300, 110, kLiveDisplay, "Black", 84, kWhite);
        b.slide(heading, Dir::Left, 0.25, 0.2, 60);
        const char *times[5] = {"20:30", "21:30", "22:45", "23:30", "00:30"};
        const char *acts[5] = {"Lights Over Water", "Nova & The Echoes", "The Midnight Choir", "DJ Solace", "Closing set"};
        const char *stages[5] = {"Garden Stage", "Main Stage", "Main Stage", "Club Tent", "Main Stage"};
        for (int i = 0; i < 5; ++i) {
            const double y = 330 + i * 140;
            const double delay = 0.45 + i * 0.12;
            const bool now = i == 1;
            const std::string n = std::to_string(i + 1);
            auto row = b.rect("Row " + n, 960, y, 1600, 116, now ? kHot : kNightSoft, 12.0);
            b.slide(row, Dir::Right, delay, 0.1, 140);
            auto when = b.text("Time " + n, times[i], 210, y, 200, 60, kLiveFont, "Bold", 44, now ? kNight : kAmber);
            b.slide(when, Dir::Right, delay + 0.05, 0.15, 140);
            auto act = b.text("Act " + n, acts[i], 440, y, 960, 64, kLiveDisplay, "Black", 44, kWhite);
            b.slide(act, Dir::Right, delay + 0.1, 0.15, 140);
            auto stage = b.text("Stage " + n, stages[i], 1730, y, 320, 50, kLiveFont, "SemiBold", 30, now ? kWhite : kHaze, Right, 1.0);
            b.slide(stage, Dir::Right, delay + 0.14, 0.15, 140);
        }
        break;
    }
    case 1605: {
        hold_at(t, 9.0, 3.5);
        auto bar = b.rect("Award Bar", 960, 930, 1920, 210, 0xF20C0714);
        b.wipe(bar, 0.0, 0.0, Dir::Left, 0.55);
        auto rule = b.rect("Gold Rule", 960, 826, 1920, 6, kAmber);
        b.wipe(rule, 0.15, 0.05, Dir::Left, 0.6);
        auto tag = b.hug("Status", "NOMINEE", 140, 878, 38, kLiveFont, "Bold", 24, kNight, Left, 5.0);
        Builder::plate(*tag, kAmber, 18, 3, 4);
        b.pop(tag, 0.4, 0.15);
        auto name = b.text("Name", main, 140, 950, 1180, 84, kLiveDisplay, "Black", 64, kWhite);
        b.slide(name, Dir::Down, 0.45, 0.2, 30);
        auto category = b.text("Category", "Best New Artist", 140, 1012, 1180, 44, kLiveFont, "SemiBold", 30, kHaze, Left, 1.0);
        b.fade(category, 0.65, 0.15);
        auto show = label(b.text("Show Name", "MUSIC AWARDS 2027", 1790, 950, 520, 50, kLiveFont, "Bold", 32, kAmber, Right, 6.0));
        b.fade(show, 0.6, 0.15);
        break;
    }
    case 1606: {
        hold_at(t, 7.0, 2.5);
        auto live = b.rect("Live Box", 80, 100, 150, 64, kHot, 6.0, 0.0, 0.5);
        b.pop(live, 0.0, 0.0, 0.4);
        auto dot = b.ellipse("Live Dot", 110, 100, 16, kWhite);
        b.fade(dot, 0.25, 0.1, 0.3);
        auto word = label(b.text("Live Label", "LIVE", 128, 100, 90, 48, kLiveFont, "Bold", 34, kWhite, Left, 2.0));
        b.fade(word, 0.2, 0.1, 0.3);
        auto event = b.hug("Event Name", main, 252, 100, 64, kLiveFont, "Bold", 32, kWhite, Left, 3.0, 900);
        Builder::plate(*event, kNight, 24, 0, 6);
        b.wipe(event, 0.3, 0.15);
        break;
    }
    case 1607: {
        hold_at(t, 10.0, 3.5);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kNight);
        b.fade(background, 0.0, 0.0, 0.4);
        window(b, "Window 1 (Stage Camera)", 720, 470, 1360, 765, kHot, 0.15, Dir::Left, 6.0);
        auto event = label(b.text("Event Name", "SUMMER NIGHTS LIVE", 1460, 190, 400, 40, kLiveFont, "Bold", 24, kAmber, Left, 5.0));
        b.fade(event, 0.5, 0.2);
        auto artist = b.text("Artist", main, 1460, 300, 400, 160, kLiveDisplay, "Black", 54, kWhite);
        Builder::wrap(*artist);
        b.slide(artist, Dir::Right, 0.6, 0.2, 40);
        auto song = b.text("Song", "Song title", 1460, 420, 400, 44, kLiveFont, "SemiBold", 30, kHaze);
        b.slide(song, Dir::Right, 0.7, 0.2, 40);
        auto hashtag = b.hug("Hashtag", "#SUMMERNIGHTS", 1460, 760, 56, kLiveFont, "Bold", 30, kNight, Left, 1.0, 400);
        Builder::plate(*hashtag, kAmber, 18, 2, 6);
        b.pop(hashtag, 0.9, 0.15);
        auto bar = b.rect("Message Bar", 960, 966, 1840, 100, kNightSoft, 10.0);
        b.wipe(bar, 0.5, 0.05);
        auto accent = b.rect("Message Accent", 52, 966, 10, 60, kHot);
        b.wipe(accent, 0.75, 0.1, Dir::Down, 0.35);
        auto message = b.text("Message", "Text your song requests to 55 55 55", 84, 966, 1750, 64, kLiveFont, "SemiBold", 40, kWhite);
        b.slide(message, Dir::Down, 0.8, 0.2, 22, 0.5);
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
        const double x = chair ? 1810 : 150;
        auto bar = b.rect("Orange Bar", chair ? 1856 : 110, 896, 12, 162, kSemOrange, 0.0, chair ? 1.0 : 0.0, 0.5);
        b.wipe(bar, 0.0, 0.0, Dir::Up, 0.35);
        auto tag = label(b.hug("Role Tag", chair ? "SESSION CHAIR" : "SPEAKER", x, 800, 34, kSans, "Semibold", 20, kWhite, side, 4.0));
        Builder::plate(*tag, kSemOrange, 14, 2, 2);
        b.slide(tag, Dir::Up, 0.45, 0.15, 20);
        auto name = b.hug("Name", main, x, 866, 80, kSerif, "Bold", 50, kSemNavy, side);
        Builder::plate(*name, kSemPaper, 28, 4);
        b.wipe(name, 0.15, 0.1, chair ? Dir::Right : Dir::Left);
        auto affiliation = b.hug("Affiliation", chair ? "Dean, School of Engineering" : "Associate Professor, University of Crete",
                                 x, 940, 50, kSans, "Regular", 28, kWhite, side);
        Builder::plate(*affiliation, kSemNavy, 28, 4);
        b.wipe(affiliation, 0.3, 0.05, chair ? Dir::Right : Dir::Left);
        if (!chair) {
            auto talk = b.hug("Talk Title", "Data-driven public health", x, 1000, 40, kSans, "Semibold", 23, kSemNavy, side);
            Builder::plate(*talk, kSemMist, 28, 3);
            b.wipe(talk, 0.42, 0.0);
        }
        break;
    }
    case 1703: {
        hold_at(t, 9.0, 3.5);
        paper_backdrop(b);
        auto block = b.rect("Side Block", 0, 540, 640, 1080, kSemNavy, 0.0, 0.0, 0.5);
        b.slide(block, Dir::Left, 0.15, 0.1, 640, 0.65);
        auto kind = label(b.text("Kind", "ONE-DAY SEMINAR", 90, 300, 500, 40, kSans, "Semibold", 24, kSemOrange, Left, 5.0));
        b.fade(kind, 0.6, 0.2);
        auto date = b.text("Date", "Thursday 18 March 2027", 90, 410, 480, 140, kSerif, "Bold", 50, kWhite);
        Builder::wrap(*date);
        b.slide(date, Dir::Left, 0.65, 0.2, 40);
        auto venue = b.text("Venue", "Main Auditorium, Heraklion", 90, 540, 480, 90, kSans, "Regular", 28, kSemMist);
        Builder::wrap(*venue);
        b.fade(venue, 0.8, 0.2);
        auto title = b.text("Seminar Title", main, 760, 470, 1040, 330, kSerif, "Bold", 78, kSemNavy);
        Builder::wrap(*title);
        b.slide(title, Dir::Down, 0.5, 0.3, 36, 0.75);
        auto rule = b.rect("Orange Rule", 760, 680, 180, 8, kSemOrange, 0.0, 0.0, 0.5);
        b.wipe(rule, 0.8, 0.15);
        auto organiser = b.text("Organiser", "Organised by the Institute of Applied Research", 760, 750, 1040, 50, kSans, "Regular", 32, kSemGrey);
        b.fade(organiser, 0.95, 0.2);
        break;
    }
    case 1704: {
        hold_at(t, 12.0, 4.0);
        paper_backdrop(b);
        auto band = b.rect("Header Band", 960, 110, 1920, 220, kSemNavy);
        b.wipe(band, 0.1, 0.1, Dir::Down, 0.55);
        auto heading = b.text("Heading", main, 160, 120, 1500, 100, kSerif, "Bold", 66, kWhite);
        b.slide(heading, Dir::Left, 0.35, 0.2, 50);
        const char *times[5] = {"09:30", "10:00", "11:00", "11:30", "13:00"};
        const char *sessions[5] = {"Registration and welcome", "Keynote: health data in practice",
                                   "Coffee break", "Panel: privacy by design", "Workshops and closing remarks"};
        const char *people[5] = {"Organising committee", "Prof. Eleni Markaki", "", "Chair: Dr. Nikos Pappas", "All speakers"};
        for (int i = 0; i < 5; ++i) {
            const double y = 330 + i * 140;
            const double delay = 0.5 + i * 0.12;
            const std::string n = std::to_string(i + 1);
            auto when = b.text("Time " + n, times[i], 160, y - 14, 200, 56, kSans, "Bold", 40, kSemOrange);
            b.slide(when, Dir::Right, delay, 0.15, 80);
            auto what = b.text("Session " + n, sessions[i], 400, y - 22, 1360, 56, kSerif, "Bold", 40, kSemInk);
            b.slide(what, Dir::Right, delay + 0.05, 0.15, 80);
            auto who = b.text("Speaker " + n, people[i], 400, y + 28, 1360, 40, kSans, "Regular", 27, kSemGrey);
            b.slide(who, Dir::Right, delay + 0.1, 0.15, 80);
            auto line = b.rect("Line " + n, 160, y + 66, 1600, 2, kSemLine, 0.0, 0.0, 0.5);
            b.wipe(line, delay + 0.1, 0.1);
        }
        break;
    }
    case 1705: {
        loop_between(t, 10.0, 2.0, 8.0);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kSemNavy);
        b.fade(background, 0.0, 0.0, 0.45);
        auto kind = label(b.text("Seminar Name", "APPLIED RESEARCH SEMINAR 2027", 960, 330, 1500, 40, kSans, "Semibold", 26, kSemOrange, Center, 6.0));
        b.slide(kind, Dir::Up, 0.35, 0.2, 30);
        auto headline = b.text("Headline", main, 960, 470, 1600, 150, kSerif, "Bold", 112, kWhite, Center);
        b.slide(headline, Dir::Down, 0.45, 0.35, 40, 0.7);
        auto next = b.text("Resume Time", "We resume at 11:30 with the panel on privacy by design", 960, 600, 1500, 56, kSans, "Regular", 34, kSemMist, Center);
        b.fade(next, 0.7, 0.3);
        auto track = b.rect("Progress Track", 560, 760, 800, 8, kSemNavySoft, 4.0, 0.0, 0.5);
        b.fade(track, 0.8, 0.2);
        auto fill = b.rect("Progress Fill", 560, 760, 800, 8, kSemOrange, 4.0, 0.0, 0.5);
        b.fade(fill, 0.8, 0.2);
        /* Keyframes count from the In point: fill the bar over the loop. */
        const double start = t.loop_start - fill->in_time;
        const double end = t.loop_end - fill->in_time;
        keys_scale_x(*fill, {{0.0, 0.0}, {start, 0.0}, {end, 1.0}}, EasingType::Linear);
        break;
    }
    case 1706: {
        hold_at(t, 10.0, 3.5);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kSemNavy);
        b.fade(background, 0.0, 0.0, 0.45);
        auto heading = label(b.text("Heading", "QUESTIONS & ANSWERS", 960, 200, 1400, 50, kSans, "Semibold", 32, kSemOrange, Center, 8.0));
        b.slide(heading, Dir::Up, 0.3, 0.2, 30);
        auto card = b.rect("Question Card", 960, 500, 1440, 400, kSemPaper, 18.0);
        b.pop(card, 0.4, 0.1, 0.5);
        auto mark = b.rect("Card Accent", 240, 500, 10, 260, kSemOrange, 5.0);
        b.wipe(mark, 0.65, 0.1, Dir::Down, 0.4);
        auto question = b.text("Question", main, 290, 470, 1340, 260, kSerif, "Bold", 52, kSemInk);
        Builder::wrap(*question);
        b.slide(question, Dir::Down, 0.6, 0.2, 24);
        auto asker = b.text("Asked By", "Asked by Maria, Athens", 290, 640, 1340, 44, kSans, "Regular", 28, kSemGrey);
        b.fade(asker, 0.8, 0.2);
        auto prompt = b.text("Prompt", "Send your questions at example.org/ask", 960, 860, 1400, 50, kSans, "Regular", 32, kSemMist, Center);
        b.fade(prompt, 0.95, 0.2);
        break;
    }
    case 1707: {
        hold_at(t, 10.0, 3.5);
        paper_backdrop(b);
        window(b, "Window 1 (Slides)", 696, 468, 1296, 729, kSemNavy, 0.15, Dir::Left);
        window(b, "Window 2 (Speaker)", 1636, 244, 498, 280, kSemOrange, 0.35, Dir::Right);
        auto name = b.text("Speaker Name", "Prof. Eleni Markaki", 1390, 438, 496, 50, kSerif, "Bold", 34, kSemNavy);
        b.slide(name, Dir::Right, 0.65, 0.2, 40);
        auto role = b.text("Speaker Role", "University of Crete", 1390, 486, 496, 38, kSans, "Regular", 25, kSemGrey);
        b.slide(role, Dir::Right, 0.72, 0.2, 40);
        auto seminar = label(b.text("Seminar Name", "APPLIED RESEARCH SEMINAR", 1390, 770, 496, 40, kSans, "Semibold", 22, kSemOrange, Left, 4.0));
        b.fade(seminar, 0.85, 0.2);
        auto bar = b.rect("Title Bar", 960, 964, 1824, 108, kSemNavy, 6.0);
        b.wipe(bar, 0.5, 0.05);
        auto session = b.text("Session Title", main, 92, 964, 1740, 72, kSerif, "Bold", 44, kWhite);
        b.slide(session, Dir::Down, 0.8, 0.2, 22, 0.5);
        break;
    }
    case 1708: {
        hold_at(t, 9.0, 3.5);
        paper_backdrop(b);
        auto heading = b.text("Heading", main, 960, 190, 1600, 90, kSerif, "Bold", 60, kSemNavy, Center);
        b.slide(heading, Dir::Down, 0.3, 0.25, 30);
        for (int i = 0; i < 2; ++i) {
            const double x = 690 + i * 540;
            const double delay = 0.5 + i * 0.12;
            auto card = b.rect("Organiser Card " + std::to_string(i + 1), x, 400, 500, 220, kWhite, 14.0);
            b.pop(card, delay, 0.1);
            auto name = b.text("Organiser " + std::to_string(i + 1), "ORGANISER " + std::to_string(i + 1), x, 400, 440, 70, kSans, "Bold", 36, kSemNavy, Center, 2.0);
            b.fade(name, delay + 0.2, 0.15, 0.4);
        }
        auto support = label(b.text("Support Heading", "WITH THE SUPPORT OF", 960, 610, 1400, 40, kSans, "Semibold", 24, kSemOrange, Center, 6.0));
        b.fade(support, 0.8, 0.2);
        for (int i = 0; i < 4; ++i) {
            const double x = 420 + i * 360;
            const double delay = 0.9 + i * 0.1;
            auto card = b.rect("Partner Card " + std::to_string(i + 1), x, 780, 320, 160, kWhite, 12.0);
            b.pop(card, delay, 0.1);
            auto name = b.text("Partner " + std::to_string(i + 1), "PARTNER " + std::to_string(i + 1), x, 780, 280, 56, kSans, "Bold", 28, kSemGrey, Center, 2.0);
            b.fade(name, delay + 0.2, 0.15, 0.4);
        }
        auto footer = b.text("Footer", "seminar.example.org", 960, 960, 1200, 44, kSans, "Regular", 28, kSemGrey, Center, 1.0);
        b.fade(footer, 1.3, 0.2);
        break;
    }
    }
}

} // namespace fxm::templates::kit
