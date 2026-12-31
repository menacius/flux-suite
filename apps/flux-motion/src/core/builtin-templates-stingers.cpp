#include "builtin-templates-kit.h"

/* Stinger transitions, one for every built-in series. Each covers the whole
 * frame at the transition point, where OBS cuts from Scene A to Scene B, and
 * is transparent before and after. */
namespace fxm::templates::kit {

namespace {

constexpr double kDuration = 1.6;
constexpr double kPoint = 0.8;

} // namespace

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

namespace {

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
    keys(layer->opacity, {{0.0, 0.0}, {lead_in, 0.0}, {lead_in + 0.12, 1.0},
                          {0.86, 1.0}, {0.97, 0.0}});
}

} // namespace

void build_stinger(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    stinger_document(t);
    switch (id) {
    case 1190: { /* Minimal: a hairline leads a plain sheet across. */
        sweep(b, "Ink Panel", 2100, 1200, kInk, -1100, 3020, 0.0, 0.05);
        sweep(b, "Paper Panel", 2100, 1200, 0xFFF4F5F6, -1100, 3020);
        sweep(b, "Hairline", 4, 1200, kMinimalAccent, -1100, 3020, 1052.0);
        break;
    }
    case 1290: { /* Broadcast: planes of navy, cut like the band's end. */
        const uint32_t colors[4] = {kWhite, kRed, 0xFF224C8B, kNavy};
        const char *names[4] = {"White Edge", "Red Edge", "Blue Plane", "Navy Plane"};
        const double offsets[4] = {214, 190, 100, 0};
        for (int i = 0; i < 4; ++i)
            sweep(b, names[i], 2700, 2400, colors[i], -1700, 3620, offsets[i], 0.0, 540, 16);
        flash(b.text("Programme", main, 960, 545, 1760, 340, kBroadcastFont, "Bold Condensed", 290, kWhite, Center, -4.0));
        break;
    }
    case 1390: { /* Podcast: the level meter fills the picture. */
        constexpr int count = 16;
        const double w = 1920.0 / count;
        for (int wave = 0; wave < 2; ++wave)
            for (int i = 0; i < count; ++i) {
                auto bar = b.rect(std::string(wave ? "Plum Bar " : "Coral Bar ") + std::to_string(i + 1),
                                  w * (i + 0.5), 1700, w + 2, 1140, wave ? kPlum : kCoral);
                const double x = w * (i + 0.5);
                const double lag = 0.16 * std::abs(std::sin(i * 1.7 + 0.6)) + wave * 0.1;
                keys(bar->position, {{0.02 + lag, x, 1700}, {0.42 + lag, x, 540}, {0.9 + lag * 0.4, x, 540},
                                     {1.28 + lag * 0.9, x, -620}});
            }
        flash(b.text("Show Name", main, 960, 540, 1760, 260, "Sitka Banner", "Bold", 200, kCream, Center, -4.0));
        break;
    }
    case 1490: { /* TV Panel: blinds close, the topic band crosses them. */
        for (int i = 0; i < 6; ++i)
            sweep(b, "Blind " + std::to_string(i + 1), 2080, 182,
                  i % 2 ? 0xFF1B2B4D : 0xFF0F1B33, 3040, -1140, 0.0, i * 0.018, 90 + i * 180);
        sweep(b, "Topic Band", 2080, 364, kElectric, -1100, 3040, 0.0, 0.05);
        flash(b.text("Programme", main, 960, 545, 1760, 260, kBroadcastFont, "Bold SemiCondensed", 220, kWhite, Center, -2.0));
        break;
    }
    case 1590: { /* Events: the tiles fill the frame and turn. */
        constexpr uint32_t kSky = 0xFFD9D6FF;
        const uint32_t backs[5] = {kViolet, kIndigoSoft, kTeal, kIndigo, kSky};
        const uint32_t fronts[5] = {kTeal, kViolet, kIndigo, kSky, kViolet};
        const double size = 384;
        /* The grounds first, so that they overlap under the shapes. */
        for (const bool shape : {false, true})
            for (int i = 0; i < 15; ++i) {
                const int column = i % 5, row = i / 5, kind = (i * 3 + row) % 5;
                const double x = column * size, y = row * size - 36, lag = (column + row) * 0.035;
                const double turn = (i % 4) * 90.0;
                auto layer = shape
                    ? quarter(b, numbered("Tile Shape", i), x, y, size, fronts[kind], i % 4)
                    : b.rect(numbered("Tile", i), x + size * 0.5, y + size * 0.5, size + 4, size + 4, backs[kind]);
                keys_scale(*layer, {{0.02 + lag, 0.0}, {0.36 + lag, 1.0}, {0.94 + lag, 1.0}, {1.28 + lag, 0.0}});
                if (shape)
                    keys(layer->rotation, {{0.02, turn - 90}, {0.7, turn}, {0.92, turn}, {1.55, turn + 90}});
            }
        auto band = b.rect("Name Band", 960, 540, 1928, 384, kIndigo);
        keys_scale_x(*band, {{0.0, 0.0}, {0.42, 0.0}, {0.7, 1.0}, {0.95, 1.0}, {1.15, 0.0}});
        flash(b.text("Event Name", main, 960, 540, 1720, 230, kEventFont, "Semibold", 180, kWhite, Center, -4.0));
        break;
    }
    case 1690: { /* Live Events: torn poster colours at speed. */
        /* The night panel covers the frame; the slashes run ahead of it. */
        const uint32_t colors[3] = {0xFF120A1C, 0xFFFFB627, 0xFFFF2E88};
        const char *names[3] = {"Night Panel", "Amber Slash", "Pink Slash"};
        const double widths[3] = {2900, 240, 420};
        const double offsets[3] = {0, 1560, 1890};
        for (int i = 0; i < 3; ++i)
            sweep(b, names[i], widths[i], 2600, colors[i], -1700 - 2200, 3620, offsets[i],
                  0.0, 540, 18);
        flash(b.text("Event Name", main, 960, 548, 1800, 400, "Bahnschrift", "Bold Condensed", 340, 0xFFFFB627, Center, -5.0));
        break;
    }
    case 1790: { /* Seminars: a printed sheet over a navy one. */
        rise(b, "Orange Sheet", 2000, 1100, 0xFFD9641E, 1660, -580);
        rise(b, "Navy Sheet", 2000, 1100, 0xFF15294D, 1660, -580, 0.0, 0.05);
        rise(b, "Paper Sheet", 2000, 1100, 0xFFFAFBFC, 1660, -580, 0.0, 0.1);
        flash(b.text("Seminar Name", main, 960, 536, 1720, 180, "Georgia", "Regular", 132, 0xFF15294D, Center, -3.0), 0.66);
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
        flash(b.text("Set Name", main, 960, 540, 1720, 230, kMinimalFont, "Semibold", 180, kWhite, Center, -4.0), 0.66);
        break;
    }
    }
}

} // namespace fxm::templates::kit
