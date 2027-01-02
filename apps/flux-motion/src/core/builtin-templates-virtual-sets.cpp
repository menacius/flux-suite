#include "builtin-templates-kit.h"

#include "asset-path-provider.h"
#include "object3d-mesh.h"

#include <QDir>

#include <cmath>

/* Virtual Sets: 3D studios built from Blender models (see
 * tools/virtual_sets), PBR materials and textures, lit by title lights.
 *
 * Every set is one graphic with several cameras. In OBS, add the graphic once
 * per camera angle and pick the camera in each source's Camera setting; cut
 * between the sources for multicam. People are placed with scene masks: each
 * talent position is an upright plane where the keyed camera scene shows, set
 * behind the furniture so desks, tables and lecterns stand in front of them.
 *
 * Layout units are metres, converted to title units (kUnit per metre): X to
 * the right of the set centre, Y up from the floor, Z away from the camera. */
namespace fxm::templates::kit {

namespace {

QString &asset_root_override()
{
    static QString root;
    return root;
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kUnit = 200.0;   /* title units per metre */
constexpr double kFloorY = 1000.0;

struct V3 {
    double x, y, z;
};

V3 world(double x, double y, double z)
{
    return {960.0 + x * kUnit, kFloorY - y * kUnit, z * kUnit};
}

std::string asset(const char *relative)
{
    return QDir::toNativeSeparators(
        QDir(virtual_set_asset_root()).filePath(QString::fromUtf8(relative)))
        .toStdString();
}

void set_color(AnimatedProperty &a, AnimatedProperty &r, AnimatedProperty &g,
               AnimatedProperty &b, uint32_t color)
{
    set_channels(a, r, g, b, color);
}

/* Static layer for the whole set: no In/Out transitions. */
void hold_whole(Builder &b, Layer &layer)
{
    layer.in_time = 0.0;
    layer.out_time = b.title.duration;
    layer.transitions.clear();
    layer.expose_text = false;
}

/* A model from the models folder standing on the floor point (x, y, z),
 * turned by `turn` degrees around the vertical axis. */
std::shared_ptr<Layer> model(Builder &b, const std::string &name, const char *file,
                             double x, double y, double z, double turn = 0.0)
{
    const std::string path = asset((std::string("models/") + file + ".obj").c_str());
    const object3d::ModelInfo info = object3d::read_model_info(path);
    auto layer = b.base(name, LayerType::Object3D, 0, 0, 100, 100, 0.5, 0.5);
    hold_whole(b, *layer);
    layer->object3d_primitive = Object3DPrimitive::Custom;
    layer->object3d_model_path = path;
    layer->shape_type = ShapeType::Rectangle;
    layer->outline_enabled = false;
    layer->stroke_width = 0.0f;
    layer->stroke_width_prop.static_value = 0.0;
    layer->lock_aspect_ratio = false;
    layer->geometry_extrusion_enabled = true;
    layer->geometry_extrusion_direction = 1;
    layer->geometry_bevel_enabled = false;
    layer->fill_color = kWhite;
    set_color(layer->fill_color_a, layer->fill_color_r, layer->fill_color_g,
              layer->fill_color_b, kWhite);

    double cx = 0.0, cy = -0.5, cz = 0.0;
    double largest = 1.0;
    if (info.loaded) {
        object3d::apply_model_base_size(*layer, info);
        object3d::apply_model_material(*layer, info);
        largest = std::max({info.size_x, info.size_y, info.size_z, 1.0e-6});
        cx = info.center_x;
        cy = info.center_y;
        cz = info.center_z;
    }
    const double factor = largest * kUnit / object3d::kModelBaseSize;
    layer->scale_lock = true;
    layer->scale.static_value = {factor, factor, factor};

    /* The layer sits at the centre of the model's box; turn that offset
     * from the model origin with the model. */
    const double radians = turn * kPi / 180.0;
    const double ox = cx * std::cos(radians) + cz * std::sin(radians);
    const double oz = -cx * std::sin(radians) + cz * std::cos(radians);
    const V3 base = world(x, y, z);
    place_3d(*layer, base.x + ox * kUnit, base.y + cy * kUnit, base.z + oz * kUnit);
    layer->rotation_y.static_value = turn;
    return layer;
}

/* A material of a model that can show a scene (a screen, the view of a
 * window). It keeps its own picture while none is chosen. */
void live_material(const std::shared_ptr<Layer> &layer, const char *material)
{
    ObjectMaterialEdit edit;
    edit.name = material;
    edit.emission_scene = true;
    layer->object3d_material_edits.push_back(edit);
}

/* A polished studio floor, one sheet around (0, z). `roughness` scales its
 * map: lower is more like a mirror. */
void polished_floor(Builder &b, double z, double w, double depth, const std::string &sheet,
                    double roughness)
{
    const V3 p = world(0, 0, z);
    auto layer = b.rect("Floor", p.x, p.y, w * kUnit, depth * kUnit, kWhite);
    hold_whole(b, *layer);
    place_3d(*layer, p.x, p.y, p.z);
    layer->double_sided = true;
    layer->backface_culling = false;
    layer->rotation_x.static_value = 90.0;
    layer->material_diffuse_map = asset(("textures/" + sheet + ".jpg").c_str());
    layer->material_roughness_map = asset(("textures/" + sheet + "_roughness.jpg").c_str());
    layer->material_roughness.static_value = roughness;
    layer->material_specular.static_value = 0.5;
    layer->material_planar_reflector = true;
}

/* A talent position: the keyed camera scene shows inside this upright plane.
 * (x, z) is the floor point under the person, bottom/top the visible span. */
std::shared_ptr<Layer> talent(Builder &b, const std::string &name, double x,
                              double z, double bottom, double top, double width,
                              double turn = 0.0)
{
    const V3 p = world(x, (bottom + top) * 0.5, z);
    auto layer = b.rect(name, p.x, p.y, width * kUnit, (top - bottom) * kUnit,
                        0xFF2D3A55);
    hold_whole(b, *layer);
    place_3d(*layer, p.x, p.y, p.z);
    layer->double_sided = true;
    layer->backface_culling = false;
    layer->rotation_y.static_value = turn;
    layer->use_as_scene_mask = true;
    /* The keyed picture keeps its own light; only the set is shaded. */
    layer->material_accepts_lights = false;
    layer->material_casts_shadows = false;
    layer->material_accepts_shadows = false;
    return layer;
}

/* Flat screen on the set that shows an OBS scene (slides, remote guest). */
std::shared_ptr<Layer> screen(Builder &b, const std::string &name, double x,
                              double y_bottom, double z, double w, double h,
                              double turn = 0.0)
{
    return talent(b, name, x, z, y_bottom, y_bottom + h, w, turn);
}

/* Branding text standing in the set. */
std::shared_ptr<Layer> sign(Builder &b, const std::string &name, const std::string &text,
                            double x, double y, double z, double height_m,
                            const char *family, const char *style, uint32_t color,
                            double tracking = 0.0, double width_m = 6.0)
{
    const V3 p = world(x, y, z);
    const int size = static_cast<int>(std::lround(height_m * kUnit * 1.35));
    auto layer = b.text(name, text, p.x, p.y, width_m * kUnit, height_m * kUnit * 1.6,
                        family, style, size, color, Center, tracking);
    hold_whole(b, *layer);
    layer->expose_text = true;
    place_3d(*layer, p.x, p.y, p.z);
    layer->material_accepts_lights = false;
    layer->material_casts_shadows = false;
    return layer;
}

/* Light layer at a world point aimed at another. */
void light(Builder &b, const std::string &name, TitleLightType type, V3 from,
           V3 to, uint32_t color, double intensity, bool shadows = false,
           double cone = 60.0)
{
    auto layer = make_light_layer(b.title, type);
    layer->name = name;
    layer->in_time = 0.0;
    layer->out_time = b.title.duration;
    layer->position.static_value = {from.x, from.y, from.z};
    layer->position_z.static_value = from.z;
    layer->position_3d.static_value = {from.x, from.y, from.z};
    layer->position_3d_path_enabled = true;
    layer->light.position.static_value = {0.0, 0.0, 0.0};
    layer->light.target.static_value = {to.x - from.x, to.y - from.y, to.z - from.z};
    layer->light.falloff = TitleLightFalloff::None;
    layer->light.intensity.static_value = intensity;
    set_channels(layer->light.color_a, layer->light.color_r, layer->light.color_g,
                 layer->light.color_b, color);
    layer->light.cone_angle.static_value = cone;
    layer->light.cone_feather.static_value = 60.0;
    layer->light.source_size.static_value = 120.0;
    layer->light.casts_shadows = shadows;
    layer->light.shadow_darkness.static_value = 45.0;
    layer->light.shadow_softness.static_value = 6.0;
    b.title.layers.push_back(layer);
}

/* Cameras: the first is the wide shot and the graphic's default camera. */
struct Shot {
    const char *id;
    const char *name;
    V3 eye;      /* metres */
    V3 target;   /* metres */
    double fov;  /* vertical degrees */
};

void cameras(Title &title, std::initializer_list<Shot> shots)
{
    title.cameras.clear();
    for (const Shot &shot : shots) {
        TitleCamera camera;
        camera.id = shot.id;
        camera.name = shot.name;
        camera.use_canvas_default = false;
        const V3 eye = world(shot.eye.x, shot.eye.y, shot.eye.z);
        const V3 target = world(shot.target.x, shot.target.y, shot.target.z);
        camera.position_x.static_value = eye.x;
        camera.position_y.static_value = eye.y;
        camera.position_z.static_value = eye.z;
        camera.position_3d.static_value = {eye.x, eye.y, eye.z};
        camera.target_x.static_value = target.x;
        camera.target_y.static_value = target.y;
        camera.target_z.static_value = target.z;
        camera.target_3d.static_value = {target.x, target.y, target.z};
        camera.field_of_view.static_value = shot.fov;
        camera.focal_length.static_value =
            title.height / (2.0 * std::tan(shot.fov * kPi / 360.0));
        camera.near_clip.static_value = 10.0;
        camera.far_clip.static_value = 20000.0;
        title.cameras.push_back(camera);
    }
    title.active_camera_id = title.cameras.front().id;
    title.active_camera.static_value = title.active_camera_id;
    title.active_camera.keyframes.clear();
}

/* The wide camera eases in when the set is cued, then holds. */
void dolly_in(Title &title, double distance_m)
{
    TitleCamera &wide = title.cameras.front();
    const double z = wide.position_z.static_value;
    keys(wide.position_z, {{0.0, z - distance_m * kUnit}, {1.2, z}}, EasingType::EaseOut);
}

void lighting(Title &title, uint32_t ambient, double ambient_percent)
{
    title.lighting_enabled = true;
    title.default_light_enabled = false;
    title.environment_enabled = true;
    title.environment_color = ambient;
    title.environment_intensity = ambient_percent;
}

/* ── Newsroom ────────────────────────────────────────────────────── */
void build_newsroom(Builder &b, const std::string &main)
{
    Title &t = b.title;
    polished_floor(b, 3.0, 20, 16, "news_floor", 0.55);
    model(b, "Studio", "news_room", 0, 0, 0);
    live_material(model(b, "Video Wall", "news_videowall", 0, 0, 0), "News_Wall");
    screen(b, "Wall Screen", 0, 1.2, 4.62, 2.65, 1.49);
    sign(b, "Programme Name", main, 0, 3.0, 4.6, 0.28, kBroadcastFont, "Bold", kWhite, 8.0);
    model(b, "Pillar Left", "news_pillar", -5.2, 0, 3.4);
    model(b, "Pillar Right", "news_pillar", 5.2, 0, 3.4);
    model(b, "Ring Light", "news_ceiling", 0, 4.1, 0);
    talent(b, "Presenter (Video Wall)", -2.7, 3.1, 0.0, 1.95, 0.95);
    talent(b, "Anchor 1 (Left)", -0.75, 1.15, 0.5, 1.62, 1.0);
    talent(b, "Anchor 2 (Right)", 0.75, 1.15, 0.5, 1.62, 1.0);
    model(b, "Anchor Desk", "news_desk", 0, 0, 0);

    lighting(t, 0xFFDDE6FF, 28.0);
    light(b, "Key Light", TitleLightType::Spot, world(-2.6, 4.7, -4.0), world(0, 0.9, 0.9), 0xFFFFF4E8, 85.0, true, 62.0);
    light(b, "Fill Light", TitleLightType::Point, world(4.0, 3.2, -4.0), world(0, 1.0, 1.0), 0xFFE6EEFF, 26.0);
    light(b, "Back Light", TitleLightType::Spot, world(0.0, 4.7, 4.4), world(0, 1.0, 1.0), 0xFFBBD4FF, 60.0, false, 70.0);
    light(b, "Wall Wash Left", TitleLightType::Spot, world(-7.0, 4.8, 4.0), world(-6.9, 2.0, 5.6), 0xFFFFC98F, 170.0, false, 95.0);
    light(b, "Wall Wash Right", TitleLightType::Spot, world(7.0, 4.8, 4.0), world(6.9, 2.0, 5.6), 0xFFFFC98F, 170.0, false, 95.0);

    cameras(t, {
        {"default", "Wide", {0.0, 1.75, -7.6}, {0.0, 1.35, 2.0}, 40.0},
        {"two-shot", "Two-Shot", {0.0, 1.35, -3.4}, {0.0, 1.2, 1.15}, 34.0},
        {"anchor-1", "Anchor 1 Close", {0.7, 1.3, -2.2}, {-0.75, 1.25, 1.15}, 20.0},
        {"anchor-2", "Anchor 2 Close", {-0.7, 1.3, -2.2}, {0.75, 1.25, 1.15}, 20.0},
        {"wall", "Video Wall", {1.4, 1.5, -2.6}, {-2.2, 1.45, 3.4}, 38.0},
    });
    dolly_in(t, 1.6);
}

/* ── News Studio ─────────────────────────────────────────────────── */
void build_news_studio(Builder &b, const std::string &main)
{
    Title &t = b.title;
    polished_floor(b, 0.4, 14, 11, "studio_floor", 0.6);
    live_material(model(b, "Studio", "studio_room", 0, 0, 0), "Morning_View");
    sign(b, "Programme Name", main, 0, 4.03, 5.2, 0.22, kBroadcastFont, "Bold", 0xFF1B2A44, 10.0);
    model(b, "Plant Left", "lounge_plant", -4.35, 0, 3.35, 20.0);
    model(b, "Plant Right", "lounge_plant", 4.55, 0, 3.35, 130.0);
    model(b, "Low Plant", "lounge_plant_low", 3.75, 0, 3.75, 40.0);
    model(b, "Display", "studio_screen", 2.9, 0, 2.4, 20.0);
    screen(b, "Live Screen", 2.886, 1.0, 2.36, 2.2, 1.2375, 20.0);
    talent(b, "Presenter (Screen)", 1.35, 2.0, 0.0, 1.95, 0.95);
    talent(b, "Anchor 1 (Left)", -1.5, 1.15, 0.5, 1.62, 1.0);
    talent(b, "Anchor 2 (Right)", -0.3, 1.15, 0.5, 1.62, 1.0);
    model(b, "Anchor Desk", "studio_desk", -0.9, 0, 0);

    lighting(t, 0xFFF2F4F8, 46.0);
    light(b, "Key Light", TitleLightType::Spot, world(-2.8, 4.0, -4.2), world(-0.3, 0.9, 1.0), 0xFFFFF6EA, 80.0, true, 70.0);
    light(b, "Fill Light", TitleLightType::Point, world(3.6, 3.0, -3.6), world(0, 1.0, 1.0), 0xFFF0F4FF, 32.0);
    light(b, "Morning Sun", TitleLightType::Spot, world(1.6, 2.6, 5.0), world(-0.4, 0.6, 0.6), 0xFFFFD9A6, 45.0, true, 80.0);
    light(b, "Wall Wash Left", TitleLightType::Spot, world(-4.6, 3.9, 0.8), world(-6.0, 1.8, 2.6), 0xFFFFE2BC, 45.0, false, 100.0);
    light(b, "Wall Wash Right", TitleLightType::Spot, world(4.6, 3.9, 0.8), world(6.0, 1.8, 2.6), 0xFFFFE2BC, 45.0, false, 100.0);

    cameras(t, {
        {"default", "Wide", {0.0, 1.7, -7.0}, {0.0, 1.5, 2.0}, 38.0},
        {"two-shot", "Two-Shot", {-0.9, 1.35, -3.4}, {-0.9, 1.22, 1.15}, 32.0},
        {"anchor-1", "Anchor 1 Close", {-0.4, 1.3, -2.2}, {-1.5, 1.25, 1.15}, 20.0},
        {"anchor-2", "Anchor 2 Close", {-1.5, 1.3, -2.2}, {-0.3, 1.25, 1.15}, 20.0},
        {"screen", "Presenter and Screen", {0.7, 1.5, -2.7}, {2.15, 1.35, 2.2}, 32.0},
    });
    dolly_in(t, 1.4);
}

/* ── News Centre ─────────────────────────────────────────────────── */
void build_news_centre(Builder &b, const std::string &main)
{
    Title &t = b.title;
    constexpr double deck = 0.055; /* the round stage */
    polished_floor(b, 3.0, 24, 22, "news_floor", 0.6);
    model(b, "Studio and Newsroom", "centre_room", 0, 0, 0);
    sign(b, "Programme Name", main, 0, 3.72, 4.44, 0.42, "Franklin Gothic Medium", "Regular", kWhite, 14.0);
    live_material(model(b, "Large Screen", "centre_screen", 3.7, 0, 2.7, 24.0), "Centre_Wall");
    talent(b, "Presenter (Screen)", 1.75, 2.0, 0.0, 1.95, 0.95);
    talent(b, "Anchor 1 (Left)", -1.5, 1.2, 0.5, 1.66, 1.0);
    talent(b, "Anchor 2 (Right)", -0.3, 1.2, 0.5, 1.66, 1.0);
    model(b, "Anchor Desk", "centre_desk", -0.9, deck, 0.1);

    lighting(t, 0xFFE2EAFB, 30.0);
    light(b, "Key Light", TitleLightType::Spot, world(-3.2, 4.6, -4.0), world(-0.6, 0.9, 1.0), 0xFFFFF5E9, 84.0, true, 66.0);
    light(b, "Fill Light", TitleLightType::Point, world(3.8, 3.2, -4.0), world(0, 1.0, 1.0), 0xFFE8F0FF, 28.0);
    light(b, "Back Light", TitleLightType::Spot, world(-0.6, 4.7, 4.0), world(-0.8, 1.0, 1.0), 0xFFCFE0FF, 55.0, false, 70.0);
    light(b, "Newsroom Left", TitleLightType::Point, world(-3.6, 3.5, 8.4), world(-3.6, 0.8, 8.4), 0xFFFFF3E2, 95.0);
    light(b, "Newsroom Right", TitleLightType::Point, world(3.6, 3.5, 8.4), world(3.6, 0.8, 8.4), 0xFFFFF3E2, 95.0);
    light(b, "Flank Left", TitleLightType::Spot, world(-6.0, 4.8, 1.2), world(-7.8, 1.8, 3.2), 0xFFFFDDB4, 80.0, false, 95.0);
    light(b, "Flank Right", TitleLightType::Spot, world(6.0, 4.8, 1.2), world(7.8, 1.8, 3.2), 0xFFFFDDB4, 80.0, false, 95.0);

    cameras(t, {
        {"default", "Wide", {0.3, 1.8, -7.0}, {0.3, 1.6, 2.0}, 38.0},
        {"two-shot", "Two-Shot", {-0.9, 1.4, -3.4}, {-0.9, 1.26, 1.2}, 32.0},
        {"anchor-1", "Anchor 1 Close", {-0.4, 1.35, -2.2}, {-1.5, 1.29, 1.2}, 20.0},
        {"anchor-2", "Anchor 2 Close", {-1.4, 1.35, -2.2}, {-0.3, 1.29, 1.2}, 20.0},
        {"screen", "Presenter and Screen", {0.9, 1.5, -2.9}, {2.85, 1.35, 2.4}, 36.0},
    });
    dolly_in(t, 1.5);
}

/* ── Current Affairs ─────────────────────────────────────────────── */
void build_current_affairs(Builder &b, const std::string &main)
{
    Title &t = b.title;
    constexpr double deck = 0.104; /* the round stage */
    polished_floor(b, 0.5, 18, 15, "stage_floor", 0.6);
    live_material(model(b, "Studio", "affairs_room", 0, 0, 0), "Affairs_Wall");
    sign(b, "Programme Name", main, 0, 3.86, 5.05, 0.34, kBroadcastFont, "Bold", 0xFFF6EFE2, 14.0, 4.6);
    /* Seats on a circle of 3.1 m around the horseshoe's centre. */
    struct Seat {
        const char *name;
        double turn;
    };
    const Seat seats[5] = {{"Guest 1 (Far Left)", -53.0}, {"Guest 2 (Left)", -27.0}, {"Host", 0.0},
                           {"Guest 3 (Right)", 27.0}, {"Guest 4 (Far Right)", 53.0}};
    for (const Seat &seat : seats) {
        const double a = seat.turn * kPi / 180.0;
        const auto at = [a](double radius) { return V3{radius * std::sin(a), 0, -0.6 + radius * std::cos(a)}; };
        const V3 chair = at(3.22), person = at(3.06);
        model(b, std::string("Chair ") + seat.name, "stage_chair", chair.x, deck, chair.z, seat.turn);
        talent(b, seat.name, person.x, person.z, deck + 0.45, deck + 1.5, 0.9, seat.turn);
    }
    model(b, "Table", "affairs_table", 0, deck, 0);

    lighting(t, 0xFFE9E4F2, 26.0);
    light(b, "Key Light", TitleLightType::Spot, world(-2.4, 4.8, -4.4), world(0, 0.9, 1.8), 0xFFFFF3E4, 80.0, true, 62.0);
    light(b, "Fill Light", TitleLightType::Point, world(3.4, 3.2, -4.0), world(0, 1.0, 1.6), 0xFFEDF0FF, 24.0);
    light(b, "Ring Light", TitleLightType::Spot, world(0, 4.0, 1.5), world(0, 0.0, 1.5), 0xFFFFF6EA, 46.0, false, 110.0);
    light(b, "Blue Rim", TitleLightType::Spot, world(-4.6, 4.6, 3.2), world(-1.4, 0.8, 1.6), 0xFF5E93FF, 50.0, false, 75.0);
    light(b, "Red Rim", TitleLightType::Spot, world(4.6, 4.6, 3.2), world(1.4, 0.8, 1.6), 0xFFFF6A62, 50.0, false, 75.0);

    cameras(t, {
        {"default", "Wide", {0.0, 2.0, -7.2}, {0.0, 1.55, 2.0}, 38.0},
        {"host", "Host Close", {0.0, 1.45, -1.6}, {0.0, 1.32, 2.45}, 20.0},
        {"guests-left", "Guests Left", {1.3, 1.5, -2.0}, {-1.9, 1.22, 1.75}, 28.0},
        {"guests-right", "Guests Right", {-1.3, 1.5, -2.0}, {1.9, 1.22, 1.75}, 28.0},
        {"table", "Table", {-3.0, 1.9, -3.4}, {0.3, 1.15, 1.9}, 36.0},
    });
    dolly_in(t, 1.5);
}

/* ── Talk Lounge ─────────────────────────────────────────────────── */
void build_lounge(Builder &b, const std::string &main)
{
    Title &t = b.title;
    live_material(model(b, "Room", "lounge_room", 0, 0, 0), "City_View");
    model(b, "Rug", "lounge_rug", 0, 0, 0.9);
    model(b, "Window", "lounge_window", -4.75, 0, 3.4);
    model(b, "Slat Wall", "lounge_slat_wall", 0.4, 0, 3.24);
    sign(b, "Show Name", main, 0.2, 3.62, 3.36, 0.24, "Georgia", "Bold", 0xFFFFE2B8, 6.0, 5.0);
    model(b, "Floor Lamp", "lounge_floor_lamp", -2.6, 0, 1.9, 20.0);
    model(b, "Plant", "lounge_plant", 3.35, 0, 2.35);
    model(b, "Low Plant", "lounge_plant_low", -3.0, 0, 2.75, 70.0);
    talent(b, "Host (Left Chair)", -1.25, 0.9, 0.45, 1.55, 0.95, -32.0);
    talent(b, "Guest (Right Chair)", 1.25, 0.9, 0.45, 1.55, 0.95, 32.0);
    model(b, "Host Chair", "lounge_armchair", -1.25, 0.012, 0.8, -32.0);
    model(b, "Guest Chair", "lounge_armchair", 1.25, 0.012, 0.8, 32.0);
    model(b, "Coffee Table", "lounge_coffee_table", 0, 0.012, 0.35);

    lighting(t, 0xFFFFEAD6, 24.0);
    light(b, "Key Light", TitleLightType::Spot, world(-1.8, 3.9, -3.8), world(0, 0.7, 0.8), 0xFFFFF0DC, 78.0, true, 60.0);
    light(b, "Fill Light", TitleLightType::Point, world(3.5, 2.5, -3.5), world(0, 0.8, 0.8), 0xFFEAF0FF, 16.0);
    light(b, "Lamp Glow", TitleLightType::Spot, world(-1.52, 1.62, 1.51), world(-1.52, 0.0, 1.51), 0xFFFFB46A, 55.0, false, 130.0);
    light(b, "Wall Wash", TitleLightType::Spot, world(0.4, 4.0, 1.9), world(0.4, 1.5, 3.2), 0xFFFFD6A8, 48.0, false, 100.0);
    light(b, "Pendant Glow", TitleLightType::Point, world(5.3, 1.95, 2.3), world(5.3, 1.2, 3.3), 0xFFFFC488, 26.0);
    light(b, "Window Wash", TitleLightType::Spot, world(-4.7, 4.0, 1.6), world(-4.7, 1.6, 3.3), 0xFFFFD6A8, 16.0, false, 100.0);

    cameras(t, {
        {"default", "Wide", {0.0, 1.45, -6.2}, {0.0, 0.95, 1.2}, 38.0},
        {"host", "Host Close", {1.1, 1.25, -1.5}, {-1.25, 1.05, 0.95}, 22.0},
        {"guest", "Guest Close", {-1.1, 1.25, -1.5}, {1.25, 1.05, 0.95}, 22.0},
        {"angle", "Angle Two-Shot", {-2.8, 1.55, -3.0}, {0.2, 0.95, 0.9}, 32.0},
    });
    dolly_in(t, 1.4);
}

/* ── Conference Stage ────────────────────────────────────────────── */
void build_stage(Builder &b, const std::string &main)
{
    Title &t = b.title;
    constexpr double deck = 0.44; /* riser height */
    polished_floor(b, 2.0, 22, 18, "stage_floor", 0.6);
    model(b, "Drapes", "stage_room", 0, 0, 0);
    model(b, "Stage Riser", "stage_riser", 0, 0, 1.6);
    model(b, "LED Column Left", "stage_led_column", -3.75, deck, 3.4);
    model(b, "LED Column Right", "stage_led_column", 3.75, deck, 3.4);
    model(b, "Screen Frame", "stage_screen_frame", 0, deck, 3.6);
    screen(b, "Slides", 0, deck + 1.25, 3.57, 5.2, 2.925);
    sign(b, "Event Name", main, 0, deck + 4.6, 3.6, 0.34, kEventFont, "Bold", kWhite, 10.0, 8.0);
    model(b, "Lighting Truss", "stage_truss", 0, 5.75, 1.8);
    talent(b, "Speaker (Lectern)", -2.6, 1.75, deck, deck + 1.95, 0.9, -20.0);
    model(b, "Lectern", "stage_lectern", -2.6, deck, 1.4, -20.0);
    const double seats[3] = {0.85, 1.65, 2.45};
    for (int i = 0; i < 3; ++i) {
        model(b, "Chair " + std::to_string(i + 1), "stage_chair", seats[i], deck, 2.65);
        talent(b, "Panelist " + std::to_string(i + 1), seats[i], 2.5,
               deck + 0.5, deck + 1.55, 0.75);
    }
    model(b, "Panel Table", "panel_table", 1.65, deck, 2.0);

    lighting(t, 0xFFD8DCFF, 26.0);
    light(b, "Key Light", TitleLightType::Spot, world(0.0, 6.5, -6.0), world(0, 1.2, 1.8), 0xFFFFF6EE, 72.0, true, 42.0);
    light(b, "Magenta Rim", TitleLightType::Spot, world(-4.6, 5.2, 3.2), world(-1.0, 0.4, 1.4), 0xFFFF4FA6, 45.0, false, 70.0);
    light(b, "Blue Rim", TitleLightType::Spot, world(4.6, 5.2, 3.2), world(1.0, 0.4, 1.4), 0xFF4F8BFF, 45.0, false, 70.0);
    light(b, "Drape Left", TitleLightType::Spot, world(-6.6, 0.3, 1.2), world(-5.6, 3.2, 4.3), 0xFFE03C9C, 230.0, false, 95.0);
    light(b, "Drape Right", TitleLightType::Spot, world(6.6, 0.3, 1.2), world(5.6, 3.2, 4.3), 0xFF3F6DFF, 260.0, false, 95.0);
    light(b, "House Fill", TitleLightType::Point, world(0.0, 3.0, -8.0), world(0, 1.0, 2.0), 0xFFEFF2FF, 14.0);

    cameras(t, {
        {"default", "Wide", {0.0, 2.3, -9.5}, {0.0, 2.0, 2.5}, 42.0},
        {"lectern", "Lectern Close", {-0.9, 1.95, -1.6}, {-2.6, 1.85, 1.75}, 20.0},
        {"panel", "Panel", {0.6, 1.8, -2.4}, {1.65, 1.45, 2.4}, 30.0},
        {"slides", "Slides", {0.0, 2.6, -3.8}, {0.0, 2.7, 3.6}, 32.0},
    });
    dolly_in(t, 2.0);
}

/* ── Solo Podcast ────────────────────────────────────────────────── */
void build_solo_podcast(Builder &b, const std::string &main)
{
    Title &t = b.title;
    model(b, "Room", "den_room", 0, 0, 0);
    sign(b, "Show Name", main, 1.5, 2.30, 2.72, 0.27, "Candara", "Bold", 0xFFFFE3B4, 0.0, 3.4);
    model(b, "Rug", "den_rug", 0.1, 0, 0.35);
    model(b, "Drawers and Shelves", "den_shelf", -2.3, 0, 2.46);
    model(b, "Record Cabinet", "den_cabinet", 1.62, 0, 2.44);
    live_material(model(b, "Television", "den_television", 2.36, 0.68, 2.42, -10.0), "Television_Picture");
    model(b, "Table Lamp", "podcast_table_lamp", 0.62, 0.68, 2.46);
    model(b, "Floor Lamp", "podcast_floor_lamp", -3.0, 0, 1.45);
    model(b, "Plant", "lounge_plant_low", 3.0, 0, 1.35, 60.0);
    model(b, "Chair", "den_chair", 0, 0.012, 0.92);
    talent(b, "Host", 0, 0.62, 0.45, 1.6, 1.15);
    model(b, "Desk", "den_desk", 0, 0.012, 0);
    model(b, "Microphone", "podcast_mic_arm", 0, 0.012, 0);

    lighting(t, 0xFFFFEBD6, 30.0);
    light(b, "Key Light", TitleLightType::Spot, world(-2.2, 2.6, -2.6), world(0.1, 0.8, 0.6), 0xFFFFF0DE, 66.0, true, 66.0);
    light(b, "Fill Light", TitleLightType::Point, world(2.6, 1.9, -2.8), world(0, 0.9, 0.6), 0xFFFFE8D2, 20.0);
    light(b, "Table Lamp Glow", TitleLightType::Point, world(0.62, 1.30, 2.30), world(0.62, 0.7, 2.4), 0xFFFFB878, 34.0);
    light(b, "Floor Lamp Glow", TitleLightType::Point, world(-2.92, 1.45, 1.35), world(-2.6, 0.9, 2.0), 0xFFFFB878, 40.0);
    light(b, "Wall Wash", TitleLightType::Spot, world(1.2, 2.7, 1.2), world(1.2, 1.5, 2.75), 0xFFFFD6AC, 40.0, false, 110.0);
    light(b, "Shelf Wash", TitleLightType::Spot, world(-1.6, 2.7, 0.9), world(-1.9, 1.3, 2.6), 0xFFFFD6AC, 36.0, false, 100.0);

    cameras(t, {
        {"default", "Wide", {0.35, 1.45, -4.15}, {0.05, 1.14, 1.0}, 36.0},
        {"host", "Host Close", {0.45, 1.24, -1.75}, {0.02, 1.16, 0.62}, 27.0},
        {"side", "Side", {-2.05, 1.35, -2.0}, {0.2, 1.17, 0.75}, 32.0},
        {"desk", "Over the Desk", {1.75, 1.75, -1.9}, {-0.1, 0.98, 0.5}, 33.0},
    });
    dolly_in(t, 0.7);
}

/* ── Podcast with Guests ─────────────────────────────────────────── */
void build_guest_podcast(Builder &b, const std::string &main)
{
    Title &t = b.title;
    constexpr double rug = 0.012;
    model(b, "Room", "living_room", 0, 0, 0);
    sign(b, "Show Name", main, 1.35, 2.44, 2.97, 0.25, "Constantia", "Bold Italic", 0xFF7A2F18, 0.0, 3.4);
    live_material(model(b, "Framed Screen", "living_screen", 1.35, 1.74, 3.0), "Framed_Screen");
    model(b, "Rug", "living_rug", 0.0, 0, 0.75);
    model(b, "Bookcase", "living_shelf", -2.05, 0, 2.80);
    model(b, "Sofa", "living_sofa", 1.35, 0, 2.48);
    model(b, "Floor Lamp", "podcast_floor_lamp", 2.95, 0, 2.35);
    model(b, "Plant", "living_plant", 3.65, 0, 1.9, 30.0);

    /* The host at one side, the guests at two desks end to end. */
    struct Place {
        const char *name, *desk, *mic;
        double x, z, turn;
    };
    const Place places[3] = {{"Host", "living_desk_host", "podcast_mic_left", -1.48, 0.42, -30.0},
                             {"Guest 1 (Left)", "living_desk_guest_1", "podcast_mic_left", 0.55, 0.845, 16.0},
                             {"Guest 2 (Right)", "living_desk_guest_2", "podcast_mic_right", 1.85, 0.472, 16.0}};
    for (const Place &p : places) {
        const double a = p.turn * kPi / 180.0;
        const auto behind = [&](double d) { return V3{p.x + d * std::sin(a), 0, p.z + d * std::cos(a)}; };
        const V3 chair = behind(0.84), person = behind(0.57);
        model(b, std::string(p.name) + " Chair", "den_chair", chair.x, rug, chair.z, p.turn);
        talent(b, p.name, person.x, person.z, 0.45, 1.6, 0.98, p.turn);
    }
    for (const Place &p : places) {
        model(b, std::string(p.name) + " Desk", p.desk, p.x, rug, p.z, p.turn);
        model(b, std::string(p.name) + " Microphone", p.mic, p.x, rug, p.z, p.turn);
    }

    lighting(t, 0xFFFFF2E2, 36.0);
    light(b, "Afternoon Sun", TitleLightType::Spot, world(-6.6, 2.55, -1.5), world(-1.2, 1.2, 2.7), 0xFFFFD6A6, 175.0, true, 60.0);
    /* The sun is small, so the window's bars draw on the wall. */
    t.layers.back()->light.source_size.static_value = 14.0;
    t.layers.back()->light.shadow_softness.static_value = 2.0;
    light(b, "Key Light", TitleLightType::Spot, world(-1.2, 2.8, -3.6), world(0.1, 0.8, 0.9), 0xFFFFF4E6, 50.0, true, 66.0);
    light(b, "Fill Light", TitleLightType::Point, world(2.8, 2.2, -3.2), world(0, 0.9, 0.9), 0xFFFFEEDC, 18.0);
    light(b, "Lamp Glow", TitleLightType::Point, world(2.89, 1.45, 2.2), world(2.6, 0.8, 1.9), 0xFFFFBC80, 22.0);

    cameras(t, {
        {"default", "Wide", {0.15, 1.55, -4.9}, {0.05, 1.18, 1.2}, 36.0},
        {"host", "Host Close", {-0.35, 1.26, -2.1}, {-1.72, 1.17, 0.92}, 25.0},
        {"guest-1", "Guest 1 Close", {-0.45, 1.26, -1.9}, {0.49, 1.17, 1.39}, 22.0},
        {"guest-2", "Guest 2 Close", {0.85, 1.26, -2.3}, {2.18, 1.17, 1.02}, 22.0},
        {"guests", "Both Guests", {-0.55, 1.35, -2.75}, {1.25, 1.08, 1.0}, 33.0},
        {"pair", "Host and Guest 1", {0.35, 1.45, -3.6}, {-0.62, 1.12, 0.9}, 29.0},
    });
    dolly_in(t, 0.8);
}

} // namespace

void set_virtual_set_asset_root(const QString &path)
{
    asset_root_override() = path;
}

QString virtual_set_asset_root()
{
    if (!asset_root_override().isEmpty())
        return asset_root_override();
    return QString::fromStdString(fxm::resolve_asset_path("virtual-sets"));
}

void build_virtual_set(Builder &b, int id, const std::string &main)
{
    Title &t = b.title;
    hold_at(t, 2.5, 1.5);
    switch (id) {
    case 1801: build_newsroom(b, main); break;
    case 1802: build_lounge(b, main); break;
    case 1803: build_stage(b, main); break;
    case 1804: build_news_studio(b, main); break;
    case 1805: build_news_centre(b, main); break;
    case 1806: build_current_affairs(b, main); break;
    case 1807: build_solo_podcast(b, main); break;
    case 1808: build_guest_podcast(b, main); break;
    }
}

} // namespace fxm::templates::kit
