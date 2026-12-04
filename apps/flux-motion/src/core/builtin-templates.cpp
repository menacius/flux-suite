#include "builtin-templates.h"

#include "title-rich-text.h"

#include <QDateTime>
#include <QDir>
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
         "Name and role beside a single accent line.", "Alex Morgan", "minimal-lower-third.fxmt"},
        {1102, "Minimal", "Minimal", "Titles", "Minimal Title",
         "Centered title with a short rule and subtitle.", "Quiet Confidence", "minimal-title.fxmt"},
        {1103, "Minimal", "Minimal", "Chapters", "Minimal Chapter",
         "Numbered chapter marker for the top left corner.", "The Beginning", "minimal-chapter.fxmt"},
        {1104, "Minimal", "Minimal", "Quotes", "Minimal Quote",
         "Centered quotation with attribution.", "Simplicity is the final form of clarity.", "minimal-quote.fxmt"},
        {1105, "Minimal", "Minimal", "Social", "Minimal Handle",
         "Discreet social handle for the bottom right corner.", "@yourhandle", "minimal-handle.fxmt"},
        {1106, "Minimal", "Minimal", "Full Screen", "Minimal End Card",
         "Light full-screen closing card.", "Thank you", "minimal-end-card.fxmt"},

        {1201, "Broadcast", "Television", "Lower Thirds", "Broadcast Name",
         "Two-tier television name strap that follows the text length.", "MARIA PAPADOPOULOU", "broadcast-name.fxmt"},
        {1202, "Broadcast", "Television", "Breaking News", "Broadcast Breaking News",
         "Breaking tag, full-width headline bar and detail line.", "Major story develops in the capital", "broadcast-breaking.fxmt"},
        {1203, "Broadcast", "Television", "Location", "Broadcast Live Location",
         "LIVE tag with a location plate for the top left corner.", "ATHENS", "broadcast-live.fxmt"},
        {1204, "Broadcast", "Television", "Rundown", "Broadcast Coming Up",
         "Side panel listing the next three segments.", "Markets after the vote", "broadcast-coming-up.fxmt"},
        {1205, "Broadcast", "Television", "Full Screen", "Broadcast Headline Screen",
         "Full-screen bulletin with headline and summary.", "ELECTION NIGHT", "broadcast-headline-screen.fxmt"},
        {1206, "Broadcast", "Television", "Bugs", "Broadcast Programme Bug",
         "Programme name bug for the top right corner.", "EVENING REPORT", "broadcast-bug.fxmt"},

        {1301, "Podcast", "Podcast", "Lower Thirds", "Podcast Host",
         "Rounded name card with a HOST chip.", "Nikos Georgiou", "podcast-host-card.fxmt"},
        {1302, "Podcast", "Podcast", "Lower Thirds", "Podcast Guest",
         "Rounded name card with a GUEST chip and role.", "Eleni Dimou", "podcast-guest-card.fxmt"},
        {1303, "Podcast", "Podcast", "Openers", "Podcast Episode Opener",
         "Full-screen episode opener with show name and level meter.", "Stories After Midnight", "podcast-opener.fxmt"},
        {1304, "Podcast", "Podcast", "Topics", "Podcast Topic",
         "Discussion topic card for chapter changes.", "Can creativity be taught?", "podcast-topic.fxmt"},
        {1305, "Podcast", "Podcast", "Social", "Podcast Follow",
         "Follow prompt pill for the bottom of the frame.", "@yourpodcast", "podcast-follow.fxmt"},
        {1306, "Podcast", "Podcast", "Full Screen", "Podcast Break",
         "Looping intermission screen with an animated level meter.", "Back in a moment", "podcast-break.fxmt"},

        {1401, "TV Panel", "Television", "Panels", "Panel Two-Way",
         "Two live windows with name straps and a topic bar. Assign an OBS scene to each window.", "The day after the vote", "panel-two-way.fxmt"},
        {1402, "TV Panel", "Television", "Panels", "Panel Three-Way",
         "Three live windows under a headline. Assign an OBS scene to each window.", "What happens to prices now?", "panel-three-way.fxmt"},
        {1403, "TV Panel", "Television", "Panels", "Panel Four-Way",
         "Four live windows in a grid with names inside each window.", "ELECTION DEBATE", "panel-four-way.fxmt"},
        {1404, "TV Panel", "Television", "Panels", "Panel Studio and Guests",
         "Large studio window with two stacked guest windows.", "Inside the new budget", "panel-studio-guests.fxmt"},
        {1405, "TV Panel", "Television", "Presentation", "Panel Screen Share",
         "Large content window with a presenter window and notes.", "How the numbers add up", "panel-screen-share.fxmt"},
        {1406, "TV Panel", "Television", "Presentation", "Panel Picture in Picture",
         "Full-frame feed with an inset window, location and caption.", "Reporting from the port", "panel-picture-in-picture.fxmt"},

        {1501, "Events", "Events", "Lower Thirds", "Event Speaker",
         "Speaker name, role and session tag.", "Dr. Katerina Vlachou", "event-speaker.fxmt"},
        {1502, "Events", "Events", "Sessions", "Event Session Title",
         "Full-screen session card with time and room.", "Designing cities people want to live in", "event-session-title.fxmt"},
        {1503, "Events", "Events", "Sessions", "Event Agenda",
         "Four-row programme for the day.", "Today's programme", "event-agenda.fxmt"},
        {1504, "Events", "Events", "Holding Screens", "Event Starting Soon",
         "Looping holding screen before the next session.", "We are starting soon", "event-starting-soon.fxmt"},
        {1505, "Events", "Events", "Presentation", "Event Slides and Speaker",
         "Slides and speaker camera side by side. Assign an OBS scene to each window.", "Keynote: the next ten years", "event-slides-speaker.fxmt"},
        {1506, "Events", "Events", "Holding Screens", "Event Sponsors",
         "Thank-you screen with four editable partner cards.", "Thank you to our partners", "event-sponsors.fxmt"},
        {1507, "Events", "Events", "Bugs", "Event Hashtag",
         "Corner bug with the event hashtag and Wi-Fi details.", "#SUMMIT2027", "event-hashtag.fxmt"},
    };
    return entries;
}

namespace {

constexpr const char *kMinimalFont = "Segoe UI";
constexpr const char *kBroadcastFont = "Bahnschrift";
constexpr const char *kPodcastFont = "Trebuchet MS";
constexpr const char *kEventFont = "Segoe UI";

constexpr uint32_t kWhite = 0xFFFFFFFF;
constexpr uint32_t kInk = 0xFF14161A;
constexpr uint32_t kPaper = 0xFFF5F3EF;
constexpr uint32_t kGrey = 0xFFD5D8DD;
constexpr uint32_t kMinimalAccent = 0xFFE8B04B;
constexpr uint32_t kNavy = 0xFF0B1F3A;
constexpr uint32_t kNavySoft = 0xFF16335C;
constexpr uint32_t kRed = 0xFFD7142A;
constexpr uint32_t kIce = 0xFFBFD2EE;
constexpr uint32_t kPlum = 0xFF1F1735;
constexpr uint32_t kCream = 0xFFFFF4E6;
constexpr uint32_t kCoral = 0xFFFF6B4A;
constexpr uint32_t kMint = 0xFF5EE6C5;
constexpr uint32_t kLilac = 0xFFB9AEDD;

enum Align { Left = 0, Center = 1, Right = 2 };

void set_channels(AnimatedProperty &a, AnimatedProperty &r, AnimatedProperty &g,
                  AnimatedProperty &b, uint32_t color)
{
    a.static_value = (color >> 24) & 0xFF;
    r.static_value = (color >> 16) & 0xFF;
    g.static_value = (color >> 8) & 0xFF;
    b.static_value = color & 0xFF;
}

struct Builder {
    Title &title;

    std::shared_ptr<Layer> base(const std::string &name, LayerType type,
                                double x, double y, double w, double h,
                                double ox, double oy)
    {
        auto layer = std::make_shared<Layer>();
        layer->id = TitleDataStore::make_uuid();
        layer->name = name;
        layer->type = type;
        layer->position.static_value.x = x;
        layer->position.static_value.y = y;
        layer->rect_width = static_cast<float>(w);
        layer->rect_height = static_cast<float>(h);
        layer->size.static_value.x = w;
        layer->size.static_value.y = h;
        layer->origin_x = static_cast<float>(ox);
        layer->origin_y = static_cast<float>(oy);
        layer->origin_prop.static_value.x = ox;
        layer->origin_prop.static_value.y = oy;
        layer->in_time = 0.0;
        layer->out_time = title.duration;
        title.layers.push_back(layer);
        return layer;
    }

    std::shared_ptr<Layer> rect(const std::string &name, double x, double y,
                                double w, double h, uint32_t color,
                                double radius = 0.0, double ox = 0.5,
                                double oy = 0.5)
    {
        auto layer = base(name, LayerType::SolidRect, x, y, w, h, ox, oy);
        layer->corner_radius = layer->corner_radius_tl = layer->corner_radius_tr =
            layer->corner_radius_br = layer->corner_radius_bl =
                static_cast<float>(radius);
        layer->corner_radius_locked = true;
        layer->fill_color = color;
        set_channels(layer->fill_color_a, layer->fill_color_r,
                     layer->fill_color_g, layer->fill_color_b, color);
        return layer;
    }

    std::shared_ptr<Layer> ellipse(const std::string &name, double x, double y,
                                   double diameter, uint32_t color)
    {
        auto layer = rect(name, x, y, diameter, diameter, color);
        layer->type = LayerType::Shape;
        layer->shape_type = ShapeType::Ellipse;
        return layer;
    }

    /* A fixed text box. x/y is the origin point selected by align + oy. */
    std::shared_ptr<Layer> text(const std::string &name, const std::string &value,
                                double x, double y, double w, double h,
                                const char *family, const char *style, int size,
                                uint32_t color, Align align = Left,
                                double tracking = 0.0)
    {
        const double ox = align == Left ? 0.0 : (align == Center ? 0.5 : 1.0);
        auto layer = base(name, LayerType::Text, x, y, w, h, ox, 0.5);
        layer->text_content = value;
        layer->expose_text = true;
        layer->font_family = family;
        layer->font_style = style;
        layer->font_bold = std::string(style).find("Bold") != std::string::npos &&
                           std::string(style).find("Semi") == std::string::npos;
        layer->font_size = size;
        layer->font_size_prop.static_value = size;
        layer->char_tracking = static_cast<float>(tracking);
        layer->char_tracking_prop.static_value = tracking;
        layer->text_color = color;
        set_channels(layer->text_color_a, layer->text_color_r,
                     layer->text_color_g, layer->text_color_b, color);
        layer->align_h = align;
        layer->align_v = 1;
        layer->text_overflow_mode = 2; /* shrink long text to the box */
        refresh_rich_text(*layer);
        return layer;
    }

    /* A text box whose width follows its content, growing away from the
     * aligned edge. Backgrounds attached to it follow the live text. */
    std::shared_ptr<Layer> hug(const std::string &name, const std::string &value,
                               double x, double y, double h, const char *family,
                               const char *style, int size, uint32_t color,
                               Align align = Left, double tracking = 0.0,
                               double max_width = 1400.0)
    {
        auto layer = text(name, value, x, y, 100.0, h, family, style, size,
                          color, align, tracking);
        QFont font(QString::fromUtf8(family));
        font.setStyleName(QString::fromUtf8(style));
        font.setPixelSize(size);
        font.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
        const double natural = std::ceil(
            QFontMetricsF(font).horizontalAdvance(QString::fromStdString(value)));
        const double width = std::clamp(natural, 1.0, max_width);
        layer->rect_width = static_cast<float>(width);
        layer->size.static_value.x = width;
        layer->text_box_width_to_text = true;
        layer->max_text_box_width = static_cast<float>(max_width);
        layer->max_text_box_width_overridden = true;
        return layer;
    }

    static void refresh_rich_text(Layer &layer)
    {
        layer.rich_text = rich_text_document_from_layer_defaults(layer);
        rich_text_document_ensure_canonical(layer);
        rich_text_document_sync_layer_mirrors(layer);
    }

    static void wrap(Layer &layer)
    {
        layer.text_overflow_mode = 0;
        refresh_rich_text(layer);
    }

    static void plate(Layer &layer, uint32_t color, double pad_x, double pad_y,
                      double radius = 0.0)
    {
        LayerEffect effect;
        effect.type = LayerEffectType::BackgroundColor;
        effect.enabled = true;
        effect.effect_owned_style_loaded = true;
        effect.effect_fill_type = 0;
        effect.effect_color = color;
        set_channels(effect.color_a, effect.color_r, effect.color_g,
                     effect.color_b, color);
        effect.effect_opacity = 1.0f;
        effect.opacity_prop.static_value = 1.0;
        effect.effect_padding_left = effect.effect_padding_right =
            static_cast<float>(pad_x);
        effect.effect_padding_top = effect.effect_padding_bottom =
            static_cast<float>(pad_y);
        effect.padding_left_prop.static_value = pad_x;
        effect.padding_right_prop.static_value = pad_x;
        effect.padding_top_prop.static_value = pad_y;
        effect.padding_bottom_prop.static_value = pad_y;
        effect.effect_corner_radius_tl = effect.effect_corner_radius_tr =
            effect.effect_corner_radius_br = effect.effect_corner_radius_bl =
                static_cast<float>(radius);
        effect.corner_radius_tl_prop.static_value = radius;
        effect.corner_radius_tr_prop.static_value = radius;
        effect.corner_radius_br_prop.static_value = radius;
        effect.corner_radius_bl_prop.static_value = radius;
        layer.effects.push_back(effect);
    }

    static void shadow(Layer &layer)
    {
        LayerEffect effect;
        effect.type = LayerEffectType::DropShadow;
        effect.enabled = true;
        effect.effect_owned_style_loaded = true;
        effect.blend_mode = EffectBlendMode::Multiply;
        effect.effect_color = 0xFF000000;
        set_channels(effect.color_a, effect.color_r, effect.color_g,
                     effect.color_b, effect.effect_color);
        effect.effect_opacity = 0.55f;
        effect.opacity_prop.static_value = 0.55;
        effect.effect_distance = 3.0f;
        effect.distance_prop.static_value = 3.0;
        effect.effect_angle = 135.0f;
        effect.angle_prop.static_value = 135.0;
        effect.effect_size = 14.0f;
        effect.size_prop.static_value = 14.0;
        layer.effects.push_back(effect);
    }

    static LayerTransition transition(LayerTransitionType type,
                                      LayerTransitionEdge edge,
                                      LayerTransitionDirection direction,
                                      double duration, double amount)
    {
        LayerTransition result;
        result.id = TitleDataStore::make_uuid();
        result.type = type;
        result.edge = edge;
        result.direction = direction;
        result.duration = duration;
        result.offset = amount;
        result.scale_from = 0.86;
        result.easing = edge == LayerTransitionEdge::In ? EasingType::EaseOut
                                                        : EasingType::EaseIn;
        switch (type) {
        case LayerTransitionType::Wipe: result.display_name = "Wipe"; break;
        case LayerTransitionType::Slide: result.display_name = "Slide"; break;
        case LayerTransitionType::Scale: result.display_name = "Scale"; break;
        default: result.display_name = "Fade"; break;
        }
        return result;
    }

    /* delay: seconds after the title start; lead: seconds before its end. */
    void animate(const std::shared_ptr<Layer> &layer, LayerTransitionType type,
                 LayerTransitionDirection direction, double delay, double lead,
                 double duration = 0.6, double amount = 60.0)
    {
        layer->in_time = delay;
        layer->out_time = title.duration - lead;
        const LayerTransitionDirection out_direction = direction;
        layer->transitions.clear();
        layer->transitions.push_back(transition(
            type, LayerTransitionEdge::In, direction, duration, amount));
        layer->transitions.push_back(transition(
            type, LayerTransitionEdge::Out, out_direction, duration * 0.75, amount));
    }

    void fade(const std::shared_ptr<Layer> &layer, double delay, double lead,
              double duration = 0.6)
    {
        animate(layer, LayerTransitionType::Opacity, LayerTransitionDirection::None,
                delay, lead, duration);
    }

    void wipe(const std::shared_ptr<Layer> &layer, double delay, double lead,
              LayerTransitionDirection from = LayerTransitionDirection::Left,
              double duration = 0.55)
    {
        animate(layer, LayerTransitionType::Wipe, from, delay, lead, duration);
    }

    /* Direction names the side the layer travels in from. */
    void slide(const std::shared_ptr<Layer> &layer, LayerTransitionDirection from,
               double delay, double lead, double amount = 60.0,
               double duration = 0.6)
    {
        animate(layer, LayerTransitionType::Slide, from, delay, lead, duration, amount);
    }

    void pop(const std::shared_ptr<Layer> &layer, double delay, double lead,
             double duration = 0.55)
    {
        animate(layer, LayerTransitionType::Scale, LayerTransitionDirection::None,
                delay, lead, duration);
    }

    /* Level-meter bars: grow with the intro and keep moving while looping. */
    void meter(double center_x, double baseline_y, int count, double bar_width,
               double gap, double height, uint32_t color, double delay,
               double lead, bool looping)
    {
        const double span = count * bar_width + (count - 1) * gap;
        const double first = center_x - span * 0.5 + bar_width * 0.5;
        for (int i = 0; i < count; ++i) {
            const double rest = 0.35 + 0.65 * std::abs(std::sin(i * 1.7 + 0.6));
            auto bar = rect("Meter Bar " + std::to_string(i + 1),
                            first + i * (bar_width + gap), baseline_y,
                            bar_width, height, color, bar_width * 0.5, 0.5, 1.0);
            bar->scale.static_value = {1.0, rest, 1.0};
            bar->scale_lock = false;
            fade(bar, delay + i * 0.03, lead, 0.35);
            if (!looping)
                continue;
            constexpr int steps = 8;
            for (int step = 0; step <= steps; ++step) {
                VectorKeyframe key;
                /* Keyframes count from the layer's In point. */
                key.time = title.loop_start - bar->in_time +
                           (title.loop_end - title.loop_start) * step / steps;
                const double level = (step == 0 || step == steps)
                    ? rest
                    : 0.2 + 0.8 * std::abs(std::sin(i * 2.3 + step * 1.9));
                key.value = {1.0, level, 1.0};
                key.easing = EasingType::EaseInOut;
                bar->scale.keyframes.push_back(key);
            }
        }
    }
};

void hold_at(Title &title, double duration, double pause)
{
    title.duration = duration;
    title.playback_mode = 2;
    title.pause_time = pause;
    title.loop_start = pause;
    title.loop_end = pause;
}

void loop_between(Title &title, double duration, double start, double end)
{
    title.duration = duration;
    title.playback_mode = 1;
    title.loop_type = 0;
    title.loop_start = start;
    title.loop_end = end;
    title.pause_time = start;
}

using Dir = LayerTransitionDirection;

void build_minimal(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1101: {
        hold_at(t, 7.0, 3.0);
        auto line = b.rect("Accent Line", 132, 888, 5, 112, kMinimalAccent, 2.5);
        b.wipe(line, 0.0, 0.0, Dir::Down);
        auto name = b.hug("Name", main, 164, 862, 70, kMinimalFont, "Semibold", 54, kWhite);
        Builder::shadow(*name);
        b.slide(name, Dir::Left, 0.2, 0.15, 36);
        auto role = b.hug("Role", "Creative Director", 164, 920, 44, kMinimalFont, "Light", 31, kGrey);
        Builder::shadow(*role);
        b.slide(role, Dir::Left, 0.35, 0.1, 36);
        break;
    }
    case 1102: {
        hold_at(t, 7.0, 3.0);
        auto headline = b.text("Title", main, 960, 492, 1600, 140, kMinimalFont, "Light", 104, kWhite, Center);
        Builder::shadow(*headline);
        b.slide(headline, Dir::Down, 0.1, 0.15, 30, 0.8);
        auto rule = b.rect("Accent Rule", 960, 586, 140, 4, kMinimalAccent, 2.0);
        b.wipe(rule, 0.45, 0.1);
        auto sub = b.text("Subtitle", "A SHORT SUPPORTING LINE", 960, 646, 1400, 50, kMinimalFont, "Regular", 29, kGrey, Center, 7.0);
        Builder::shadow(*sub);
        b.fade(sub, 0.65, 0.0, 0.7);
        break;
    }
    case 1103: {
        hold_at(t, 6.0, 2.5);
        auto number = b.hug("Chapter Number", "01", 120, 130, 80, kMinimalFont, "Light", 68, kMinimalAccent);
        Builder::shadow(*number);
        b.fade(number, 0.0, 0.0);
        auto divider = b.rect("Divider", 238, 130, 2, 72, kWhite);
        b.wipe(divider, 0.2, 0.05, Dir::Down);
        auto label = b.hug("Chapter Label", "CHAPTER", 268, 108, 30, kMinimalFont, "Regular", 20, kGrey, Left, 6.0);
        Builder::shadow(*label);
        b.slide(label, Dir::Left, 0.3, 0.1, 24);
        auto name = b.hug("Chapter Title", main, 268, 146, 52, kMinimalFont, "Semibold", 38, kWhite);
        Builder::shadow(*name);
        b.slide(name, Dir::Left, 0.4, 0.15, 24);
        break;
    }
    case 1104: {
        hold_at(t, 9.0, 3.0);
        auto shade = b.rect("Shade", 960, 540, 1920, 1080, 0xB30E1014);
        b.fade(shade, 0.0, 0.0, 0.6);
        auto mark = b.rect("Accent Mark", 960, 300, 64, 5, kMinimalAccent, 2.5);
        b.wipe(mark, 0.25, 0.1);
        auto quote = b.text("Quote", main, 960, 525, 1320, 340, kMinimalFont, "Light", 74, kWhite, Center);
        Builder::wrap(*quote);
        b.slide(quote, Dir::Down, 0.35, 0.15, 28, 0.8);
        auto source = b.text("Attribution", "NAME SURNAME", 960, 780, 1200, 46, kMinimalFont, "Semibold", 26, kGrey, Center, 6.0);
        b.fade(source, 0.8, 0.1, 0.7);
        break;
    }
    case 1105: {
        hold_at(t, 6.0, 2.0);
        auto handle = b.hug("Handle", main, 1800, 976, 50, kMinimalFont, "Semibold", 34, kWhite, Right);
        Builder::shadow(*handle);
        b.slide(handle, Dir::Right, 0.15, 0.1, 40);
        auto caption = b.hug("Caption", "FOLLOW", 1800, 934, 28, kMinimalFont, "Regular", 19, kGrey, Right, 6.0);
        Builder::shadow(*caption);
        b.fade(caption, 0.4, 0.05);
        auto rule = b.rect("Accent Rule", 1800, 1012, 120, 3, kMinimalAccent, 1.5, 1.0, 0.5);
        b.wipe(rule, 0.0, 0.0, Dir::Right);
        break;
    }
    case 1106: {
        hold_at(t, 8.0, 3.0);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kPaper);
        b.wipe(background, 0.0, 0.0, Dir::Left, 0.7);
        auto headline = b.text("Headline", main, 960, 480, 1600, 160, kMinimalFont, "Light", 120, kInk, Center);
        b.slide(headline, Dir::Down, 0.45, 0.35, 34, 0.8);
        auto rule = b.rect("Accent Rule", 960, 590, 100, 5, kMinimalAccent, 2.5);
        b.wipe(rule, 0.75, 0.35);
        auto detail = b.text("Detail", "yourwebsite.com", 960, 660, 1400, 50, kMinimalFont, "Regular", 32, 0xFF5A5F68, Center, 2.0);
        b.fade(detail, 0.9, 0.35);
        break;
    }
    }
}

void build_broadcast(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1201: {
        hold_at(t, 8.0, 3.0);
        auto tab = b.rect("Red Tab", 110, 868, 16, 140, kRed, 0.0, 0.0, 0.5);
        b.wipe(tab, 0.0, 0.0, Dir::Up, 0.35);
        auto name = b.hug("Name", main, 154, 832, 68, kBroadcastFont, "Bold", 50, kNavy);
        Builder::plate(*name, kWhite, 28, 0);
        b.wipe(name, 0.2, 0.15);
        auto role = b.hug("Role", "POLITICAL CORRESPONDENT", 154, 902, 40, kBroadcastFont, "SemiBold", 27, kWhite, Left, 1.0);
        Builder::plate(*role, kNavy, 28, 2);
        b.wipe(role, 0.4, 0.05);
        break;
    }
    case 1202: {
        hold_at(t, 10.0, 3.0);
        auto bar = b.rect("Headline Bar", 960, 928, 1920, 112, kWhite);
        b.wipe(bar, 0.1, 0.1, Dir::Left, 0.5);
        auto strip = b.rect("Detail Strip", 960, 1010, 1920, 52, kNavy);
        b.wipe(strip, 0.3, 0.05, Dir::Left, 0.5);
        auto tag = b.hug("Breaking Tag", "BREAKING NEWS", 124, 840, 62, kBroadcastFont, "Bold", 40, kWhite, Left, 2.0);
        Builder::plate(*tag, kRed, 28, 2);
        b.slide(tag, Dir::Down, 0.55, 0.2, 40, 0.45);
        auto headline = b.text("Headline", main, 96, 928, 1728, 80, kBroadcastFont, "SemiBold", 58, kNavy);
        b.slide(headline, Dir::Down, 0.5, 0.25, 34, 0.5);
        auto detail = b.text("Detail", "Further details are expected within the hour", 96, 1010, 1728, 40, kBroadcastFont, "Regular", 28, kIce);
        b.fade(detail, 0.8, 0.25, 0.5);
        break;
    }
    case 1203: {
        hold_at(t, 8.0, 2.5);
        auto live = b.rect("Live Box", 96, 108, 150, 76, kRed, 0.0, 0.0, 0.5);
        b.pop(live, 0.0, 0.0, 0.4);
        auto dot = b.ellipse("Live Dot", 126, 108, 16, kWhite);
        b.fade(dot, 0.25, 0.1, 0.3);
        auto label = b.text("Live Label", "LIVE", 146, 108, 88, 52, kBroadcastFont, "Bold", 38, kWhite);
        b.fade(label, 0.2, 0.1, 0.35);
        auto place = b.hug("Location", main, 272, 108, 76, kBroadcastFont, "SemiBold", 38, kWhite, Left, 2.0);
        Builder::plate(*place, kNavy, 26, 0);
        b.wipe(place, 0.35, 0.15);
        break;
    }
    case 1204: {
        hold_at(t, 10.0, 3.5);
        auto panel = b.rect("Side Panel", 1180, 540, 740, 1080, 0xF20B1F3A, 0.0, 0.0, 0.5);
        b.slide(panel, Dir::Right, 0.0, 0.0, 740, 0.65);
        auto header = b.hug("Header", "COMING UP", 1250, 190, 66, kBroadcastFont, "Bold", 44, kWhite, Left, 3.0, 560);
        Builder::plate(*header, kRed, 22, 2);
        b.slide(header, Dir::Right, 0.35, 0.25, 90);
        const std::string items[3] = {main, "The weekend weather outlook", "Sport: the final countdown"};
        const char *times[3] = {"NEXT", "21:30", "22:00"};
        for (int i = 0; i < 3; ++i) {
            const double y = 340 + i * 215;
            auto when = b.text("Time " + std::to_string(i + 1), times[i], 1250, y, 560, 40, kBroadcastFont, "Bold", 28, 0xFFFF5A6C, Left, 2.0);
            b.slide(when, Dir::Right, 0.55 + i * 0.15, 0.2, 80);
            auto item = b.text("Item " + std::to_string(i + 1), items[i], 1250, y + 76, 580, 106, kBroadcastFont, "SemiBold", 42, kWhite);
            Builder::wrap(*item);
            b.slide(item, Dir::Right, 0.62 + i * 0.15, 0.2, 80);
            auto rule = b.rect("Rule " + std::to_string(i + 1), 1250, y + 158, 580, 2, kNavySoft, 0.0, 0.0, 0.5);
            b.wipe(rule, 0.7 + i * 0.15, 0.15);
        }
        break;
    }
    case 1205: {
        hold_at(t, 8.0, 3.0);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kNavy);
        b.fade(background, 0.0, 0.0, 0.45);
        auto band = b.rect("Centre Band", 960, 520, 1920, 300, kNavySoft);
        b.wipe(band, 0.15, 0.15, Dir::Left, 0.6);
        auto tag = b.hug("Tag", "SPECIAL BULLETIN", 160, 300, 58, kBroadcastFont, "Bold", 36, kWhite, Left, 4.0);
        Builder::plate(*tag, kRed, 24, 2);
        b.slide(tag, Dir::Left, 0.45, 0.2, 120);
        auto headline = b.text("Headline", main, 160, 520, 1600, 180, kBroadcastFont, "Bold", 138, kWhite);
        b.slide(headline, Dir::Left, 0.55, 0.25, 160, 0.7);
        auto summary = b.text("Summary", "Live results, analysis and reaction from across the country", 160, 750, 1600, 60, kBroadcastFont, "Regular", 40, kIce);
        b.fade(summary, 0.85, 0.2);
        auto rule = b.rect("Bottom Rule", 160, 870, 1600, 8, kRed, 0.0, 0.0, 0.5);
        b.wipe(rule, 0.9, 0.15, Dir::Left, 0.8);
        break;
    }
    case 1206: {
        hold_at(t, 6.0, 2.0);
        auto programme = b.hug("Programme", main, 1800, 100, 54, kBroadcastFont, "Bold", 32, kWhite, Right, 2.0, 700);
        Builder::plate(*programme, kNavy, 24, 2);
        b.wipe(programme, 0.15, 0.1, Dir::Right);
        auto accent = b.rect("Accent", 1824, 132, 140, 6, kRed, 0.0, 1.0, 0.5);
        b.wipe(accent, 0.0, 0.0, Dir::Right);
        break;
    }
    }
}

void build_podcast(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1301:
    case 1302: {
        const bool guest = id == 1302;
        const uint32_t accent = guest ? kMint : kCoral;
        hold_at(t, 8.0, 3.0);
        auto chip = b.hug("Chip", guest ? "GUEST" : "HOST", 142, 792, 40, kPodcastFont, "Bold", 25, kPlum, Left, 4.0);
        Builder::plate(*chip, accent, 20, 2, 22);
        b.pop(chip, 0.35, 0.15);
        auto name = b.hug("Name", main, 150, 866, 76, kPodcastFont, "Bold", 54, kPlum);
        Builder::plate(*name, kCream, 34, 4, 30);
        b.slide(name, Dir::Left, 0.0, 0.05, 90);
        auto role = b.hug("Role", guest ? "Author and researcher" : "Your weekly storyteller", 150, 944, 42, kPodcastFont, "Regular", 28, kCream);
        Builder::plate(*role, 0xE61F1735, 22, 4, 18);
        b.slide(role, Dir::Left, 0.25, 0.1, 70);
        break;
    }
    case 1303: {
        hold_at(t, 8.0, 3.0);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kPlum);
        b.fade(background, 0.0, 0.0, 0.5);
        auto sun = b.ellipse("Coral Circle", 1650, 170, 620, kCoral);
        b.pop(sun, 0.15, 0.15, 0.9);
        auto moon = b.ellipse("Mint Circle", 190, 960, 360, kMint);
        b.pop(moon, 0.3, 0.1, 0.9);
        auto episode = b.hug("Episode Number", "EPISODE 01", 960, 340, 50, kPodcastFont, "Bold", 28, kPlum, Center, 5.0);
        Builder::plate(*episode, kMint, 26, 4, 28);
        b.pop(episode, 0.45, 0.25);
        auto headline = b.text("Episode Title", main, 960, 505, 1450, 200, kPodcastFont, "Bold", 112, kCream, Center);
        b.slide(headline, Dir::Down, 0.55, 0.3, 50, 0.7);
        auto show = b.text("Show Name", "THE LATE CONVERSATION", 960, 660, 1200, 48, kPodcastFont, "Regular", 32, kLilac, Center, 6.0);
        b.fade(show, 0.8, 0.25);
        b.meter(960, 850, 17, 14, 12, 90, kCoral, 0.8, 0.2, false);
        break;
    }
    case 1304: {
        hold_at(t, 7.0, 2.5);
        auto card = b.rect("Topic Card", 960, 540, 1320, 470, kCream, 44.0);
        b.pop(card, 0.0, 0.0, 0.5);
        auto label = b.hug("Label", "NOW TALKING ABOUT", 960, 370, 46, kPodcastFont, "Bold", 25, kCream, Center, 4.0);
        Builder::plate(*label, kCoral, 26, 4, 26);
        b.slide(label, Dir::Up, 0.25, 0.15, 30);
        auto topic = b.text("Topic", main, 960, 560, 1130, 240, kPodcastFont, "Bold", 76, kPlum, Center);
        Builder::wrap(*topic);
        b.slide(topic, Dir::Down, 0.4, 0.2, 34);
        auto rule = b.rect("Accent Rule", 960, 715, 160, 8, kMint, 4.0);
        b.wipe(rule, 0.65, 0.15);
        break;
    }
    case 1305: {
        hold_at(t, 6.0, 2.0);
        auto icon = b.ellipse("Icon Circle", 764, 950, 96, kCoral);
        b.pop(icon, 0.0, 0.0);
        auto symbol = b.text("Icon Symbol", "+", 764, 946, 60, 70, kPodcastFont, "Bold", 56, kCream, Center);
        b.fade(symbol, 0.2, 0.05, 0.35);
        auto handle = b.hug("Handle", main, 858, 932, 46, kPodcastFont, "Bold", 36, kPlum, Left, 0.0, 700);
        Builder::plate(*handle, kCream, 26, 2, 22);
        b.slide(handle, Dir::Left, 0.2, 0.1, 40);
        auto prompt = b.hug("Prompt", "FOLLOW THE SHOW", 858, 984, 32, kPodcastFont, "Bold", 19, kCream, Left, 4.0, 700);
        Builder::plate(*prompt, 0xE61F1735, 26, 2, 16);
        b.slide(prompt, Dir::Left, 0.35, 0.05, 40);
        break;
    }
    case 1306: {
        loop_between(t, 9.0, 2.0, 7.0);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kPlum);
        b.fade(background, 0.0, 0.0, 0.5);
        auto ring = b.ellipse("Coral Circle", 960, 330, 170, kCoral);
        b.pop(ring, 0.2, 0.2, 0.7);
        auto left = b.rect("Pause Left", 936, 330, 24, 72, kCream, 6.0);
        b.fade(left, 0.5, 0.2, 0.35);
        auto right = b.rect("Pause Right", 984, 330, 24, 72, kCream, 6.0);
        b.fade(right, 0.55, 0.2, 0.35);
        auto message = b.text("Message", main, 960, 530, 1500, 150, kPodcastFont, "Bold", 100, kCream, Center);
        b.slide(message, Dir::Down, 0.45, 0.35, 40, 0.7);
        auto detail = b.text("Detail", "Grab a drink, the conversation continues shortly", 960, 650, 1400, 54, kPodcastFont, "Regular", 34, kLilac, Center);
        b.fade(detail, 0.7, 0.3);
        b.meter(960, 900, 25, 14, 12, 130, kMint, 0.8, 0.2, true);
        break;
    }
    }
}

/* ── Scene-mask windows ──────────────────────────────────────────────
 * Each window is a thin frame, a dark idle fill and the scene-mask layer on
 * top. Until an OBS scene is assigned the window reads as an empty screen. */
void window(Builder &b, const std::string &name, double x, double y, double w,
            double h, uint32_t frame, double delay,
            Dir from = Dir::Left, double border = 4.0)
{
    if (border > 0.0) {
        auto edge = b.rect(name + " Frame", x, y, w + border * 2.0,
                           h + border * 2.0, frame);
        b.wipe(edge, delay, 0.1, from, 0.6);
    }
    auto idle = b.rect(name + " Idle", x, y, w, h, 0xFF1B2437);
    b.wipe(idle, delay, 0.1, from, 0.6);
    auto mask = b.rect(name, x, y, w, h, 0xFF2D3A55);
    mask->use_as_scene_mask = true;
    b.wipe(mask, delay, 0.1, from, 0.6);
}

std::shared_ptr<Layer> label(const std::shared_ptr<Layer> &layer)
{
    layer->expose_text = false; /* fixed wording, kept out of the cue table */
    return layer;
}

constexpr uint32_t kStudio = 0xFF0A101C;
constexpr uint32_t kSlate = 0xFF152036;
constexpr uint32_t kElectric = 0xFF2F7BFF;
constexpr uint32_t kSteel = 0xFF9FB3D1;

/* Name strap anchored to its left edge: name plate with a role line below. */
void panel_strap(Builder &b, const std::string &who, const std::string &name,
                 const std::string &role, double x, double y, double delay,
                 int size = 34, double max_width = 760.0)
{
    auto first = b.hug(who + " Name", name, x + 18, y, size + 18, kBroadcastFont,
                       "Bold", size, kStudio, Left, 0.5, max_width);
    Builder::plate(*first, kWhite, 18, 0);
    b.wipe(first, delay, 0.15);
    auto second = b.hug(who + " Role", role, x + 18, y + (size + 18) * 0.5 + (size * 0.5 + 6), size + 0,
                        kBroadcastFont, "SemiBold", size * 2 / 3, kWhite, Left, 1.0, max_width);
    Builder::plate(*second, kElectric, 18, 0);
    b.wipe(second, delay + 0.15, 0.1);
}

void panel_backdrop(Builder &b)
{
    auto background = b.rect("Studio Background", 960, 540, 1920, 1080, kStudio);
    b.fade(background, 0.0, 0.0, 0.45);
}

void build_panel(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    hold_at(t, 10.0, 3.5);
    switch (id) {
    case 1401: {
        panel_backdrop(b);
        window(b, "Window 1 (Left)", 498, 480, 904, 508, kElectric, 0.15, Dir::Left);
        window(b, "Window 2 (Right)", 1422, 480, 904, 508, kElectric, 0.25, Dir::Right);
        auto tag = label(b.hug("Programme Tag", "THE PANEL", 72, 116, 60, kBroadcastFont, "Bold", 36, kWhite, Left, 4.0));
        Builder::plate(*tag, kRed, 22, 2);
        b.slide(tag, Dir::Left, 0.3, 0.1, 60);
        panel_strap(b, "Guest 1", "Anna Marinou", "Political analyst", 46, 768, 0.7);
        panel_strap(b, "Guest 2", "Petros Alexiou", "Economist", 970, 768, 0.8);
        auto bar = b.rect("Topic Bar", 960, 978, 1920, 108, kSlate);
        b.wipe(bar, 0.5, 0.05, Dir::Left, 0.6);
        auto accent = b.rect("Topic Accent", 54, 978, 12, 60, kElectric);
        b.wipe(accent, 0.8, 0.1, Dir::Down, 0.35);
        auto topic = b.text("Topic", main, 88, 978, 1780, 70, kBroadcastFont, "SemiBold", 48, kWhite);
        b.slide(topic, Dir::Down, 0.85, 0.2, 24, 0.5);
        break;
    }
    case 1402: {
        panel_backdrop(b);
        auto tag = label(b.hug("Programme Tag", "ROUND TABLE", 960, 142, 52, kBroadcastFont, "Bold", 30, kWhite, Center, 5.0));
        Builder::plate(*tag, kRed, 22, 2);
        b.slide(tag, Dir::Up, 0.3, 0.1, 30);
        auto headline = b.text("Headline", main, 960, 250, 1760, 100, kBroadcastFont, "Bold", 68, kWhite, Center);
        b.slide(headline, Dir::Down, 0.45, 0.2, 30);
        const char *names[3] = {"Anna Marinou", "Petros Alexiou", "Sofia Lambrou"};
        const char *roles[3] = {"Host", "Economist", "Correspondent"};
        for (int i = 0; i < 3; ++i) {
            const double x = 336 + i * 624;
            window(b, "Window " + std::to_string(i + 1), x, 560, 592, 333, kElectric,
                   0.2 + i * 0.12, Dir::Up);
            panel_strap(b, "Guest " + std::to_string(i + 1), names[i], roles[i],
                        x - 300, 777, 0.75 + i * 0.12, 30, 560.0);
        }
        auto rule = b.rect("Bottom Rule", 40, 962, 1840, 6, kElectric, 0.0, 0.0, 0.5);
        b.wipe(rule, 0.9, 0.1, Dir::Left, 0.8);
        break;
    }
    case 1403: {
        panel_backdrop(b);
        auto title = b.hug("Headline", main, 960, 62, 64, kBroadcastFont, "Bold", 40, kWhite, Center, 5.0);
        Builder::plate(*title, kRed, 30, 2);
        b.slide(title, Dir::Up, 0.2, 0.1, 40);
        const char *names[4] = {"Anna Marinou", "Petros Alexiou", "Sofia Lambrou", "Nikos Ioannou"};
        for (int i = 0; i < 4; ++i) {
            const double x = 548 + (i % 2) * 824;
            const double y = 348 + (i / 2) * 468;
            window(b, "Window " + std::to_string(i + 1), x, y, 808, 454, kElectric,
                   0.2 + i * 0.1, i % 2 ? Dir::Right : Dir::Left, 3.0);
            auto name = b.hug("Guest " + std::to_string(i + 1) + " Name", names[i],
                              x - 404 + 34, y + 227 - 44, 48, kBroadcastFont, "Bold", 30, kWhite, Left, 0.5, 700);
            Builder::plate(*name, 0xE60A101C, 16, 0);
            b.wipe(name, 0.75 + i * 0.1, 0.15);
        }
        break;
    }
    case 1404: {
        panel_backdrop(b);
        window(b, "Window 1 (Studio)", 668, 500, 1232, 693, kElectric, 0.15, Dir::Left);
        window(b, "Window 2 (Guest Top)", 1590, 311, 560, 315, kElectric, 0.3, Dir::Right);
        window(b, "Window 3 (Guest Bottom)", 1590, 689, 560, 315, kElectric, 0.4, Dir::Right);
        auto tag = label(b.hug("Programme Tag", "TONIGHT", 74, 96, 52, kBroadcastFont, "Bold", 30, kWhite, Left, 5.0));
        Builder::plate(*tag, kRed, 22, 2);
        b.slide(tag, Dir::Left, 0.3, 0.1, 60);
        auto host = b.hug("Studio Name", "Anna Marinou", 94, 801, 52, kBroadcastFont, "Bold", 34, kStudio, Left, 0.5, 900);
        Builder::plate(*host, kWhite, 18, 0);
        b.wipe(host, 0.75, 0.15);
        const char *names[2] = {"Petros Alexiou", "Sofia Lambrou"};
        for (int i = 0; i < 2; ++i) {
            auto name = b.hug("Guest " + std::to_string(i + 1) + " Name", names[i],
                              1334, 439 + i * 378, 40, kBroadcastFont, "Bold", 26, kWhite, Left, 0.5, 500);
            Builder::plate(*name, kElectric, 12, 0);
            b.wipe(name, 0.85 + i * 0.1, 0.15);
        }
        auto bar = b.rect("Topic Bar", 960, 962, 1816, 100, kSlate);
        b.wipe(bar, 0.5, 0.05);
        auto topic = b.text("Topic", main, 84, 962, 1750, 66, kBroadcastFont, "SemiBold", 46, kWhite);
        b.slide(topic, Dir::Down, 0.85, 0.2, 22, 0.5);
        break;
    }
    case 1405: {
        panel_backdrop(b);
        window(b, "Window 1 (Content)", 704, 486, 1312, 738, kElectric, 0.15, Dir::Left);
        window(b, "Window 2 (Presenter)", 1628, 255, 490, 276, kElectric, 0.35, Dir::Right);
        auto side = b.rect("Notes Panel", 1628, 635, 498, 440, kSlate);
        b.wipe(side, 0.45, 0.1, Dir::Up);
        auto name = b.text("Presenter Name", "Sofia Lambrou", 1409, 456, 440, 50, kBroadcastFont, "Bold", 36, kWhite);
        b.slide(name, Dir::Right, 0.7, 0.2, 40);
        auto role = b.text("Presenter Role", "Data editor", 1409, 502, 440, 36, kBroadcastFont, "Regular", 25, kSteel);
        b.slide(role, Dir::Right, 0.78, 0.2, 40);
        const char *notes[3] = {"Revenue up four percent", "Spending held flat", "Debt falls next year"};
        for (int i = 0; i < 3; ++i) {
            const double y = 590 + i * 92;
            auto dot = b.rect("Bullet " + std::to_string(i + 1), 1415, y, 12, 12, kElectric);
            b.pop(dot, 0.95 + i * 0.15, 0.15, 0.35);
            auto note = b.text("Point " + std::to_string(i + 1), notes[i], 1442, y, 410, 44, kBroadcastFont, "SemiBold", 28, kWhite);
            b.slide(note, Dir::Right, 0.95 + i * 0.15, 0.2, 40, 0.45);
        }
        auto rule = b.rect("Headline Accent", 54, 962, 12, 80, kRed);
        b.wipe(rule, 0.6, 0.1, Dir::Down, 0.35);
        auto headline = b.text("Headline", main, 86, 962, 1780, 80, kBroadcastFont, "Bold", 58, kWhite);
        b.slide(headline, Dir::Down, 0.7, 0.2, 26);
        break;
    }
    case 1406: {
        window(b, "Window 1 (Full Frame)", 960, 540, 1920, 1080, kElectric, 0.0, Dir::Left, 0.0);
        window(b, "Window 2 (Inset)", 1552, 270, 608, 342, kWhite, 0.45, Dir::Right, 5.0);
        auto live = label(b.hug("Live Tag", "LIVE", 118, 110, 56, kBroadcastFont, "Bold", 36, kWhite, Left, 3.0));
        Builder::plate(*live, kRed, 22, 2);
        b.pop(live, 0.4, 0.15);
        auto place = b.hug("Location", "PIRAEUS", 244, 110, 56, kBroadcastFont, "SemiBold", 32, kWhite, Left, 3.0, 700);
        Builder::plate(*place, kStudio, 22, 2);
        b.wipe(place, 0.55, 0.15);
        auto inset = b.hug("Inset Name", "Studio", 1266, 487, 42, kBroadcastFont, "Bold", 26, kStudio, Left, 1.0, 560);
        Builder::plate(*inset, kWhite, 14, 0);
        b.wipe(inset, 0.9, 0.15);
        auto caption = b.hug("Caption", main, 124, 914, 74, kBroadcastFont, "Bold", 50, kStudio, Left, 0.0, 1500);
        Builder::plate(*caption, kWhite, 28, 0);
        b.wipe(caption, 0.7, 0.15);
        auto reporter = b.hug("Reporter", "Giorgos Nikolaou, reporting", 124, 975, 44, kBroadcastFont, "SemiBold", 28, kWhite, Left, 0.5, 1200);
        Builder::plate(*reporter, kElectric, 28, 0);
        b.wipe(reporter, 0.85, 0.1);
        break;
    }
    }
}

constexpr uint32_t kIndigo = 0xFF15123B;
constexpr uint32_t kIndigoSoft = 0xFF252061;
constexpr uint32_t kViolet = 0xFF6C4CFF;
constexpr uint32_t kTeal = 0xFF2EE6B6;
constexpr uint32_t kMist = 0xFFC9C6F5;

void event_backdrop(Builder &b)
{
    auto background = b.rect("Background", 960, 540, 1920, 1080, kIndigo);
    b.fade(background, 0.0, 0.0, 0.45);
    auto large = b.ellipse("Violet Circle", 1790, 90, 560, 0x806C4CFF);
    b.pop(large, 0.1, 0.1, 0.9);
    auto small = b.ellipse("Teal Circle", 1570, 330, 120, kTeal);
    b.pop(small, 0.3, 0.1, 0.8);
}

void build_events(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    switch (id) {
    case 1501: {
        hold_at(t, 8.0, 3.0);
        auto block = b.rect("Accent Block", 110, 896, 18, 152, kTeal, 0.0, 0.0, 0.5);
        b.wipe(block, 0.0, 0.0, Dir::Up, 0.4);
        auto tag = b.hug("Session Tag", "KEYNOTE", 154, 794, 36, kEventFont, "Bold", 21, kIndigo, Left, 4.0);
        Builder::plate(*tag, kTeal, 16, 2, 6);
        b.slide(tag, Dir::Up, 0.45, 0.15, 24);
        auto name = b.hug("Name", main, 156, 862, 80, kEventFont, "Bold", 54, kWhite);
        Builder::plate(*name, kIndigo, 28, 0, 8);
        b.wipe(name, 0.2, 0.1);
        auto role = b.hug("Role", "Urban planner, University of Patras", 156, 944, 52, kEventFont, "Regular", 29, kIndigo);
        Builder::plate(*role, kWhite, 28, 0, 8);
        b.wipe(role, 0.35, 0.05);
        break;
    }
    case 1502: {
        hold_at(t, 9.0, 3.5);
        event_backdrop(b);
        auto event = b.hug("Event Name", "CITY SUMMIT 2027", 160, 190, 40, kEventFont, "Bold", 28, kTeal, Left, 6.0);
        b.slide(event, Dir::Left, 0.35, 0.1, 40);
        auto session = b.text("Session Title", main, 160, 490, 1380, 360, kEventFont, "Bold", 98, kWhite);
        Builder::wrap(*session);
        b.slide(session, Dir::Down, 0.45, 0.3, 44, 0.75);
        auto rule = b.rect("Accent Rule", 160, 730, 220, 8, kViolet, 4.0, 0.0, 0.5);
        b.wipe(rule, 0.75, 0.15);
        auto speaker = b.text("Speaker", "with Dr. Katerina Vlachou", 160, 800, 1200, 56, kEventFont, "Regular", 38, kMist);
        b.fade(speaker, 0.9, 0.2);
        auto when = b.hug("Time and Room", "10:30  |  MAIN HALL", 184, 912, 66, kEventFont, "Bold", 28, kIndigo, Left, 3.0);
        Builder::plate(*when, kTeal, 24, 0, 33);
        b.pop(when, 1.05, 0.15);
        break;
    }
    case 1503: {
        hold_at(t, 12.0, 4.0);
        event_backdrop(b);
        auto heading = b.text("Heading", main, 160, 170, 1300, 110, kEventFont, "Bold", 78, kWhite);
        b.slide(heading, Dir::Left, 0.25, 0.2, 60);
        const char *times[4] = {"09:00", "10:30", "12:15", "14:00"};
        const char *sessions[4] = {"Registration and coffee", "Keynote: cities for people", "Panel: moving without cars", "Workshops"};
        for (int i = 0; i < 4; ++i) {
            const double y = 365 + i * 160;
            const double delay = 0.5 + i * 0.16;
            auto row = b.rect("Row " + std::to_string(i + 1), 960, y, 1600, 132, i == 1 ? kViolet : kIndigoSoft, 16.0);
            b.slide(row, Dir::Right, delay, 0.1, 120);
            auto when = b.text("Time " + std::to_string(i + 1), times[i], 208, y, 220, 60, kEventFont, "Bold", 42, kTeal);
            b.slide(when, Dir::Right, delay + 0.06, 0.15, 120);
            auto what = b.text("Session " + std::to_string(i + 1), sessions[i], 460, y, 1260, 60, kEventFont, "Semibold", 40, kWhite);
            b.slide(what, Dir::Right, delay + 0.12, 0.15, 120);
        }
        break;
    }
    case 1504: {
        loop_between(t, 10.0, 2.0, 8.0);
        event_backdrop(b);
        auto event = b.text("Event Name", "CITY SUMMIT 2027", 960, 340, 1400, 44, kEventFont, "Bold", 30, kTeal, Center, 8.0);
        b.slide(event, Dir::Up, 0.35, 0.2, 30);
        auto headline = b.text("Headline", main, 960, 480, 1600, 150, kEventFont, "Bold", 100, kWhite, Center);
        b.slide(headline, Dir::Down, 0.45, 0.35, 40, 0.7);
        auto next = b.text("Next Up", "Next: Keynote at 10:30 in the Main Hall", 960, 610, 1400, 56, kEventFont, "Regular", 36, kMist, Center);
        b.fade(next, 0.7, 0.3);
        b.meter(960, 830, 9, 22, 20, 60, kViolet, 0.8, 0.2, true);
        break;
    }
    case 1505: {
        hold_at(t, 10.0, 3.5);
        auto background = b.rect("Background", 960, 540, 1920, 1080, kIndigo);
        b.fade(background, 0.0, 0.0, 0.45);
        window(b, "Window 1 (Slides)", 696, 468, 1296, 729, kViolet, 0.15, Dir::Left);
        window(b, "Window 2 (Speaker)", 1636, 244, 498, 280, kTeal, 0.35, Dir::Right);
        auto event = b.text("Event Name", "CITY SUMMIT 2027", 1390, 764, 496, 40, kEventFont, "Bold", 24, kTeal, Left, 4.0);
        b.fade(event, 0.8, 0.2);
        auto hashtag = b.text("Hashtag", "#SUMMIT2027", 1390, 812, 496, 40, kEventFont, "Regular", 28, kMist);
        b.fade(hashtag, 0.9, 0.2);
        auto name = b.text("Speaker Name", "Dr. Katerina Vlachou", 1390, 438, 496, 50, kEventFont, "Bold", 34, kWhite);
        b.slide(name, Dir::Right, 0.65, 0.2, 40);
        auto role = b.text("Speaker Role", "University of Patras", 1390, 484, 496, 38, kEventFont, "Regular", 25, kMist);
        b.slide(role, Dir::Right, 0.72, 0.2, 40);
        auto bar = b.rect("Session Bar", 960, 964, 1824, 108, kIndigoSoft, 14.0);
        b.wipe(bar, 0.5, 0.05);
        auto session = b.text("Session Title", main, 92, 964, 1740, 72, kEventFont, "Semibold", 46, kWhite);
        b.slide(session, Dir::Down, 0.8, 0.2, 22, 0.5);
        break;
    }
    case 1506: {
        hold_at(t, 9.0, 3.5);
        event_backdrop(b);
        auto heading = b.text("Heading", main, 960, 300, 1600, 110, kEventFont, "Bold", 70, kWhite, Center);
        b.slide(heading, Dir::Down, 0.35, 0.25, 40);
        for (int i = 0; i < 4; ++i) {
            const double x = 330 + i * 420;
            const double delay = 0.6 + i * 0.12;
            auto card = b.rect("Partner Card " + std::to_string(i + 1), x, 610, 390, 250, kWhite, 22.0);
            b.pop(card, delay, 0.1);
            auto name = b.text("Partner " + std::to_string(i + 1), "PARTNER " + std::to_string(i + 1), x, 610, 340, 70, kEventFont, "Bold", 40, kIndigo, Center, 2.0);
            b.fade(name, delay + 0.2, 0.15, 0.4);
        }
        auto footer = b.text("Footer", "citysummit.example", 960, 880, 1200, 48, kEventFont, "Regular", 32, kMist, Center, 2.0);
        b.fade(footer, 1.1, 0.2);
        break;
    }
    case 1507: {
        hold_at(t, 7.0, 2.5);
        auto hashtag = b.hug("Hashtag", main, 1830, 94, 60, kEventFont, "Bold", 34, kIndigo, Right, 1.0, 700);
        Builder::plate(*hashtag, kTeal, 26, 0, 10);
        b.slide(hashtag, Dir::Right, 0.1, 0.1, 60);
        auto wifi = b.hug("Wi-Fi", "Wi-Fi: Summit-Guest  |  welcome2027", 1830, 158, 46, kEventFont, "Regular", 23, kWhite, Right, 0.5, 900);
        Builder::plate(*wifi, 0xE615123B, 22, 0, 8);
        b.slide(wifi, Dir::Right, 0.3, 0.05, 60);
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
    if (template_id < 1200)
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
    const std::function<std::string(const Title &)> &screenshot)
{
    /* Bump to rewrite the installed built-ins after changing a design. */
    const QByteArray current_version("103");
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

    bool complete = true;
    for (const BuiltinTemplate &entry : builtin_templates()) {
        const QString collection = QString::fromUtf8(entry.series);
        root.mkpath(collection);
        const QString path = QDir(root.filePath(collection))
                                 .filePath(QString::fromUtf8(entry.file_name));
        if (!refresh && QFileInfo::exists(path))
            continue;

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
        if (screenshot)
            metadata.screenshot_png_base64 = screenshot(*title);
        title->preview_screenshot_png_base64 = metadata.screenshot_png_base64;

        std::string error;
        complete &= store.export_title(title->id, path.toStdString(), metadata, &error);
        store.delete_title(title->id);
        store.save();
    }

    if (refresh && complete) {
        QFile file(version_path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(current_version);
    }
}

} // namespace fxm::templates
