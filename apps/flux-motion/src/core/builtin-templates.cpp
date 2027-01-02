#include "builtin-templates.h"
#include "builtin-templates-kit.h"

#include "asset-path-provider.h"
#include "title-rich-text.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>

#include <algorithm>
#include <cmath>

namespace fxm::templates {

const std::vector<BuiltinTemplate> &builtin_templates()
{
    static const std::vector<BuiltinTemplate> entries{
        {1101, "Minimal", "Minimal", "Lower Thirds", "Minimal Lower Third",
         "Name and role under a gold hairline.", "Alex Morgan", "minimal-lower-third.fxmt"},
        {1102, "Minimal", "Minimal", "Titles", "Minimal Title",
         "Large title and subtitle at the foot of the picture.", "Quiet Confidence", "minimal-title.fxmt"},
        {1103, "Minimal", "Minimal", "Chapters", "Minimal Chapter",
         "Numbered chapter marker for the top left corner.", "The Beginning", "minimal-chapter.fxmt"},
        {1104, "Minimal", "Minimal", "Quotes", "Minimal Quote",
         "Large quotation with its source.", "Simplicity is the final form of clarity.", "minimal-quote.fxmt"},
        {1105, "Minimal", "Minimal", "Social", "Minimal Handle",
         "Discreet social handle for the bottom right corner.", "@yourhandle", "minimal-handle.fxmt"},
        {1106, "Minimal", "Minimal", "Full Screen", "Minimal End Card",
         "Light full-screen closing card.", "Thank you", "minimal-end-card.fxmt"},

        {1201, "Broadcast", "Television", "Lower Thirds", "Broadcast Name",
         "Name and role on a band from the edge of the frame.", "Maria Papadopoulou", "broadcast-name.fxmt"},
        {1202, "Broadcast", "Television", "Breaking News", "Broadcast Breaking News",
         "Breaking tag, full-width headline bar and detail line.", "Major story develops in the capital", "broadcast-breaking.fxmt"},
        {1203, "Broadcast", "Television", "Location", "Broadcast Live Location",
         "Live tag with the place, for the top left corner.", "Athens", "broadcast-live.fxmt"},
        {1204, "Broadcast", "Television", "Rundown", "Broadcast Coming Up",
         "Side panel listing the next three segments.", "Markets after the vote", "broadcast-coming-up.fxmt"},
        {1205, "Broadcast", "Television", "Full Screen", "Broadcast Headline Screen",
         "Full-screen bulletin with headline and summary.", "Election night", "broadcast-headline-screen.fxmt"},
        {1206, "Broadcast", "Television", "Bugs", "Broadcast Programme Bug",
         "Programme name bug for the top right corner.", "Evening Report", "broadcast-bug.fxmt"},

        {1301, "Podcast", "Podcast", "Lower Thirds", "Podcast Host",
         "Host's name and role on coral.", "Nikos Georgiou", "podcast-host-card.fxmt"},
        {1302, "Podcast", "Podcast", "Lower Thirds", "Podcast Guest",
         "Guest's name and role on mint.", "Eleni Dimou", "podcast-guest-card.fxmt"},
        {1303, "Podcast", "Podcast", "Openers", "Podcast Episode Opener",
         "Full-screen episode opener with a large episode number.", "Stories After Midnight", "podcast-opener.fxmt"},
        {1304, "Podcast", "Podcast", "Topics", "Podcast Topic",
         "Discussion topic card for chapter changes.", "Can creativity be taught?", "podcast-topic.fxmt"},
        {1305, "Podcast", "Podcast", "Social", "Podcast Follow",
         "Follow prompt for the lower left corner.", "@yourpodcast", "podcast-follow.fxmt"},
        {1306, "Podcast", "Podcast", "Full Screen", "Podcast Break",
         "Looping intermission screen with an animated level meter.", "Back in a moment", "podcast-break.fxmt"},

        {1401, "TV Panel", "Television", "Panels", "Panel Two-Way",
         "Two live windows with name straps and a topic bar. Assign an OBS scene to each window.", "The day after the vote", "panel-two-way.fxmt"},
        {1402, "TV Panel", "Television", "Panels", "Panel Three-Way",
         "Three live windows under a headline. Assign an OBS scene to each window.", "What happens to prices now?", "panel-three-way.fxmt"},
        {1403, "TV Panel", "Television", "Panels", "Panel Four-Way",
         "Four live windows in a grid with names inside each window.", "Election debate", "panel-four-way.fxmt"},
        {1404, "TV Panel", "Television", "Panels", "Panel Studio and Guests",
         "Large studio window with two stacked guest windows.", "Inside the new budget", "panel-studio-guests.fxmt"},
        {1405, "TV Panel", "Television", "Presentation", "Panel Screen Share",
         "Large content window with a presenter window and notes.", "How the numbers add up", "panel-screen-share.fxmt"},
        {1406, "TV Panel", "Television", "Presentation", "Panel Picture in Picture",
         "Full-frame feed with an inset window, location and caption.", "Reporting from the port", "panel-picture-in-picture.fxmt"},

        {1501, "Events", "Events", "Lower Thirds", "Event Speaker",
         "Speaker's name and role beside a tile of the event.", "Dr. Katerina Vlachou", "event-speaker.fxmt"},
        {1502, "Events", "Events", "Sessions", "Event Session Title",
         "Full-screen session card with time and room.", "Designing cities people want to live in", "event-session-title.fxmt"},
        {1503, "Events", "Events", "Sessions", "Event Agenda",
         "Four-row programme for the day.", "Today's programme", "event-agenda.fxmt"},
        {1504, "Events", "Events", "Holding Screens", "Event Starting Soon",
         "Looping holding screen with turning tiles.", "We are starting soon", "event-starting-soon.fxmt"},
        {1505, "Events", "Events", "Presentation", "Event Slides and Speaker",
         "Slides and speaker camera side by side. Assign an OBS scene to each window.", "Keynote: the next ten years", "event-slides-speaker.fxmt"},
        {1506, "Events", "Events", "Holding Screens", "Event Sponsors",
         "Thank-you screen with four partners on one sheet.", "Thank you to our partners", "event-sponsors.fxmt"},
        {1507, "Events", "Events", "Bugs", "Event Hashtag",
         "Event hashtag and Wi-Fi details for the top right corner.", "#summit2027", "event-hashtag.fxmt"},

        {1601, "Live Events", "Events", "Lower Thirds", "Live Artist",
         "Artist's name and stage in poster type.", "Nova & The Echoes", "live-artist.fxmt"},
        {1602, "Live Events", "Events", "Bugs", "Live Now Playing",
         "Song and artist beside a small level meter, for the top right corner.", "Midnight Satellites", "live-now-playing.fxmt"},
        {1603, "Live Events", "Events", "Holding Screens", "Live Starting Soon",
         "Looping poster with the details running along the bottom.", "The show starts soon", "live-starting-soon.fxmt"},
        {1604, "Live Events", "Events", "Rundown", "Live Line-up",
         "Running order of five acts with the current act highlighted.", "Tonight's line-up", "live-line-up.fxmt"},
        {1605, "Live Events", "Events", "Awards", "Live Award Nominee",
         "Full-width nominee bar with category and show name.", "Ariadne Kosta", "live-award-nominee.fxmt"},
        {1606, "Live Events", "Events", "Bugs", "Live Bug",
         "Live tag with the event name, for the top left corner.", "Summer Nights", "live-bug.fxmt"},
        {1607, "Live Events", "Events", "Presentation", "Live Stage Screen",
         "Stage camera window with artist, song and a message bar. Assign an OBS scene to the window.", "Nova & The Echoes", "live-stage-screen.fxmt"},

        {1701, "Seminars", "Seminars", "Lower Thirds", "Seminar Speaker",
         "Speaker name, affiliation and talk title.", "Prof. Eleni Markaki", "seminar-speaker.fxmt"},
        {1702, "Seminars", "Seminars", "Lower Thirds", "Seminar Chair",
         "Session chair's name for the right side of the frame.", "Dr. Nikos Pappas", "seminar-chair.fxmt"},
        {1703, "Seminars", "Seminars", "Full Screen", "Seminar Welcome",
         "Opening screen with title, date, place and organiser.", "Health Data for Better Care", "seminar-welcome.fxmt"},
        {1704, "Seminars", "Seminars", "Sessions", "Seminar Programme",
         "Five-session programme with times and speakers.", "Programme", "seminar-programme.fxmt"},
        {1705, "Seminars", "Seminars", "Holding Screens", "Seminar Coffee Break",
         "Looping break screen with a progress bar.", "Coffee break", "seminar-coffee-break.fxmt"},
        {1706, "Seminars", "Seminars", "Sessions", "Seminar Q&A",
         "Audience question card with the name of the person asking.", "How do we keep patient data private when it is shared?", "seminar-questions.fxmt"},
        {1707, "Seminars", "Seminars", "Presentation", "Seminar Slides and Speaker",
         "Slides and speaker camera side by side. Assign an OBS scene to each window.", "Keynote: health data in practice", "seminar-slides-speaker.fxmt"},
        {1708, "Seminars", "Seminars", "Full Screen", "Seminar Organisers",
         "Two organisers and four supporters.", "Organised by", "seminar-organisers.fxmt"},

        {1801, "Virtual Sets", "Virtual Sets", "News", "Virtual Newsroom",
         "3D news studio: curved anchor desk, curved LED video wall that can show a scene, a screen before it, two anchor positions and a presenter position. Cameras: Wide, Two-Shot, Anchor 1 Close, Anchor 2 Close, Video Wall.", "NEWS 24", "virtual-newsroom.fxmt"},
        {1802, "Virtual Sets", "Virtual Sets", "Talk", "Virtual Talk Lounge",
         "3D interview lounge: armchairs, coffee table, wooden slat wall and a city view that can show a scene, with host and guest positions. Cameras: Wide, Host Close, Guest Close, Angle Two-Shot.", "THE CONVERSATION", "virtual-talk-lounge.fxmt"},
        {1803, "Virtual Sets", "Virtual Sets", "Events", "Virtual Conference Stage",
         "3D conference stage: lectern, panel table, slides screen and LED columns, with speaker and three panelist positions. Cameras: Wide, Lectern Close, Panel, Slides.", "CITY SUMMIT 2027", "virtual-conference-stage.fxmt"},
        {1804, "Virtual Sets", "Virtual Sets", "News", "Virtual News Studio",
         "Daylight news studio: curved panorama that can show a scene, oak walls, a desk for two anchors and a presenter position beside a live screen. Cameras: Wide, Two-Shot, Anchor 1 Close, Anchor 2 Close, Presenter and Screen.", "MORNING NEWS", "virtual-news-studio.fxmt"},
        {1805, "Virtual Sets", "Virtual Sets", "News", "Virtual News Centre",
         "Evening news studio in front of a working newsroom behind glass: angled desk for two anchors, a header screen and a large screen that can show a scene, with a presenter position beside it. Cameras: Wide, Two-Shot, Anchor 1 Close, Anchor 2 Close, Presenter and Screen.", "EVENING NEWS", "virtual-news-centre.fxmt"},
        {1806, "Virtual Sets", "Virtual Sets", "Current Affairs", "Virtual Current Affairs",
         "Debate studio: horseshoe table for a host and four guests, curved wall that can show a scene, panels lit blue and red, a view of the city at night. Cameras: Wide, Host Close, Guests Left, Guests Right, Table.", "THE DEBATE", "virtual-current-affairs.fxmt"},
        {1807, "Virtual Sets", "Virtual Sets", "Podcast", "Virtual Solo Podcast",
         "Brick den in the evening for one person: plank desk with a studio microphone, records, books and lamps, and an old television that can show a scene. The microphone is a layer of its own. Cameras: Wide, Host Close, Side, Over the Desk.", "The Night Shift", "virtual-solo-podcast.fxmt"},
        {1808, "Virtual Sets", "Virtual Sets", "Podcast", "Virtual Podcast with Guests",
         "Sunny living room with an oak desk for the host and one for each of two guests, every desk with a studio microphone, and a framed screen that can show a scene. For one guest, hide the second guest's desk, chair and microphone. Cameras: Wide, Host Close, Guest 1 Close, Guest 2 Close, Both Guests, Host and Guest 1.", "Good Company", "virtual-guest-podcast.fxmt"},

        {1190, "Minimal", "Minimal", "Stingers", "Minimal Stinger",
         "Plain sheet led by a gold hairline. Use it as an OBS Stinger transition.", "Minimal", "minimal-stinger.fxmt"},
        {1290, "Broadcast", "Television", "Stingers", "Broadcast Stinger",
         "Slanted navy planes with the programme name. Use it as an OBS Stinger transition.", "Evening Report", "broadcast-stinger.fxmt"},
        {1390, "Podcast", "Podcast", "Stingers", "Podcast Stinger",
         "A level meter fills the picture, with the show name. Use it as an OBS Stinger transition.", "The Late Conversation", "podcast-stinger.fxmt"},
        {1490, "TV Panel", "Television", "Stingers", "Panel Stinger",
         "Studio blinds close behind a blue band. Use it as an OBS Stinger transition.", "The Panel", "panel-stinger.fxmt"},
        {1590, "Events", "Events", "Stingers", "Event Stinger",
         "Coloured tiles fill the frame and turn. Use it as an OBS Stinger transition.", "City Summit 2027", "event-stinger.fxmt"},
        {1690, "Live Events", "Events", "Stingers", "Live Stinger",
         "Fast colour slashes with the event name. Use it as an OBS Stinger transition.", "Summer Nights", "live-stinger.fxmt"},
        {1790, "Seminars", "Seminars", "Stingers", "Seminar Stinger",
         "Printed sheets slide up with the seminar name. Use it as an OBS Stinger transition.", "Applied Research Seminar", "seminar-stinger.fxmt"},
        {1890, "Virtual Sets", "Virtual Sets", "Stingers", "Virtual Set Stinger",
         "3D shutter slats turn to cover the frame. Use it between virtual set cameras as an OBS Stinger transition.", "Studio One", "virtual-set-stinger.fxmt"},

        {2101, "Evening News", "News", "Lower Thirds", "Evening News Name",
         "Name and role for anchors, reporters and guests; the strap follows the text.", "Maria Papadopoulou", "evening-news-name.fxmt"},
        {2102, "Evening News", "News", "Headlines", "Evening News Headline",
         "Headline bar with a tag, a running ticker and the time.", "Parliament votes on the new budget", "evening-news-headline.fxmt"},
        {2103, "Evening News", "News", "Presentation", "Evening News Live Link",
         "Studio and reporter side by side over a headline. Assign an OBS scene to each window.", "Ministers meet for a second day", "evening-news-live-link.fxmt"},
        {2104, "Evening News", "News", "Rundown", "Evening News Tonight",
         "Full screen with the four main stories.", "Tonight", "evening-news-tonight.fxmt"},
        {2105, "Evening News", "News", "Presentation", "Evening News Topic Box",
         "Picture and topic beside the anchor's shoulder. Assign an OBS scene to the window.", "The new budget", "evening-news-topic-box.fxmt"},
        {2106, "Evening News", "News", "Bugs", "Evening News Bug",
         "Programme name and time for the top right corner.", "Evening News", "evening-news-bug.fxmt"},
        {2190, "Evening News", "News", "Stingers", "Evening News Stinger",
         "Blue slabs close from both sides under a crimson band. Use it as an OBS Stinger transition.", "Evening News", "evening-news-stinger.fxmt"},

        {2201, "Morning Show", "Magazine", "Lower Thirds", "Morning Show Name",
         "Name and role beside a small sun.", "Nefeli Andreou", "morning-show-name.fxmt"},
        {2202, "Morning Show", "Magazine", "Headlines", "Morning Show Topic",
         "Topic card with the section's name.", "How to read your electricity bill", "morning-show-topic.fxmt"},
        {2203, "Morning Show", "Magazine", "Weather", "Morning Show Weather",
         "The day's weather in four cities.", "Today's weather", "morning-show-weather.fxmt"},
        {2204, "Morning Show", "Magazine", "Rundown", "Morning Show Coming Up",
         "Three items with their times.", "Coming up", "morning-show-coming-up.fxmt"},
        {2205, "Morning Show", "Magazine", "Bugs", "Morning Show Clock",
         "Time and temperature for the top right corner.", "Athens 18°", "morning-show-clock.fxmt"},
        {2206, "Morning Show", "Magazine", "Presentation", "Morning Show Guest Call",
         "Studio and a guest on a call over the topic. Assign an OBS scene to each window.", "Sleeping better in five steps", "morning-show-guest-call.fxmt"},
        {2290, "Morning Show", "Magazine", "Stingers", "Morning Show Stinger",
         "The sun rises, fills the frame and moves on. Use it as an OBS Stinger transition.", "Good morning", "morning-show-stinger.fxmt"},

        {2301, "Debate Night", "Current Affairs", "Lower Thirds", "Debate Speaker",
         "Name and party with the party's colour.", "Alexis Morfis", "debate-speaker.fxmt"},
        {2302, "Debate Night", "Current Affairs", "Headlines", "Debate Question",
         "The question on the table, with its subject.", "How will you bring rents down within two years?", "debate-question.fxmt"},
        {2303, "Debate Night", "Current Affairs", "Scores", "Debate Speaking Time",
         "The time two speakers have used.", "A. Morfis", "debate-speaking-time.fxmt"},
        {2304, "Debate Night", "Current Affairs", "Results", "Debate Poll",
         "Poll with four bars, sample and margin of error. The bars are ordinary layers: set their width to the figure.", "If elections were held today", "debate-poll.fxmt"},
        {2305, "Debate Night", "Current Affairs", "Presentation", "Debate Face to Face",
         "Two speakers side by side over the subject. Assign an OBS scene to each window.", "The economy", "debate-face-to-face.fxmt"},
        {2306, "Debate Night", "Current Affairs", "Holding Screens", "Debate Opening",
         "Looping opening screen with the start time.", "The debate", "debate-opening.fxmt"},
        {2390, "Debate Night", "Current Affairs", "Stingers", "Debate Stinger",
         "Blue and red meet at the middle, then part. Use it as an OBS Stinger transition.", "The debate", "debate-stinger.fxmt"},

        {2401, "Investigation", "Current Affairs", "Lower Thirds", "Investigation Witness",
         "Quiet name and role at the foot of the picture.", "Stelios Karras", "investigation-witness.fxmt"},
        {2402, "Investigation", "Current Affairs", "Location", "Investigation Place and Date",
         "Place, date and time typed line by line.", "Port of Piraeus, gate E7", "investigation-place-date.fxmt"},
        {2403, "Investigation", "Current Affairs", "Quotes", "Investigation Document",
         "A page with struck-out lines and a marked quotation.", "The cargo must not be opened before the ship sails.", "investigation-document.fxmt"},
        {2404, "Investigation", "Current Affairs", "Timeline", "Investigation Timeline",
         "Four dates along a line that draws itself.", "How the case unfolded", "investigation-timeline.fxmt"},
        {2405, "Investigation", "Current Affairs", "Chapters", "Investigation Chapter",
         "Looping chapter title.", "The missing report", "investigation-chapter.fxmt"},
        {2406, "Investigation", "Current Affairs", "Quotes", "Investigation Phone Call",
         "Words of a call with a moving voice meter.", "They told me to sign and to forget what I saw.", "investigation-phone-call.fxmt"},
        {2490, "Investigation", "Current Affairs", "Stingers", "Investigation Stinger",
         "The frame is struck out line by line, then stamped. Use it as an OBS Stinger transition.", "Case file", "investigation-stinger.fxmt"},

        {2501, "Sports Studio", "Sport", "Lower Thirds", "Sports Pundit",
         "Name and role on slanted bars.", "Giorgos Vlachos", "sports-pundit.fxmt"},
        {2502, "Sports Studio", "Sport", "Scores", "Sports Score Bug",
         "Match time, teams and goals for the top left corner.", "ARG", "sports-score-bug.fxmt"},
        {2503, "Sports Studio", "Sport", "Results", "Sports Result",
         "Final score across the lower frame.", "Argonauts", "sports-result.fxmt"},
        {2504, "Sports Studio", "Sport", "Results", "Sports League Table",
         "Six teams with games and points.", "League table", "sports-league-table.fxmt"},
        {2505, "Sports Studio", "Sport", "Results", "Sports Match Statistics",
         "Five statistics of two teams with bars. The bars are ordinary layers: set their width to the figure.", "Match statistics", "sports-match-statistics.fxmt"},
        {2506, "Sports Studio", "Sport", "Rundown", "Sports Fixtures",
         "Four matches with day and time.", "This weekend", "sports-fixtures.fxmt"},
        {2590, "Sports Studio", "Sport", "Stingers", "Sports Stinger",
         "Chevrons race across the frame. Use it as an OBS Stinger transition.", "Match day", "sports-stinger.fxmt"},

        {2601, "Quiz Show", "Entertainment", "Lower Thirds", "Quiz Contestant",
         "Contestant's name and details on a plaque between two wires.", "Katerina Douka", "quiz-contestant.fxmt"},
        {2602, "Quiz Show", "Entertainment", "Questions", "Quiz Question",
         "Question with four answers.", "Which is the second highest mountain in Greece?", "quiz-question.fxmt"},
        {2603, "Quiz Show", "Entertainment", "Questions", "Quiz Right Answer",
         "The same question with answer B marked as right.", "Which is the second highest mountain in Greece?", "quiz-right-answer.fxmt"},
        {2604, "Quiz Show", "Entertainment", "Scores", "Quiz Prize Ladder",
         "Eight prizes with the current step marked.", "Prizes", "quiz-prize-ladder.fxmt"},
        {2605, "Quiz Show", "Entertainment", "Scores", "Quiz Scoreboard",
         "Three players and their points, the leader in gold.", "Katerina", "quiz-scoreboard.fxmt"},
        {2606, "Quiz Show", "Entertainment", "Full Screen", "Quiz Round",
         "Looping title of a round.", "Fast lane", "quiz-round.fxmt"},
        {2690, "Quiz Show", "Entertainment", "Stingers", "Quiz Stinger",
         "Hexagons fill the frame in a wave. Use it as an OBS Stinger transition.", "Quiz night", "quiz-stinger.fxmt"},

        {2701, "Talent Show", "Entertainment", "Lower Thirds", "Talent Performer",
         "Performer's name between two gold lines.", "Ariadne Kosta", "talent-performer.fxmt"},
        {2702, "Talent Show", "Entertainment", "Voting", "Talent Vote",
         "Number to vote for, with the performer's name.", "Ariadne Kosta", "talent-vote.fxmt"},
        {2703, "Talent Show", "Entertainment", "Scores", "Talent Judges",
         "Points of four judges and their total.", "Marina", "talent-judges.fxmt"},
        {2704, "Talent Show", "Entertainment", "Results", "Talent Leaderboard",
         "Five acts by points, the first in gold.", "Tonight's ranking", "talent-leaderboard.fxmt"},
        {2705, "Talent Show", "Entertainment", "Awards", "Talent Winner",
         "Looping winner screen with moving spotlights.", "Ariadne Kosta", "talent-winner.fxmt"},
        {2706, "Talent Show", "Entertainment", "Presentation", "Talent Stage and Backstage",
         "Stage and backstage cameras over the performer's name. Assign an OBS scene to each window.", "Ariadne Kosta", "talent-stage-backstage.fxmt"},
        {2790, "Talent Show", "Entertainment", "Stingers", "Talent Stinger",
         "The curtain closes and opens. Use it as an OBS Stinger transition.", "Centre Stage", "talent-stinger.fxmt"},

        {2801, "Cooking Show", "Lifestyle", "Lower Thirds", "Cooking Chef",
         "Chef's name and restaurant over a checked towel.", "Anna Melissa", "cooking-chef.fxmt"},
        {2802, "Cooking Show", "Lifestyle", "Titles", "Cooking Dish",
         "Name of the dish with time, portions and difficulty.", "Spring pie with feta", "cooking-dish.fxmt"},
        {2803, "Cooking Show", "Lifestyle", "Recipes", "Cooking Ingredients",
         "Recipe card with seven ingredients.", "Ingredients", "cooking-ingredients.fxmt"},
        {2804, "Cooking Show", "Lifestyle", "Recipes", "Cooking Step",
         "Numbered step of the recipe.", "Brush every sheet of filo with olive oil and fold it over the filling.", "cooking-step.fxmt"},
        {2805, "Cooking Show", "Lifestyle", "Recipes", "Cooking Oven Settings",
         "Oven, time and rack on one card.", "Oven", "cooking-oven-settings.fxmt"},
        {2806, "Cooking Show", "Lifestyle", "Presentation", "Cooking Two Cameras",
         "Chef and worktop side by side with the dish. Assign an OBS scene to each window.", "Spring pie with feta", "cooking-two-cameras.fxmt"},
        {2890, "Cooking Show", "Lifestyle", "Stingers", "Cooking Stinger",
         "Tomato, lemon and basil roll across with the show's name. Use it as an OBS Stinger transition.", "Our kitchen", "cooking-stinger.fxmt"},

        {2901, "Gaming", "Gaming", "Lower Thirds", "Gaming Player",
         "Player's name and role beside the team's tag.", "Nightowl", "gaming-player.fxmt"},
        {2902, "Gaming", "Gaming", "Scores", "Gaming Match Score",
         "Rounds, clock and maps won for two teams.", "Phoenix", "gaming-match-score.fxmt"},
        {2903, "Gaming", "Gaming", "Presentation", "Gaming Stream Layout",
         "Game and player's camera with a follower goal. Assign an OBS scene to each window.", "Road to diamond", "gaming-stream-layout.fxmt"},
        {2904, "Gaming", "Gaming", "Holding Screens", "Gaming Starting Soon",
         "Looping holding screen with a loading bar.", "Starting soon", "gaming-starting-soon.fxmt"},
        {2905, "Gaming", "Gaming", "Full Screen", "Gaming Versus",
         "Two players face to face before the match.", "Nightowl", "gaming-versus.fxmt"},
        {2906, "Gaming", "Gaming", "Alerts", "Gaming New Follower",
         "Short alert with a beating heart.", "pixel_panda", "gaming-new-follower.fxmt"},
        {2907, "Gaming", "Gaming", "Results", "Gaming Bracket",
         "Tournament bracket from the quarter-finals to the final.", "Playoffs", "gaming-bracket.fxmt"},
        {2990, "Gaming", "Gaming", "Stingers", "Gaming Stinger",
         "Columns of blocks drop over the frame. Use it as an OBS Stinger transition.", "Game on", "gaming-stinger.fxmt"},

        {3001, "Retro", "Entertainment", "Lower Thirds", "Retro Name",
         "Name and role over stripes that turn out of the picture.", "danae ralli", "retro-name.fxmt"},
        {3002, "Retro", "Entertainment", "Full Screen", "Retro Programme Title",
         "Looping title with four stripes that change colour.", "saturday night", "retro-programme-title.fxmt"},
        {3003, "Retro", "Entertainment", "Music", "Retro Now Playing",
         "Song and artist beside a cassette with turning reels.", "city of lights", "retro-now-playing.fxmt"},
        {3004, "Retro", "Entertainment", "Rundown", "Retro Programme Guide",
         "Five programmes with their times, the current one marked.", "tonight", "retro-programme-guide.fxmt"},
        {3005, "Retro", "Entertainment", "Holding Screens", "Retro Stand By",
         "Test card with colour bars, channel name and clock.", "please stand by", "retro-stand-by.fxmt"},
        {3006, "Retro", "Entertainment", "Presentation", "Retro Two Cameras",
         "Two round-cornered screens over the stripes. Assign an OBS scene to each window.", "records we kept", "retro-two-cameras.fxmt"},
        {3007, "Retro", "Entertainment", "Bugs", "Retro Channel Mark",
         "Channel name with a small striped arch for the corner of the picture.", "channel 5", "retro-channel-mark.fxmt"},
        {3090, "Retro", "Entertainment", "Stingers", "Retro Stinger",
         "Round-headed stripes run across the frame. Use it as an OBS Stinger transition.", "channel 5", "retro-stinger.fxmt"},
    };
    return entries;
}

namespace {

using namespace kit;

constexpr const char *kLine = "SemiCondensed";
constexpr const char *kStrong = "Bold SemiCondensed";
constexpr const char *kTight = "Bold Condensed";

/* ── Minimal: type on the picture, one gold hairline ─────────────── */
void build_minimal(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1101: {
        hold_at(t, 7.0, 3.0);
        foot(b, 640);
        auto line = b.box("Hairline", 96, 852, 1728, 2, kMinimalAccent);
        b.wipe(line, 0.0, 0.0, Dir::Left, 0.9);
        auto name = b.text("Name", main, 96, 904, 1728, 84, kMinimalFont, "Semibold", 64, kWhite);
        b.rise(name, 0.25, 0.2);
        auto role = b.text("Role", "Creative Director", 96, 970, 1728, 50, kMinimalFont, "Regular", 36, kGrey);
        b.rise(role, 0.35, 0.15);
        break;
    }
    case 1102: {
        hold_at(t, 7.0, 3.0);
        foot(b, 380);
        auto headline = b.text("Title", main, 90, 838, 1740, 190, kMinimalFont, "Semilight", 148, kWhite, Left, -3.0);
        b.rise(headline, 0.1, 0.15, 0.8);
        auto sub = b.text("Subtitle", "A short supporting line", 96, 958, 1728, 56, kMinimalFont, "Regular", 40, kGrey);
        b.rise(sub, 0.4, 0.05, 0.6);
        break;
    }
    case 1103: {
        hold_at(t, 6.0, 2.5);
        auto shade = grad(b.box("Shade", 0, 0, 1920, 380, 0xB0000000), 0xB0000000, 0x00000000, 90.0);
        b.fade(shade, 0.0, 0.0);
        auto number = b.text("Chapter Number", "1", 96, 122, 110, 90, kMinimalFont, "Semilight", 72, kMinimalAccent);
        b.rise(number, 0.1, 0.05);
        auto name = b.text("Chapter Title", main, 206, 122, 1500, 90, kMinimalFont, "Semilight", 72, kWhite, Left, -1.0);
        b.rise(name, 0.2, 0.1);
        break;
    }
    case 1104: {
        hold_at(t, 9.0, 3.0);
        auto shade = b.box("Shade", 0, 0, 1920, 1080, 0xD00E1014);
        b.fade(shade, 0.0, 0.0, 0.6);
        auto mark = label(b.text("Quotation Mark", "“", 96, 470, 150, 300, "Georgia", "Regular", 260, kMinimalAccent));
        b.fade(mark, 0.2, 0.1);
        auto quote = b.text("Quote", main, 270, 500, 1440, 460, kMinimalFont, "Semilight", 100, kWhite, Left, -1.5);
        Builder::wrap(*quote, -8);
        b.fade(quote, 0.35, 0.15, 0.8);
        auto source = b.text("Attribution", "Name Surname", 274, 850, 1440, 56, kMinimalFont, "Regular", 40, kGrey);
        b.rise(source, 0.8, 0.1);
        break;
    }
    case 1105: {
        hold_at(t, 6.0, 2.0);
        auto caption = b.hug("Caption", "Follow", 1824, 926, 46, kMinimalFont, "Regular", 32, kGrey, Right);
        Builder::shadow(*caption);
        b.fade(caption, 0.3, 0.05);
        auto handle = b.hug("Handle", main, 1824, 980, 66, kMinimalFont, "Semibold", 50, kWhite, Right);
        Builder::shadow(*handle);
        b.fade(handle, 0.1, 0.1);
        break;
    }
    case 1106: {
        hold_at(t, 8.0, 3.0);
        auto background = b.box("Background", 0, 0, 1920, 1080, 0xFFF4F5F6);
        b.wipe(background, 0.0, 0.0, Dir::Down, 0.6);
        auto headline = b.text("Headline", main, 82, 760, 1740, 270, kMinimalFont, "Semilight", 220, kInk, Left, -6.0);
        b.rise(headline, 0.4, 0.3, 0.8);
        auto rule = b.box("Hairline", 96, 934, 1728, 2, kInk);
        b.wipe(rule, 0.6, 0.25, Dir::Left, 0.9);
        auto detail = b.text("Detail", "yourwebsite.com", 96, 984, 1728, 56, kMinimalFont, "Regular", 40, kInk);
        b.rise(detail, 0.8, 0.25);
        break;
    }
    }
}

/* ── Broadcast: a navy band out of the frame's edge, red at its end ── */
void build_broadcast(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1201: {
        hold_at(t, 8.0, 3.0);
        auto band = grad(b.box("Band", 0, 838, 1040, 150, kNavy), 0xFF0B1F3A, 0xFF1A3D6E);
        b.wipe(band, 0.0, 0.0, Dir::Left, 0.45);
        auto end = b.box("Red End", 1040, 838, 26, 150, kRed);
        b.wipe(end, 0.38, 0.35, Dir::Up, 0.3);
        auto name = b.text("Name", main, 96, 888, 910, 80, kBroadcastFont, kStrong, 64, kWhite);
        b.rise(name, 0.3, 0.2, 0.45);
        auto role = b.text("Role", "Political correspondent", 96, 950, 910, 48, kBroadcastFont, kLine, 36, kIce);
        b.rise(role, 0.42, 0.15, 0.45);
        break;
    }
    case 1202: {
        hold_at(t, 10.0, 3.0);
        auto bar = b.box("Headline Bar", 0, 828, 1920, 140, kWhite);
        b.wipe(bar, 0.1, 0.05, Dir::Left, 0.5);
        auto strip = b.box("Detail Strip", 0, 968, 1920, 64, kNavy);
        b.wipe(strip, 0.25, 0.0, Dir::Left, 0.5);
        auto tag_box = b.box("Breaking Box", 0, 828, 410, 140, kRed);
        b.wipe(tag_box, 0.0, 0.0, Dir::Left, 0.35);
        auto tag = b.text("Breaking Tag", "Breaking", 96, 898, 296, 90, kBroadcastFont, kStrong, 66, kWhite);
        b.rise(tag, 0.25, 0.15, 0.4);
        auto headline = b.text("Headline", main, 452, 898, 1380, 100, kBroadcastFont, kStrong, 72, kNavy);
        b.rise(headline, 0.4, 0.2, 0.5);
        auto detail = b.text("Detail", "Further details are expected within the hour", 452, 1000, 1380, 50, kBroadcastFont, kLine, 36, kIce);
        b.rise(detail, 0.55, 0.15, 0.45);
        break;
    }
    case 1203: {
        hold_at(t, 8.0, 2.5);
        auto live = b.box("Live Box", 96, 72, 134, 72, kRed);
        b.wipe(live, 0.0, 0.0, Dir::Left, 0.3);
        auto live_text = b.text("Live Label", "Live", 163, 108, 118, 60, kBroadcastFont, kStrong, 48, kWhite, Center);
        b.rise(live_text, 0.2, 0.1, 0.35);
        auto place = b.hug("Location", main, 256, 108, 72, kBroadcastFont, kStrong, 48, kWhite);
        Builder::plate(*place, kNavy, 26, 0);
        b.wipe(place, 0.25, 0.1, Dir::Left, 0.4);
        break;
    }
    case 1204: {
        hold_at(t, 10.0, 3.5);
        auto panel = b.box("Side Panel", 1140, 0, 780, 1080, 0xF50B1F3A);
        b.slide(panel, Dir::Right, 0.0, 0.0, 780, 0.6);
        auto head = b.box("Red Head", 1140, 0, 780, 190, kRed);
        b.slide(head, Dir::Right, 0.05, 0.0, 780, 0.6);
        auto header = b.text("Header", "Coming up", 1204, 112, 660, 116, kBroadcastFont, kStrong, 88, kWhite);
        b.rise(header, 0.45, 0.2);
        const std::string items[3] = {main, "The weekend weather outlook", "Sport: the final countdown"};
        const char *times[3] = {"Next", "21:30", "22:00"};
        for (int i = 0; i < 3; ++i) {
            const double y = 330 + i * 270;
            auto when = b.text(numbered("Time", i), times[i], 1204, y, 170, 66, kBroadcastFont, kStrong, 50, kIce);
            b.rise(when, 0.55 + i * 0.1, 0.2);
            auto item = b.text(numbered("Item", i), items[i], 1390, y - 25, 470, 200, kBroadcastFont, kStrong, 50, kWhite);
            item->origin_y = 0.0f;
            item->origin_prop.static_value.y = 0.0;
            item->align_v = 0;
            Builder::wrap(*item);
            b.rise(item, 0.6 + i * 0.1, 0.2);
            if (i < 2) {
                auto rule = b.box(numbered("Rule", i), 1204, y + 170, 716, 2, 0xFF35547F);
                b.wipe(rule, 0.6 + i * 0.1, 0.1, Dir::Left, 0.6);
            }
        }
        break;
    }
    case 1205: {
        hold_at(t, 8.0, 3.0);
        auto background = grad(b.box("Background", 0, 0, 1920, 1080, kNavy), 0xFF0B1F3A, 0xFF112B52, 90.0);
        b.fade(background, 0.0, 0.0, 0.35);
        /* Two planes of the same navy, cut like the band's end. */
        auto far_plane = poly(b, "Far Plane", 1360, 440, 1240, 900, {{0.45, 0}, {1, 0}, {1, 1}, {0, 1}}, 0xFF17386A);
        b.slide(far_plane, Dir::Right, 0.05, 0.05, 700, 0.9);
        auto near_plane = poly(b, "Near Plane", 1640, 440, 700, 900, {{0.8, 0}, {1, 0}, {1, 1}, {0, 1}}, 0xFF224C8B);
        b.slide(near_plane, Dir::Right, 0.15, 0.0, 700, 0.9);
        auto band = b.box("Red Band", 0, 872, 1920, 208, kRed);
        b.wipe(band, 0.2, 0.1, Dir::Left, 0.6);
        auto tag = b.text("Tag", "Special bulletin", 96, 116, 1200, 70, kBroadcastFont, kStrong, 52, kWhite);
        b.rise(tag, 0.4, 0.2);
        auto headline = b.text("Headline", main, 86, 690, 1750, 340, kBroadcastFont, kTight, 290, kWhite, Left, -4.0);
        b.rise(headline, 0.45, 0.2, 0.7);
        auto summary = b.text("Summary", "Live results, analysis and reaction from across the country", 96, 974, 1728, 80, kBroadcastFont, kStrong, 58, kWhite);
        b.rise(summary, 0.7, 0.2);
        break;
    }
    case 1206: {
        hold_at(t, 6.0, 2.0);
        auto end = b.box("Red End", 1804, 72, 20, 64, kRed);
        b.wipe(end, 0.0, 0.0, Dir::Up, 0.3);
        auto programme = b.hug("Programme", main, 1782, 104, 64, kBroadcastFont, kStrong, 38, kWhite, Right, 0.0, 700);
        Builder::plate(*programme, kNavy, 22, 0);
        b.wipe(programme, 0.15, 0.1, Dir::Right, 0.4);
        break;
    }
    }
}

/* ── Podcast: cover art, flat colour and a bookish face ──────────── */
constexpr const char *kCover = "Sitka Banner";
constexpr const char *kPlain = "Segoe UI";

void build_podcast(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1301:
    case 1302: {
        /* Two lines on steps of one colour: coral for hosts, mint for guests. */
        const bool guest = id == 1302;
        const uint32_t colour = guest ? kMint : kCoral;
        hold_at(t, 8.0, 3.0);
        auto name = b.hug("Name", main, 128, 866, 104, kCover, "Bold", 76, kPlum);
        Builder::plate(*name, colour, 32, 0);
        b.wipe(name, 0.0, 0.08, Dir::Left, 0.45);
        auto role = b.hug("Role", guest ? "Author and researcher" : "Host of the show", 128, 951, 68, kPlain, "Semibold", 38, kPlum);
        Builder::plate(*role, colour, 32, 0);
        b.wipe(role, 0.15, 0.0, Dir::Left, 0.45);
        break;
    }
    case 1303: {
        hold_at(t, 8.0, 3.0);
        auto background = b.box("Background", 0, 0, 1920, 1080, kPlum);
        b.fade(background, 0.0, 0.0, 0.4);
        auto cover = b.box("Cover Block", 1210, 0, 710, 1080, kCoral);
        b.slide(cover, Dir::Right, 0.05, 0.05, 710, 0.7);
        auto episode = label(b.text("Episode Label", "Episode", 1274, 116, 580, 70, kPlain, "Bold", 50, kPlum));
        b.rise(episode, 0.5, 0.2);
        auto number = b.text("Episode Number", "1", 1565, 580, 660, 1000, "Cambria", "Bold", 860, kPlum, Center);
        b.rise(number, 0.4, 0.2, 0.8);
        auto show = b.text("Show Name", "The Late Conversation", 96, 116, 1040, 70, kPlain, "Bold", 50, kCoral);
        b.rise(show, 0.35, 0.25);
        auto headline = b.text("Episode Title", main, 90, 540, 1060, 640, kCover, "Bold", 190, kCream, Left, -3.0);
        Builder::wrap(*headline, -20);
        b.rise(headline, 0.45, 0.25, 0.8);
        auto people = b.text("People", "Nikos Georgiou with Eleni Dimou", 96, 972, 1040, 60, kPlain, "Semibold", 42, kLilac);
        b.rise(people, 0.75, 0.25);
        break;
    }
    case 1304: {
        hold_at(t, 7.0, 2.5);
        auto card = b.box("Topic Card", 96, 676, 1330, 316, kCream);
        b.wipe(card, 0.1, 0.0, Dir::Up, 0.5);
        auto head = b.box("Card Head", 96, 596, 1330, 80, kCoral);
        b.wipe(head, 0.0, 0.0, Dir::Left, 0.45);
        auto label_text = b.text("Label", "We are talking about", 144, 636, 1230, 60, kPlain, "Bold", 38, kPlum);
        b.rise(label_text, 0.3, 0.15);
        auto topic = b.text("Topic", main, 144, 834, 1230, 280, kCover, "Bold", 104, kPlum, Left, -1.0);
        Builder::wrap(*topic);
        b.rise(topic, 0.4, 0.15, 0.6);
        break;
    }
    case 1305: {
        hold_at(t, 6.0, 2.0);
        auto block = b.box("Follow Block", 96, 900, 214, 92, kCoral);
        b.wipe(block, 0.0, 0.0, Dir::Left, 0.35);
        auto prompt = b.text("Prompt", "Follow", 203, 946, 196, 70, kPlain, "Bold", 46, kPlum, Center);
        b.rise(prompt, 0.2, 0.1, 0.4);
        auto handle = b.hug("Handle", main, 340, 946, 92, kPlain, "Bold", 50, kPlum, Left, 0.0, 1000);
        Builder::plate(*handle, kCream, 30, 0);
        b.wipe(handle, 0.25, 0.1, Dir::Left, 0.45);
        break;
    }
    case 1306: {
        loop_between(t, 9.0, 2.0, 7.0);
        auto background = b.box("Background", 0, 0, 1920, 1080, kPlum);
        b.fade(background, 0.0, 0.0, 0.5);
        /* The level meter is the floor of the picture. */
        b.meter(960, 1080, 16, 122, 0, 400, 0xFF34275A, 0.2, 0.1, true, 0.0);
        auto show = b.text("Show Name", "The Late Conversation", 96, 116, 1728, 70, kPlain, "Bold", 50, kCoral);
        b.rise(show, 0.4, 0.25);
        auto message = b.text("Message", main, 88, 372, 1740, 260, kCover, "Bold", 212, kCream, Left, -4.0);
        b.rise(message, 0.5, 0.25, 0.8);
        auto detail = b.text("Detail", "Grab a drink, the conversation continues shortly", 96, 536, 1728, 70, kPlain, "Semibold", 46, kLilac);
        b.rise(detail, 0.75, 0.25);
        break;
    }
    }
}

/* ── TV Panel: windows on clean gutters, a name bar under each ───── */
constexpr uint32_t kPanelBack = 0xFF0F1B33;
constexpr uint32_t kPanelIdle = 0xFF25365A;

/* The bar carries the name on the left and the role on the right. */
void name_bar(Builder &b, const std::string &who, const std::string &name, const std::string &role,
              double left, double top, double w, double delay, double h = 68.0)
{
    auto bar = b.box(who + " Bar", left, top, w, h, kWhite);
    b.wipe(bar, delay, 0.1, Dir::Left, 0.45);
    const double split = role.empty() ? 1.0 : 0.56;
    auto first = b.text(who + " Name", name, left + 22, top + h * 0.5, w * split - 26, h * 0.8, kBroadcastFont, kStrong,
                        int(h * 0.6), kPanelBack);
    b.rise(first, delay + 0.2, 0.2, 0.4);
    if (role.empty())
        return;
    auto second = b.text(who + " Role", role, left + w - 22, top + h * 0.5, w * (1.0 - split) - 26, h * 0.7,
                         kBroadcastFont, kLine, int(h * 0.48), 0xFF3C4D6E, Right);
    b.rise(second, delay + 0.28, 0.2, 0.4);
}

void panel_backdrop(Builder &b)
{
    auto background = b.box("Studio Background", 0, 0, 1920, 1080, kPanelBack);
    b.fade(background, 0.0, 0.0, 0.35);
}

void build_panel(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    hold_at(t, 10.0, 3.5);
    switch (id) {
    case 1401: {
        panel_backdrop(b);
        auto tag = label(b.text("Programme", "The Panel", 40, 76, 1200, 76, kBroadcastFont, kStrong, 56, kWhite));
        b.rise(tag, 0.3, 0.15);
        feed(b, "Window 1 (Left)", 40, 148, 904, 508, 0.1, Dir::Left, kPanelIdle);
        feed(b, "Window 2 (Right)", 976, 148, 904, 508, 0.2, Dir::Right, kPanelIdle);
        name_bar(b, "Guest 1", "Anna Marinou", "Political analyst", 40, 656, 904, 0.55);
        name_bar(b, "Guest 2", "Petros Alexiou", "Economist", 976, 656, 904, 0.65);
        auto bar = b.box("Topic Band", 0, 794, 1920, 286, kElectric);
        b.wipe(bar, 0.4, 0.05, Dir::Left, 0.6);
        auto topic = b.text("Topic", main, 38, 936, 1844, 170, kBroadcastFont, kStrong, 128, kWhite, Left, -1.0);
        b.rise(topic, 0.75, 0.2, 0.6);
        break;
    }
    case 1402: {
        panel_backdrop(b);
        auto tag = label(b.text("Programme", "Round Table", 40, 76, 1200, 76, kBroadcastFont, kStrong, 56, 0xFF7FB0FF));
        b.rise(tag, 0.3, 0.15);
        auto headline = b.text("Headline", main, 36, 288, 1700, 290, kBroadcastFont, kStrong, 136, kWhite, Left, -1.0);
        Builder::wrap(*headline);
        b.rise(headline, 0.4, 0.2, 0.6);
        const char *names[3] = {"Anna Marinou", "Petros Alexiou", "Sofia Lambrou"};
        const char *roles[3] = {"Host", "Economist", "Correspondent"};
        auto floor = b.box("Floor", 0, 912, 1920, 168, kElectric);
        b.wipe(floor, 0.1, 0.0, Dir::Left, 0.6);
        for (int i = 0; i < 3; ++i) {
            const double left = 40 + i * 624;
            feed(b, numbered("Window", i), left, 604, 592, 333, 0.2 + i * 0.1, Dir::Up, kPanelIdle);
            name_bar(b, numbered("Guest", i), names[i], roles[i], left, 937, 592, 0.65 + i * 0.1);
        }
        break;
    }
    case 1403: {
        panel_backdrop(b);
        auto title = b.text("Headline", main, 152, 54, 1616, 80, kBroadcastFont, kStrong, 60, kWhite);
        b.rise(title, 0.2, 0.1);
        const char *names[4] = {"Anna Marinou", "Petros Alexiou", "Sofia Lambrou", "Nikos Ioannou"};
        for (int i = 0; i < 4; ++i) {
            const double left = 152 + (i % 2) * 816, top = 108 + (i / 2) * 466;
            feed(b, numbered("Window", i), left, top, 800, 450, 0.1 + i * 0.08, i % 2 ? Dir::Right : Dir::Left, kPanelIdle);
            auto name = b.hug(numbered("Guest", i) + " Name", names[i], left + 20, top + 450 - 29, 58, kBroadcastFont,
                              kStrong, 38, kPanelBack, Left, 0.0, 700);
            Builder::plate(*name, kWhite, 20, 0);
            b.wipe(name, 0.6 + i * 0.08, 0.15, Dir::Left, 0.4);
        }
        break;
    }
    case 1404: {
        panel_backdrop(b);
        auto tag = label(b.text("Programme", "Tonight", 40, 66, 1200, 70, kBroadcastFont, kStrong, 52, 0xFF7FB0FF));
        b.rise(tag, 0.3, 0.1);
        feed(b, "Window 1 (Studio)", 40, 124, 1232, 693, 0.1, Dir::Left, kPanelIdle);
        feed(b, "Window 2 (Guest Top)", 1288, 124, 592, 338, 0.2, Dir::Right, kPanelIdle);
        feed(b, "Window 3 (Guest Bottom)", 1288, 478, 592, 339, 0.3, Dir::Right, kPanelIdle);
        name_bar(b, "Studio", "Anna Marinou", "Host", 40, 753, 1232, 0.6, 64);
        name_bar(b, "Guest 1", "Petros Alexiou", "Economist", 1288, 402, 592, 0.7, 60);
        name_bar(b, "Guest 2", "Sofia Lambrou", "Correspondent", 1288, 757, 592, 0.8, 60);
        auto topic = b.text("Topic", main, 38, 948, 1844, 150, kBroadcastFont, kStrong, 120, kWhite, Left, -1.0);
        b.rise(topic, 0.7, 0.2, 0.6);
        break;
    }
    case 1405: {
        panel_backdrop(b);
        feed(b, "Window 1 (Content)", 40, 40, 1328, 747, 0.1, Dir::Left, kPanelIdle);
        feed(b, "Window 2 (Presenter)", 1384, 40, 496, 279, 0.25, Dir::Right, kPanelIdle);
        name_bar(b, "Presenter", "Sofia Lambrou", "Data editor", 1384, 319, 496, 0.6, 60);
        const char *notes[3] = {"Revenue up four percent", "Spending held flat", "Debt falls next year"};
        for (int i = 0; i < 3; ++i) {
            const double y = 460 + i * 132;
            auto note = b.text(numbered("Point", i), notes[i], 1384, y, 496, 110, kBroadcastFont, kStrong, 42, kWhite);
            Builder::wrap(*note);
            b.rise(note, 0.8 + i * 0.12, 0.2, 0.45);
            if (i < 2) {
                auto rule = b.box(numbered("Rule", i), 1384, y + 65, 496, 2, 0xFF3C5488);
                b.wipe(rule, 0.8 + i * 0.12, 0.15, Dir::Left, 0.5);
            }
        }
        auto band = b.box("Headline Band", 0, 827, 1920, 253, kElectric);
        b.wipe(band, 0.35, 0.05, Dir::Left, 0.6);
        auto headline = b.text("Headline", main, 38, 952, 1844, 160, kBroadcastFont, kStrong, 124, kWhite, Left, -1.0);
        b.rise(headline, 0.7, 0.2, 0.6);
        break;
    }
    case 1406: {
        feed(b, "Window 1 (Full Frame)", 0, 0, 1920, 1080, 0.0, Dir::Left, kPanelIdle);
        feed(b, "Window 2 (Inset)", 1216, 72, 608, 342, 0.4, Dir::Right, 0xFF3A5083);
        name_bar(b, "Inset", "Studio", "", 1216, 414, 608, 0.7, 58);
        auto live_box = b.box("Live Box", 96, 72, 126, 68, kRed);
        b.wipe(live_box, 0.3, 0.05, Dir::Left, 0.3);
        auto live = label(b.text("Live Label", "Live", 159, 106, 110, 56, kBroadcastFont, kStrong, 44, kWhite, Center));
        b.rise(live, 0.45, 0.1, 0.35);
        auto place = b.hug("Location", "Piraeus", 246, 106, 68, kBroadcastFont, kStrong, 44, kWhite, Left, 0.0, 700);
        Builder::plate(*place, kPanelBack, 24, 0);
        b.wipe(place, 0.5, 0.1, Dir::Left, 0.4);
        auto caption = b.hug("Caption", main, 128, 874, 96, kBroadcastFont, kStrong, 70, kPanelBack, Left, 0.0, 1500);
        Builder::plate(*caption, kWhite, 32, 0);
        b.wipe(caption, 0.65, 0.12, Dir::Left, 0.45);
        auto reporter = b.hug("Reporter", "Giorgos Nikolaou reports", 128, 955, 66, kBroadcastFont, kStrong, 40, kWhite, Left, 0.0, 1200);
        Builder::plate(*reporter, kElectric, 32, 0);
        b.wipe(reporter, 0.78, 0.05, Dir::Left, 0.45);
        break;
    }
    }
}

/* ── Events: a tiled identity beside large plain type ────────────── */
/* Kinds: 0..3 a quarter disc by its corner, 4 a full disc, 5 a plain tile. */
struct Tile {
    int kind;
    uint32_t back, front;
};

void tiles(Builder &b, double left, double top, double size, int columns, int count, double delay)
{
    constexpr uint32_t kSky = 0xFFD9D6FF;
    static const Tile pattern[] = {
        {0, kViolet, kTeal},     {2, kIndigoSoft, kViolet}, {4, kIndigoSoft, kSky},  {1, kTeal, kIndigo},
        {3, kViolet, kSky},      {5, kTeal, kTeal},         {2, kIndigoSoft, kTeal}, {0, kSky, kViolet},
        {1, kViolet, kIndigoSoft}, {4, kTeal, kViolet},
    };
    for (int i = 0; i < count; ++i) {
        const Tile &tile = pattern[i % 10];
        const double x = left + (i % columns) * size, y = top + (i / columns) * size;
        const double when = delay + (i / columns + i % columns) * 0.06;
        auto back = b.box(numbered("Tile", i), x, y, size + 1, size + 1, tile.back);
        b.wipe(back, when, 0.05, i % 2 ? Dir::Up : Dir::Right, 0.45);
        if (tile.kind == 5)
            continue;
        auto front = tile.kind == 4
            ? b.ellipse(numbered("Tile Shape", i), x + size * 0.5, y + size * 0.5, size * 0.62, tile.front)
            : quarter(b, numbered("Tile Shape", i), x, y, size, tile.front, tile.kind);
        b.fade(front, when + 0.2, 0.1, 0.3);
        /* On holding screens some of the tiles turn a quarter at a time. */
        if (b.title.playback_mode == 1 && tile.kind < 4 && i % 3 != 2) {
            const double base = tile.kind * 90.0, start = b.title.loop_start - front->in_time + (i % 4) * 0.3;
            keys(front->rotation, {{start, base}, {start + 0.7, base + 90}, {start + 2.0, base + 90},
                                   {start + 2.7, base + 180}, {start + 4.0, base + 180}, {start + 4.7, base + 360}});
        }
    }
}

void event_backdrop(Builder &b)
{
    auto background = b.box("Background", 0, 0, 1920, 1080, kIndigo);
    b.fade(background, 0.0, 0.0, 0.35);
    tiles(b, 1488, 0, 216, 2, 10, 0.1);
}

void build_events(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1501: {
        hold_at(t, 8.0, 3.0);
        tiles(b, 96, 836, 152, 1, 1, 0.0);
        auto plate = b.box("Name Plate", 248, 836, 940, 152, kIndigo);
        b.wipe(plate, 0.15, 0.05, Dir::Left, 0.5);
        auto name = b.text("Name", main, 288, 888, 860, 82, kEventFont, "Semibold", 62, kWhite, Left, -0.5);
        b.rise(name, 0.4, 0.2);
        auto role = b.text("Role", "Urban planner, University of Patras", 290, 950, 860, 50, kEventFont, "Regular", 35, kMist);
        b.rise(role, 0.5, 0.15);
        break;
    }
    case 1502: {
        hold_at(t, 9.0, 3.5);
        event_backdrop(b);
        auto event = b.text("Event Name", "City Summit 2027", 96, 116, 1300, 64, kEventFont, "Semibold", 44, kTeal);
        b.rise(event, 0.35, 0.1);
        auto session = b.text("Session Title", main, 90, 500, 1370, 620, kEventFont, "Semibold", 122, kWhite, Left, -2.5);
        Builder::wrap(*session, -18);
        b.rise(session, 0.45, 0.25, 0.8);
        auto speaker = b.text("Speaker", "Dr. Katerina Vlachou", 96, 902, 1300, 64, kEventFont, "Semibold", 46, kWhite);
        b.rise(speaker, 0.75, 0.2);
        auto when = b.text("Time and Room", "10:30, Main Hall", 96, 968, 1300, 64, kEventFont, "Regular", 46, kMist);
        b.rise(when, 0.82, 0.2);
        break;
    }
    case 1503: {
        hold_at(t, 12.0, 4.0);
        event_backdrop(b);
        auto heading = b.text("Heading", main, 92, 156, 1330, 140, kEventFont, "Semibold", 108, kWhite, Left, -2.0);
        b.rise(heading, 0.25, 0.2, 0.6);
        const char *times[4] = {"09:00", "10:30", "12:15", "14:00"};
        const char *sessions[4] = {"Registration and coffee", "Keynote: cities for people", "Panel: moving without cars", "Workshops"};
        for (int i = 0; i < 4; ++i) {
            const double top = 284 + i * 180, delay = 0.45 + i * 0.1;
            if (i == 1) {
                auto now = b.box("Current Row", 0, top, 1488, 180, kViolet);
                b.wipe(now, 0.4, 0.1, Dir::Left, 0.6);
            } else if (i != 0) {
                auto rule = b.box(numbered("Rule", i), 96, top + (i == 2 ? 180 : 178), 1392, 2, 0xFF4A44A0);
                b.wipe(rule, delay, 0.1, Dir::Left, 0.7);
            }
            auto when = b.text(numbered("Time", i), times[i], 96, top + 90, 230, 84, kEventFont, "Semibold", 60, i == 1 ? kWhite : kTeal);
            b.rise(when, delay, 0.15);
            auto what = b.text(numbered("Session", i), sessions[i], 350, top + 90, 1080, 84, kEventFont, "Semibold", 60, kWhite, Left, -0.5);
            b.rise(what, delay + 0.06, 0.15);
        }
        break;
    }
    case 1504: {
        loop_between(t, 10.0, 2.0, 8.0);
        event_backdrop(b);
        auto event = b.text("Event Name", "City Summit 2027", 96, 116, 1300, 64, kEventFont, "Semibold", 44, kTeal);
        b.rise(event, 0.35, 0.2);
        auto headline = b.text("Headline", main, 88, 520, 1330, 640, kEventFont, "Semibold", 190, kWhite, Left, -4.0);
        Builder::wrap(*headline, -40);
        b.rise(headline, 0.45, 0.3, 0.8);
        auto next = b.text("Next Up", "Keynote at 10:30 in the Main Hall", 96, 968, 1300, 64, kEventFont, "Regular", 46, kMist);
        b.rise(next, 0.8, 0.25);
        break;
    }
    case 1505: {
        hold_at(t, 10.0, 3.5);
        auto background = b.box("Background", 0, 0, 1920, 1080, kIndigo);
        b.fade(background, 0.0, 0.0, 0.35);
        feed(b, "Window 1 (Slides)", 40, 40, 1328, 747, 0.1, Dir::Left, 0xFF39327F);
        feed(b, "Window 2 (Speaker)", 1384, 40, 496, 279, 0.25, Dir::Right, 0xFF39327F);
        auto name = b.text("Speaker Name", "Dr. Katerina Vlachou", 1384, 366, 496, 60, kEventFont, "Semibold", 42, kWhite);
        b.rise(name, 0.6, 0.2);
        auto role = b.text("Speaker Role", "University of Patras", 1384, 418, 496, 48, kEventFont, "Regular", 34, kMist);
        b.rise(role, 0.67, 0.2);
        tiles(b, 1384, 539, 124, 4, 8, 0.4);
        auto band = b.box("Session Band", 0, 827, 1920, 253, kViolet);
        b.wipe(band, 0.35, 0.05, Dir::Left, 0.6);
        auto session = b.text("Session Title", main, 36, 922, 1400, 130, kEventFont, "Semibold", 94, kWhite, Left, -2.0);
        b.rise(session, 0.65, 0.2, 0.6);
        auto event = b.text("Event Name", "City Summit 2027", 40, 1012, 900, 56, kEventFont, "Regular", 40, kWhite);
        b.rise(event, 0.75, 0.2);
        auto hashtag = b.text("Hashtag", "#summit2027", 1880, 1012, 900, 56, kEventFont, "Semibold", 40, kWhite, Right);
        b.rise(hashtag, 0.8, 0.2);
        break;
    }
    case 1506: {
        hold_at(t, 9.0, 3.5);
        auto background = b.box("Background", 0, 0, 1920, 1080, kIndigo);
        b.fade(background, 0.0, 0.0, 0.35);
        auto heading = b.text("Heading", main, 90, 214, 1740, 170, kEventFont, "Semibold", 130, kWhite, Left, -3.0);
        b.rise(heading, 0.3, 0.2, 0.6);
        /* One sheet for the four names or logos. */
        auto sheet = b.box("Partner Sheet", 0, 400, 1920, 360, kWhite);
        b.wipe(sheet, 0.15, 0.1, Dir::Left, 0.6);
        for (int i = 0; i < 4; ++i) {
            const double x = 240 + i * 480, delay = 0.55 + i * 0.08;
            if (i) {
                auto rule = b.box(numbered("Divider", i - 1), x - 241, 460, 2, 240, 0xFFD5D3EC);
                b.wipe(rule, delay, 0.15, Dir::Up, 0.4);
            }
            auto name = b.text(numbered("Partner", i), numbered("Partner", i), x, 580, 400, 80, kEventFont, "Semibold", 56, kIndigo, Center);
            b.rise(name, delay, 0.2);
        }
        auto footer = b.text("Footer", "citysummit.example", 96, 920, 900, 64, kEventFont, "Regular", 46, kMist);
        b.rise(footer, 0.9, 0.2);
        tiles(b, 1056, 837, 144, 6, 6, 0.4);
        break;
    }
    case 1507: {
        hold_at(t, 7.0, 2.5);
        auto hashtag = b.hug("Hashtag", main, 1796, 112, 80, kEventFont, "Bold", 48, kIndigo, Right, 0.0, 700);
        Builder::plate(*hashtag, kTeal, 28, 0);
        b.wipe(hashtag, 0.0, 0.05, Dir::Right, 0.4);
        auto wifi = b.hug("Wi-Fi", "Wi-Fi Summit-Guest, welcome2027", 1796, 180, 56, kEventFont, "Semibold", 30, kWhite, Right, 0.0, 900);
        Builder::plate(*wifi, kIndigo, 28, 0);
        b.wipe(wifi, 0.15, 0.0, Dir::Right, 0.4);
        break;
    }
    }
}

/* Files written by the previous built-in template sets. */
void remove_retired_templates(const QString &root_path)
{
    static const std::pair<const char *, const char *> retired[] = {
        {"Big News Studio", "breaking-news-lower-third.fxmt"},
        {"Big News Studio", "headline-strap.fxmt"},
        {"Big News Studio", "reporter-id.fxmt"},
        {"Big News Studio", "live-location.fxmt"},
        {"Big News Studio", "news-quote-card.fxmt"},
        {"Big News Studio", "full-screen-bulletin.fxmt"},
        {"Casual Podcast", "podcast-host.fxmt"},
        {"Casual Podcast", "podcast-guest.fxmt"},
        {"Casual Podcast", "episode-opener.fxmt"},
        {"Casual Podcast", "topic-card.fxmt"},
        {"Casual Podcast", "social-handle.fxmt"},
        {"Casual Podcast", "podcast-break-screen.fxmt"},
        {"Lower Thirds", "lower-third.fxmt"},
        {"Tickers", "ticker-strap.fxmt"},
        {"Clocks", "clock.fxmt"},
        {"Centered", "centered-title.fxmt"},
        {"Full Screen", "full-screen.fxmt"},
    };
    const QDir root(root_path);
    for (const auto &entry : retired) {
        const QString folder = QString::fromUtf8(entry.first);
        QFile::remove(QDir(root.filePath(folder)).filePath(QString::fromUtf8(entry.second)));
    }
    /* rmdir only succeeds for folders the user left empty. */
    for (const auto &entry : retired)
        root.rmdir(QString::fromUtf8(entry.first));
}

bool same_file_contents(const QString &a, const QString &b)
{
    const QFileInfo ia(a), ib(b);
    if (!ia.exists() || !ib.exists() || ia.size() != ib.size())
        return false;
    QFile fa(a), fb(b);
    if (!fa.open(QIODevice::ReadOnly) || !fb.open(QIODevice::ReadOnly))
        return false;
    return fa.readAll() == fb.readAll();
}

/* Files of the Virtual Set assets that must be (re)written into the library:
 * missing, or different from the installed copy. Textures come before the
 * models that name them, so a model is never visible without its maps. */
QStringList virtual_set_files_to_stage(const QString &root_path, bool refresh)
{
    QStringList files;
    const QString source = QString::fromStdString(fxm::resolve_asset_path("virtual-sets"));
    const QString target = QDir(root_path).filePath(QStringLiteral(".virtual-sets"));
    if (source.isEmpty() || !QFileInfo(source).isDir())
        return files;
    QDirIterator it(source, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString destination = QDir(target).filePath(QDir(source).relativeFilePath(file));
        if (!QFileInfo::exists(destination) ||
            (refresh && !same_file_contents(file, destination)))
            files << file;
    }
    std::sort(files.begin(), files.end(), std::greater<QString>());
    return files;
}

/* Copies the Virtual Set models and textures into the library, next to the
 * templates that use them. Files are replaced one at a time and never
 * deleted first, because sources already on air may be reading them. Returns
 * the folder, or the installed data folder when the copy cannot be made. */
QString stage_virtual_set_assets(const QString &root_path, bool refresh,
                                 const std::function<void(const QString &)> &step = {})
{
    const QString source = QString::fromStdString(fxm::resolve_asset_path("virtual-sets"));
    const QString target = QDir(root_path).filePath(QStringLiteral(".virtual-sets"));
    if (source.isEmpty() || !QFileInfo(source).isDir())
        return QFileInfo(target).isDir() ? target : source;
    bool complete = true;
    for (const QString &file : virtual_set_files_to_stage(root_path, refresh)) {
        const QString destination = QDir(target).filePath(QDir(source).relativeFilePath(file));
        if (step)
            step(QFileInfo(file).fileName());
        QDir().mkpath(QFileInfo(destination).absolutePath());
        const QString temporary = destination + QStringLiteral(".fxm-new");
        QFile::remove(temporary);
        bool copied = QFile::copy(file, temporary);
        if (copied) {
            QFile::remove(destination);
            copied = QFile::rename(temporary, destination);
        }
        if (!copied)
            QFile::remove(temporary);
        complete &= copied;
    }
    /* Files of earlier versions that no longer exist in the set. */
    if (refresh) {
        QDirIterator stale(target, QDir::Files, QDirIterator::Subdirectories);
        while (stale.hasNext()) {
            const QString file = stale.next();
            if (!QFileInfo::exists(QDir(source).filePath(QDir(target).relativeFilePath(file))))
                QFile::remove(file);
        }
    }
    return complete ? target : source;
}

} // namespace

bool build_builtin_template(Title &title, int template_id,
                            const std::string &main_text)
{
    const auto &entries = builtin_templates();
    const auto found = std::find_if(entries.begin(), entries.end(),
        [template_id](const BuiltinTemplate &entry) { return entry.id == template_id; });
    if (found == entries.end())
        return false;

    title.layers.clear();
    title.bg_color = 0x00000000;
    title.width = 1920;
    title.height = 1080;
    title.graphic_type = TitleGraphicType::Title;

    Builder builder{title};
    const std::string text = main_text.empty() ? found->default_name : main_text;
    if (template_id >= 2900)
        build_play(builder, template_id, text);
    else if (template_id >= 2100)
        build_show(builder, template_id, text);
    else if (template_id % 100 >= 90)
        build_stinger(builder, template_id, text);
    else if (template_id >= 1800)
        build_virtual_set(builder, template_id, text);
    else if (template_id >= 1700)
        build_seminars(builder, template_id, text);
    else if (template_id >= 1600)
        build_live_events(builder, template_id, text);
    else if (template_id < 1200)
        build_minimal(builder, template_id, text);
    else if (template_id < 1300)
        build_broadcast(builder, template_id, text);
    else if (template_id < 1400)
        build_podcast(builder, template_id, text);
    else if (template_id < 1500)
        build_panel(builder, template_id, text);
    else
        build_events(builder, template_id, text);
    return true;
}

void install_builtin_templates(
    const QString &root_path,
    const std::function<std::string(const Title &)> &screenshot,
    const InstallProgress &progress)
{
    /* Bump to rewrite the installed built-ins after changing a design. */
    const QByteArray current_version("111");
    const QDir root(root_path);
    const QString version_path = root.filePath(QStringLiteral(".fxm-canned-template-version"));
    QByteArray installed;
    {
        QFile file(version_path);
        if (file.open(QIODevice::ReadOnly))
            installed = file.readAll().trimmed();
    }
    const bool refresh = installed != current_version;
    if (refresh)
        remove_retired_templates(root_path);

    /* Work to do: asset files to copy plus templates to write. */
    const auto template_path = [&root](const BuiltinTemplate &entry) {
        return QDir(root.filePath(QString::fromUtf8(entry.series)))
            .filePath(QString::fromUtf8(entry.file_name));
    };
    int total = static_cast<int>(virtual_set_files_to_stage(root_path, refresh).size());
    for (const BuiltinTemplate &entry : builtin_templates())
        if (refresh || !QFileInfo::exists(template_path(entry)))
            ++total;
    int done = 0;
    const auto step = [&](const QString &what) {
        if (progress)
            progress(done, total, what);
        ++done;
    };

    set_virtual_set_asset_root(stage_virtual_set_assets(root_path, refresh, step));
    bool complete = true;
    bool wrote_any = false;
    for (const BuiltinTemplate &entry : builtin_templates()) {
        const QString collection = QString::fromUtf8(entry.series);
        root.mkpath(collection);
        const QString path = template_path(entry);
        if (!refresh && QFileInfo::exists(path))
            continue;
        step(QString::fromUtf8(entry.title));
        wrote_any = true;

        auto &store = TitleDataStore::instance();
        auto title = store.create_title(entry.default_name);
        build_builtin_template(*title, entry.id, entry.default_name);

        TitleTemplateExportMetadata metadata;
        metadata.title = entry.title;
        metadata.description = entry.description;
        metadata.creator = "Flux Motion";
        metadata.creation_date =
            QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
        metadata.category = entry.category;
        metadata.subcategory = entry.subcategory;
        metadata.collection = entry.series;
        /* Previews are baked into data/template-previews (see the editor's
         * --render-builtin-previews), so opening the library does not render
         * a hundred templates on the graphics thread. Rendering is the fallback. */
        const QString baked = QString::fromStdString(fxm::resolve_asset_path(
            QStringLiteral("template-previews/%1.png").arg(entry.id).toStdString()));
        QFile baked_file(baked);
        if (!baked.isEmpty() && baked_file.open(QIODevice::ReadOnly))
            metadata.screenshot_png_base64 = baked_file.readAll().toBase64().toStdString();
        else if (screenshot)
            metadata.screenshot_png_base64 = screenshot(*title);
        title->preview_screenshot_png_base64 = metadata.screenshot_png_base64;

        std::string error;
        complete &= store.export_title(title->id, path.toStdString(), metadata, &error);
        store.delete_title(title->id);
    }
    /* One save for the whole batch, not one per template. */
    if (wrote_any)
        TitleDataStore::instance().save();
    if (progress && total > 0)
        progress(total, total, QString());

    set_virtual_set_asset_root(QString());

    if (refresh && complete) {
        QFile file(version_path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(current_version);
    }
}

} // namespace fxm::templates
