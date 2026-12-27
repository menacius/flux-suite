#include "flux-render/sets.h"
#include "flux-render/ies.h"

#include "flux-render/loaders.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace flux::render {

namespace {

/* The sets of Flux Motion (builtin-templates-virtual-sets.cpp), in metres;
 * there z runs away from the camera, here towards it. */

float linear(float channel)
{
    const float v = channel / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

Float3 rgb(std::uint32_t color)
{
    return {linear(float((color >> 16) & 255)), linear(float((color >> 8) & 255)), linear(float(color & 255))};
}

/* The room's own light, of `percent` on the display's scale. */
Float3 ambient(std::uint32_t color, float percent)
{
    const auto part = [&](int shift) { return linear(float((color >> shift) & 255) * percent / 100.0f); };
    return {part(16), part(8), part(0)};
}

/* A lamp of `percent` at its target, as Flux Motion's; cone 0: a bare lamp. */
Light lamp(Float3 from, Float3 to, std::uint32_t color, float percent, float cone = 0)
{
    const Float3 way = {to.x - from.x, to.y - from.y, to.z - from.z};
    const float reach = std::max(1.0f, way.x * way.x + way.y * way.y + way.z * way.z);
    Light light;
    light.position = from;
    light.color = rgb(color);
    light.intensity = 3.14159265f * percent / 100.0f * reach;
    light.radius = 0.6f;
    if (cone > 0) {
        light.direction = way;
        light.coneDegrees = cone;
    }
    return light;
}

/* One polished sheet around (0, 0, z); `roughness` scales its map. */
void polished_floor(Scene &scene, const std::filesystem::path &assets, const std::string &sheet, float z,
                    float width, float depth, float roughness)
{
    Material m;
    m.name = "floor";
    m.roughness = roughness;
    m.baseColorMap = load_image(scene, assets / "textures" / (sheet + ".jpg"), true);
    m.roughnessMap = load_image(scene, assets / "textures" / (sheet + "_roughness.jpg"), false);
    if (m.baseColorMap < 0)
        throw std::runtime_error("missing texture " + sheet);
    scene.materials.push_back(m);
    add_quad(scene, {-width / 2, 0, z + depth / 2}, {width, 0, 0}, {0, 0, -depth}, int(scene.materials.size()) - 1);
}

Scene newsroom(const std::filesystem::path &assets)
{
    Scene scene;
    const auto models = assets / "models";
    polished_floor(scene, assets, "news_floor", -3.0f, 20, 16, 0.55f);
    load_obj(scene, models / "news_room.obj", {0, 0, 0});
    load_obj(scene, models / "news_videowall.obj", {0, 0, 0});
    load_obj(scene, models / "news_pillar.obj", {-5.2f, 0, -3.4f});
    load_obj(scene, models / "news_pillar.obj", {5.2f, 0, -3.4f});
    load_obj(scene, models / "news_ceiling.obj", {0, 4.1f, 0});
    load_obj(scene, models / "news_desk.obj", {0, 0, 0});
    scene.lights = {
        lamp({-2.6f, 4.7f, 4.0f}, {0, 0.9f, -0.9f}, 0xFFF4E8, 85, 62),
        lamp({4.0f, 3.2f, 4.0f}, {0, 1, -1}, 0xE6EEFF, 26),
        lamp({0, 4.7f, -4.4f}, {0, 1, -1}, 0xBBD4FF, 60, 70),
        lamp({-7.0f, 4.8f, -4.0f}, {-6.9f, 2.0f, -5.6f}, 0xFFC98F, 170, 95),
        lamp({7.0f, 4.8f, -4.0f}, {6.9f, 2.0f, -5.6f}, 0xFFC98F, 170, 95),
    };
    scene.environment = ambient(0xDDE6FF, 28);
    return scene;
}

Scene news_studio(const std::filesystem::path &assets)
{
    Scene scene;
    const auto models = assets / "models";
    polished_floor(scene, assets, "studio_floor", -0.4f, 14, 11, 0.6f);
    load_obj(scene, models / "studio_room.obj", {0, 0, 0});
    load_obj(scene, models / "lounge_plant.obj", {-4.35f, 0, -3.35f}, -20);
    load_obj(scene, models / "lounge_plant.obj", {4.55f, 0, -3.35f}, -130);
    load_obj(scene, models / "lounge_plant_low.obj", {3.75f, 0, -3.75f}, -40);
    load_obj(scene, models / "studio_screen.obj", {2.9f, 0, -2.4f}, -20);
    load_obj(scene, models / "studio_desk.obj", {-0.9f, 0, 0});
    scene.lights = {
        lamp({-2.8f, 4.0f, 4.2f}, {-0.3f, 0.9f, -1}, 0xFFF6EA, 80, 70),
        lamp({3.6f, 3.0f, 3.6f}, {0, 1, -1}, 0xF0F4FF, 32),
        lamp({1.6f, 2.6f, -5.0f}, {-0.4f, 0.6f, -0.6f}, 0xFFD9A6, 45, 80),
        lamp({-4.6f, 3.9f, -0.8f}, {-6.0f, 1.8f, -2.6f}, 0xFFE2BC, 45, 100),
        lamp({4.6f, 3.9f, -0.8f}, {6.0f, 1.8f, -2.6f}, 0xFFE2BC, 45, 100),
    };
    scene.environment = ambient(0xF2F4F8, 46);
    return scene;
}

/* A studio camera's lens: what it is on is sharp, the set behind it soft. */
constexpr float kLens = 0.035f;

} // namespace

const std::vector<SetInfo> &builtin_sets()
{
    static const std::vector<SetInfo> sets = {
        {"newsroom",
         "Newsroom",
         {
             {"wide", "Wide", {{0, 1.75f, 7.6f}, {0, 1.35f, -2}, 40, kLens},
              {{0, {{0, 2.0f, 9.0f}, {0, 1.35f, -2}, 40, kLens}}, {8, {{0, 1.75f, 7.6f}, {0, 1.35f, -2}, 40, kLens}}}},
             {"two-shot", "Two-Shot", {{0, 1.35f, 3.4f}, {0, 1.2f, -1.15f}, 34, kLens},
              {{0, {{-0.55f, 1.35f, 3.4f}, {0, 1.2f, -1.15f}, 34, kLens}}, {12, {{0.55f, 1.35f, 3.4f}, {0, 1.2f, -1.15f}, 34, kLens}}}},
             {"anchor-1", "Anchor 1 Close", {{0.7f, 1.3f, 2.2f}, {-0.75f, 1.25f, -1.15f}, 20, kLens},
              {{0, {{0.9f, 1.34f, 2.6f}, {-0.75f, 1.25f, -1.15f}, 20, kLens}}, {10, {{0.6f, 1.28f, 2.0f}, {-0.75f, 1.25f, -1.15f}, 20, kLens}}}},
             {"anchor-2", "Anchor 2 Close", {{-0.7f, 1.3f, 2.2f}, {0.75f, 1.25f, -1.15f}, 20, kLens},
              {{0, {{-0.9f, 1.34f, 2.6f}, {0.75f, 1.25f, -1.15f}, 20, kLens}}, {10, {{-0.6f, 1.28f, 2.0f}, {0.75f, 1.25f, -1.15f}, 20, kLens}}}},
             {"wall", "Video Wall", {{1.4f, 1.5f, 2.6f}, {-2.2f, 1.45f, -3.4f}, 38, kLens},
              {{0, {{2.0f, 1.6f, 3.0f}, {-2.2f, 1.45f, -3.4f}, 38, kLens}}, {10, {{1.0f, 1.45f, 2.3f}, {-2.2f, 1.45f, -3.4f}, 38, kLens}}}},
         },
         {
             {"presenter1", "Anchor 1 (left)", {-0.75f, 0.45f, -1.15f}, 1.3f},
             {"presenter2", "Anchor 2 (right)", {0.75f, 0.45f, -1.15f}, 1.3f},
             {"presenter3", "Presenter (video wall)", {-2.7f, 0.0f, -3.1f}, 2.0f},
             {"screen", "Wall screen", {0.0f, 1.2f, -4.62f}, 1.49f, false},
             {"videowall", "Curved video wall", {0.0f, 0.35f, -4.8f}, 3.4f, false, 0, "News_Wall", 9.55f},
         }},
        {"news-studio",
         "News Studio",
         {
             {"wide", "Wide", {{0, 1.7f, 7.0f}, {0, 1.5f, -2}, 38, kLens},
              {{0, {{0, 1.9f, 8.2f}, {0, 1.5f, -2}, 38, kLens}}, {8, {{0, 1.7f, 7.0f}, {0, 1.5f, -2}, 38, kLens}}}},
             {"two-shot", "Two-Shot", {{-0.9f, 1.35f, 3.4f}, {-0.9f, 1.22f, -1.15f}, 32, kLens},
              {{0, {{-1.4f, 1.35f, 3.4f}, {-0.9f, 1.22f, -1.15f}, 32, kLens}}, {12, {{-0.4f, 1.35f, 3.4f}, {-0.9f, 1.22f, -1.15f}, 32, kLens}}}},
             {"anchor-1", "Anchor 1 Close", {{-0.4f, 1.3f, 2.2f}, {-1.5f, 1.25f, -1.15f}, 20, kLens},
              {{0, {{-0.2f, 1.34f, 2.6f}, {-1.5f, 1.25f, -1.15f}, 20, kLens}}, {10, {{-0.5f, 1.28f, 2.0f}, {-1.5f, 1.25f, -1.15f}, 20, kLens}}}},
             {"anchor-2", "Anchor 2 Close", {{-1.5f, 1.3f, 2.2f}, {-0.3f, 1.25f, -1.15f}, 20, kLens},
              {{0, {{-1.7f, 1.34f, 2.6f}, {-0.3f, 1.25f, -1.15f}, 20, kLens}}, {10, {{-1.4f, 1.28f, 2.0f}, {-0.3f, 1.25f, -1.15f}, 20, kLens}}}},
             {"screen", "Presenter and Screen", {{0.7f, 1.5f, 2.7f}, {2.15f, 1.35f, -2.2f}, 32, kLens},
              {{0, {{0.2f, 1.6f, 3.1f}, {2.15f, 1.35f, -2.2f}, 32, kLens}}, {10, {{1.0f, 1.45f, 2.4f}, {2.15f, 1.35f, -2.2f}, 32, kLens}}}},
         },
         {
             {"presenter1", "Anchor 1 (left)", {-1.5f, 0.45f, -1.15f}, 1.3f},
             {"presenter2", "Anchor 2 (right)", {-0.3f, 0.45f, -1.15f}, 1.3f},
             {"presenter3", "Presenter (screen)", {1.35f, 0.0f, -2.0f}, 2.0f},
             {"screen", "Live screen", {2.886f, 1.0f, -2.36f}, 1.2375f, false, -20.0f},
         }},
    };
    return sets;
}

Camera camera_at(const CameraPreset &preset, double time)
{
    const std::vector<CameraKey> &keys = preset.move;
    if (keys.empty())
        return preset.camera;
    if (time <= keys.front().time)
        return keys.front().camera;
    for (std::size_t i = 1; i < keys.size(); ++i) {
        if (time >= keys[i].time)
            continue;
        const Camera &a = keys[i - 1].camera, &b = keys[i].camera;
        float t = float((time - keys[i - 1].time) / (keys[i].time - keys[i - 1].time));
        t = t * t * (3 - 2 * t);
        const auto mix = [t](float x, float y) { return x + (y - x) * t; };
        const auto mix3 = [&mix](Float3 x, Float3 y) {
            return Float3{mix(x.x, y.x), mix(x.y, y.y), mix(x.z, y.z)};
        };
        return {mix3(a.eye, b.eye), mix3(a.target, b.target), mix(a.verticalFovDegrees, b.verticalFovDegrees),
                mix(a.aperture, b.aperture), mix(a.focusDistance, b.focusDistance)};
    }
    return keys.back().camera;
}

Scene load_set(const std::string &id, const std::filesystem::path &assets)
{
    if (id == "newsroom")
        return newsroom(assets);
    if (id == "news-studio")
        return news_studio(assets);
    throw std::runtime_error("unknown virtual set: " + id);
}

void lay_on(Card &card, const PictureSlot &slot, float pictureAspect, float size, float x, float y)
{
    /* The picture's own size on the surface, metres. */
    const float width = std::max(slot.width, slot.height * pictureAspect) * size, height = width / pictureAspect;
    card.surface = slot.surface;
    card.span = {slot.width / width, slot.height / height};
    card.shift = {x / width, -y / height};
}

/* What a lamp's profile gives along `away` from it, of its strongest. */
static float profile_share(const Light &light, Float3 away)
{
    if (!light.profile)
        return 1.0f;
    const Float3 d = light.direction, a = light.across;
    const Float3 side{d.y * a.z - d.z * a.y, d.z * a.x - d.x * a.z, d.x * a.y - d.y * a.x};
    const auto along = [&](Float3 v) { return v.x * away.x + v.y * away.y + v.z * away.z; };
    return light.profile->at(along(a), along(side), along(d));
}

Float3 light_tint(const Scene &scene, Float3 position)
{
    Float3 sum = {scene.environment.x * 4, scene.environment.y * 4, scene.environment.z * 4};
    for (const Light &light : scene.lights) {
        const float dx = light.position.x - position.x, dy = light.position.y - position.y,
                    dz = light.position.z - position.z;
        const float d2 = std::max(dx * dx + dy * dy + dz * dz, 0.25f);
        /* A lamp behind reaches the front only off the room. */
        const float share = light.intensity / d2 * (dz > 0 ? 1.0f : 0.25f) *
                            profile_share(light, {-dx, -dy, -dz});
        sum.x += light.color.x * share;
        sum.y += light.color.y * share;
        sum.z += light.color.z * share;
    }
    const float luminance = std::max(0.2126f * sum.x + 0.7152f * sum.y + 0.0722f * sum.z, 1e-4f);
    return {sum.x / luminance, sum.y / luminance, sum.z / luminance};
}

} // namespace flux::render
