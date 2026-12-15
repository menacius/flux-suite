#include "builtin-templates-kit.h"

/* Stinger transitions, one for every built-in series. Each covers the whole
 * frame at the transition point, where OBS cuts from Scene A to Scene B, and
 * is transparent before and after. */
namespace fxm::templates::kit {

namespace {

constexpr double kDuration = 1.6;
constexpr double kPoint = 0.8;

void stinger_document(Title &title)
{
    title.duration = kDuration;
    title.graphic_type = TitleGraphicType::Stinger;
    title.playback_mode = 0;
    title.cue_end_behavior = 1;
    set_stinger_transition_point_seconds(title, kPoint);
    title.stinger_alpha_output = true;
    title.stinger_audio_enabled = false;
    title.stinger_render_mode = StingerRenderMode::ProceduralLive;
    title.stinger_switch_mode = StingerSwitchMode::SwitchAtPoint;
    title.stinger_editor_background = StingerEditorBackground::FollowSwitchPoint;
}

/* A panel that travels horizontally: in from `from`, holds over the frame
 * centre (plus `offset`) around the transition point, then leaves to `to`.
 * `lag` delays the whole move, for staggered layers. */
std::shared_ptr<Layer> sweep(Builder &b, const std::string &name, double w,
                             double h, uint32_t color, double from, double to,
                             double offset = 0.0, double lag = 0.0,
                             double y = 540.0, double angle = 0.0)
{
    auto layer = b.rect(name, from + offset, y, w, h, color);
    layer->rotation.static_value = angle;
    const double cover = 960.0 + offset;
    keys(layer->position, {{0.05 + lag, from + offset, y},
                           {0.68 + lag, cover, y},
                           {0.92 + lag, cover, y},
                           {1.52 + lag, to + offset, y}});
    return layer;
}

/* Vertical counterpart of sweep(). */
std::shared_ptr<Layer> rise(Builder &b, const std::string &name, double w,
                            double h, uint32_t color, double from, double to,
                            double offset = 0.0, double lag = 0.0)
{
    auto layer = b.rect(name, 960, from + offset, w, h, color);
    const double cover = 540.0 + offset;
    keys(layer->position, {{0.05 + lag, 960, from + offset},
                           {0.68 + lag, 960, cover},
                           {0.92 + lag, 960, cover},
                           {1.52 + lag, 960, to + offset}});
    return layer;
}

/* Brand mark shown only while the frame is covered. */
template <typename Layerish>
void flash(const Layerish &layer, double lead_in = 0.58)
{
    keys(layer->opacity, {{0.0, 0.0}, {lead_in, 0.0}, {lead_in + 0.14, 1.0},
                          {0.94, 1.0}, {1.06, 0.0}});
}

constexpr uint32_t kNavyDeep = 0xFF0B1F3A;
constexpr uint32_t kBroadcastRed = 0xFFD7142A;
constexpr uint32_t kPaperLight = 0xFFF5F3EF;
constexpr uint32_t kGold = 0xFFE8B04B;
constexpr uint32_t kInkDark = 0xFF14161A;

} // namespace

void build_stinger(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    stinger_document(t);
    switch (id) {
    case 1190: { /* Minimal: a gold line leads a paper panel across. */
        sweep(b, "Ink Panel", 2100, 1200, kInkDark, -1100, 3020, 0.0, 0.06);
        sweep(b, "Paper Panel", 2100, 1200, kPaperLight, -1100, 3020);
        sweep(b, "Gold Edge", 14, 1200, kGold, -1100, 3020, 1057.0);
        auto rule = b.rect("Centre Rule", 960, 540, 140, 4, kGold, 2.0);
        flash(rule);
        break;
    }
    case 1290: { /* Broadcast: slanted navy panel with red and white edges. */
        sweep(b, "Navy Panel", 2700, 2400, kNavyDeep, -1500, 3420, 0.0, 0.0, 540, -12);
        sweep(b, "Red Edge", 120, 2400, kBroadcastRed, -1500, 3420, 1410, 0.0, 540, -12);
        sweep(b, "White Edge", 26, 2400, kWhite, -1500, 3420, 1500, 0.0, 540, -12);
        auto mark = b.text("Programme", main, 960, 520, 1600, 120, kBroadcastFont, "Bold", 96, kWhite, Center, 4.0);
        flash(mark);
        auto line = b.rect("Programme Rule", 960, 610, 220, 8, kBroadcastRed);
        flash(line);
        break;
    }
    case 1390: { /* Podcast: three discs grow from the centre and shrink away. */
        const uint32_t colors[3] = {kCoral, kMint, kPlum};
        const char *names[3] = {"Coral Disc", "Mint Disc", "Plum Disc"};
        for (int i = 0; i < 3; ++i) {
            auto disc = b.ellipse(names[i], 960, 540, 2300, colors[i]);
            const double lag = i * 0.08;
            keys_scale(*disc, {{0.02 + lag, 0.0}, {0.62 + lag, 1.0},
                               {0.9 + (2 - i) * 0.06, 1.0}, {1.45 + (2 - i) * 0.05, 0.0}});
        }
        auto mark = b.text("Show Name", main, 960, 540, 1500, 110, kPodcastFont, "Bold", 84, kCream, Center, 2.0);
        flash(mark, 0.62);
        break;
    }
    case 1490: { /* TV Panel: horizontal blinds close from the right. */
        for (int i = 0; i < 6; ++i)
            sweep(b, "Blind " + std::to_string(i + 1), 2080, 182,
                  i % 2 ? kSlate : kStudio, 3040, -1140, 0.0, i * 0.02, 90 + i * 180);
        sweep(b, "Electric Edge", 18, 1080, kElectric, 3000, -1100, -1000);
        auto tag = b.hug("Programme Tag", main, 960, 540, 80, kBroadcastFont, "Bold", 54, kWhite, Center, 5.0);
        Builder::plate(*tag, kRed, 30, 4);
        flash(tag, 0.66);
        break;
    }
    case 1590: { /* Events: indigo panel rises with a violet circle. */
        rise(b, "Teal Panel", 2000, 1200, kTeal, 1700, -620, 0.0, 0.0);
        rise(b, "Indigo Panel", 2000, 1200, kIndigo, 1700, -620, 0.0, 0.05);
        auto circle = b.ellipse("Violet Circle", 1500, 300, 700, 0xCC6C4CFF);
        keys_scale(*circle, {{0.3, 0.0}, {0.72, 1.0}, {0.9, 1.0}, {1.2, 0.0}});
        auto mark = b.text("Event Name", main, 960, 560, 1500, 100, kEventFont, "Bold", 76, kWhite, Center, 6.0);
        flash(mark, 0.62);
        break;
    }
    case 1690: { /* Live Events: fast diagonal colour slashes. */
        /* The night panel covers the frame; the slashes run ahead of it. */
        const uint32_t colors[4] = {0xFF0C0714, 0xFFFFB627, 0xFFFF2E88, 0xFF8A3FFC};
        const char *names[4] = {"Night Panel", "Amber Slash", "Magenta Slash", "Purple Slash"};
        const double widths[4] = {2900, 160, 300, 260};
        const double offsets[4] = {0, 1640, 1880, 2180};
        for (int i = 0; i < 4; ++i)
            sweep(b, names[i], widths[i], 2600, colors[i], -1700 - 2200, 3620, offsets[i],
                  0.0, 540, 18);
        auto mark = b.text("Event Name", main, 960, 540, 1700, 140, "Segoe UI", "Black", 104, kWhite, Center, 2.0);
        flash(mark, 0.64);
        break;
    }
    case 1790: { /* Seminars: a paper sheet slides up behind an orange rule. */
        rise(b, "Navy Panel", 2000, 1100, 0xFF15294D, 1660, -580, 0.0, 0.05);
        rise(b, "Paper Panel", 2000, 1100, 0xFFF6F4EF, 1660, -580);
        rise(b, "Orange Rule", 1920, 12, 0xFFEF7D3C, 1660, -580, -556);
        auto mark = b.text("Seminar Name", main, 960, 520, 1600, 110, "Georgia", "Bold", 74, 0xFF15294D, Center);
        flash(mark, 0.66);
        auto rule = b.rect("Mark Rule", 960, 610, 160, 6, 0xFFEF7D3C);
        flash(rule, 0.66);
        break;
    }
    case 1890: { /* Virtual Sets: 3D shutter slats turn to face the camera. */
        constexpr int count = 8;
        const double width = 1920.0 / count;
        for (int i = 0; i < count; ++i) {
            auto slat = b.rect("Slat " + std::to_string(i + 1), width * (i + 0.5), 540,
                               width + 8.0, 1200, i % 2 ? 0xFF1A2B4A : 0xFF233A63);
            place_3d(*slat, width * (i + 0.5), 540, 0.0);
            slat->double_sided = true;
            slat->backface_culling = false;
            /* Flat colour: the turn itself carries the depth. */
            slat->material_accepts_lights = false;
            slat->material_casts_shadows = false;
            const double lag = i * 0.022;
            keys(slat->rotation_y, {{0.0, 90.0}, {0.05 + lag, 90.0}, {0.62 + lag, 0.0},
                                    {0.92 + lag * 0.5, 0.0}, {1.5, -90.0}});
        }
        auto line = b.rect("Blue Line", 960, 540, 1920, 6, 0xFF4FA3FF);
        keys_scale_x(*line, {{0.0, 0.0}, {0.62, 0.0}, {0.8, 1.0}, {0.92, 1.0}, {1.1, 0.0}});
        auto mark = b.text("Set Name", main, 960, 470, 1600, 100, kMinimalFont, "Semibold", 70, kWhite, Center, 6.0);
        flash(mark, 0.66);
        break;
    }
    }
}

} // namespace fxm::templates::kit
