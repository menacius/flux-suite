#include "flux-flare.h"

#include "asset-path-provider.h"
#include "effects/layer-effects.h"
#include "layer-transform-3d.h"
#include "title-data.h"
#include "title-logger.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>

#include <graphics/graphics.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace fxm::flare {

namespace {

enum TextureId {
    TexNone = -1, TexRays, TexStar, TexShimmer, TexSpikes, TexGhosts,
    TexCaustic, TexStreak, TexHalo, TexDirt, TexCount
};

constexpr const char *kTextureNames[TexCount] = {
    "burst_rays", "burst_star", "burst_shimmer", "burst_spikes", "ghosts",
    "caustic", "streak", "halo", "dirt"};

struct TypeInfo {
    const char *id;
    const char *name;
    const char *technique;
    TextureId texture;
};

constexpr TypeInfo kTypes[kObjectTypeCount] = {
    {"glow", "Glow", "Glow", TexNone},
    {"streak", "Streak", "Streak", TexStreak},
    {"rays", "Rays", "Burst", TexRays},
    {"iris", "Iris", "Ghost", TexGhosts},
    {"ring", "Ring", "Ring", TexHalo},
    {"glint", "Glint", "Burst", TexStar},
    {"shimmer", "Shimmer", "Burst", TexShimmer},
    {"spike-ball", "Spike Ball", "Burst", TexSpikes},
    {"sparkle", "Sparkle", "Sparkle", TexNone},
    {"hoop", "Hoop", "Hoop", TexHalo},
    {"caustic", "Caustic", "Caustic", TexCaustic},
    {"lens-texture", "Lens Texture", "Dirt", TexDirt},
    {"multi-iris", "Multi-Iris", "Ghost", TexGhosts},
    {"orbs", "Orbs", "Ghost", TexGhosts},
};

const TypeInfo &info(ObjectType type)
{
    return kTypes[std::clamp(static_cast<int>(type), 0, kObjectTypeCount - 1)];
}

constexpr double kPiValue = 3.14159265358979323846;

/* Deterministic scatter for object chains and clouds. */
double scatter(int a, int b)
{
    const double x = std::sin(a * 12.9898 + b * 78.233) * 43758.5453;
    return x - std::floor(x);
}

double value_noise(double x)
{
    const double i = std::floor(x), f = x - i;
    const double s = f * f * (3.0 - 2.0 * f);
    return scatter(static_cast<int>(i), 17) * (1.0 - s) +
           scatter(static_cast<int>(i) + 1, 17) * s;
}

gs_eparam_t *param(gs_effect_t *effect, const char *name)
{
    return gs_effect_get_param_by_name(effect, name);
}

void set_float(gs_effect_t *effect, const char *name, double value)
{
    if (gs_eparam_t *p = param(effect, name))
        gs_effect_set_float(p, static_cast<float>(value));
}

void set_point(gs_effect_t *effect, const char *name, double x, double y)
{
    if (gs_eparam_t *p = param(effect, name)) {
        vec2 value;
        vec2_set(&value, static_cast<float>(x), static_cast<float>(y));
        gs_effect_set_vec2(p, &value);
    }
}

void set_texture(gs_effect_t *effect, const char *name, gs_texture_t *texture)
{
    if (gs_eparam_t *p = param(effect, name))
        gs_effect_set_texture(p, texture);
}

Object make(const char *name, ObjectType type, const char *color, double brightness,
            double scale, double stretch = 1.0, double distance = 0.0,
            double rotation = 0.0, double softness = 0.5, double dispersion = 0.0,
            double complexity = 6.0, double randomness = 0.3)
{
    return {QString::fromLatin1(name), type, QColor(QString::fromLatin1(color)), brightness,
            scale, stretch, distance, rotation, softness, dispersion, complexity, randomness, true};
}

Definition preset(const char *name, const char *folder, double aberration,
                  std::vector<Object> objects)
{
    Definition d;
    d.name = QString::fromLatin1(name);
    d.folder = QString::fromLatin1(folder);
    d.aberration = aberration;
    d.objects = std::move(objects);
    return d;
}

std::vector<Definition> make_presets()
{
    using T = ObjectType;
    return {
        preset("Natural Sun", "Natural", 0.4, {
            make("Hot core", T::Glow, "#fff4dc", 5.0, 0.065, 1, 0, 0, 0.55),
            make("Warm bloom", T::Glow, "#ffa652", 0.55, 0.55, 1, 0, 0, 0.8),
            make("Shimmer", T::Shimmer, "#ffd9a0", 1.5, 0.3, 1, 0, 0, 0.5, 0.2, 120, 0.7),
            make("Long rays", T::Rays, "#ffd29a", 0.55, 0.5, 1, 0, 0, 0.5, 0.15, 38, 0.9),
            make("Anamorphic hint", T::Streak, "#ffd0a0", 0.5, 0.6, 0.018, 0, 0, 0.3, 0.3, 6, 0.6),
            make("Lens halo", T::Ring, "#ffe7c8", 0.09, 0.22, 1, 0, 0, 0.45, 1.0, 6, 0.7),
            make("Iris chain", T::MultiIris, "#d9a56a", 0.17, 0.045, 1, 1.0, 0, 0.3, 0.7, 14, 0.8),
            make("Rainbow hoop", T::Hoop, "#ffffff", 0.22, 0.3, 1, 1.75, 0, 0.55, 1.0, 120, 0.6),
            make("Dust", T::LensTexture, "#ffc890", 0.55, 1.0, 1, 0, 0, 0.5)}),
        preset("Golden Hour", "Natural", 0.3, {
            make("Core", T::Glow, "#ffe9bd", 4.0, 0.095, 1, 0, 0, 0.6),
            make("Amber veil", T::Glow, "#ff6a12", 0.6, 0.9, 0.8, 0, 0, 0.9),
            make("Soft rays", T::Rays, "#ffa84a", 0.65, 0.6, 1, 0, 0, 0.9, 0, 22, 0.9),
            make("Shimmer", T::Shimmer, "#ffc070", 0.9, 0.36, 1, 0, 0, 0.7, 0.1, 90, 0.8),
            make("Caustic", T::Caustic, "#ff9a45", 0.22, 0.2, 1, 1.55, 0, 0.5, 0.5, 6, 0.7),
            make("Ghosts", T::MultiIris, "#ff9040", 0.15, 0.05, 1, 1.0, 0, 0.55, 0.35, 8, 0.7),
            make("Dust", T::LensTexture, "#ff9a40", 0.9, 1.0, 1, 0, 0, 0.75)}),
        preset("Mountain Noon", "Natural", 0.55, {
            make("Core", T::Glow, "#ffffff", 6.0, 0.045, 1, 0, 0, 0.5),
            make("Sky bloom", T::Glow, "#8fb8ff", 0.45, 0.42, 1, 0, 0, 0.85),
            make("Spikes", T::SpikeBall, "#fff6e8", 1.6, 0.2, 1, 0, 0, 0.3, 0.25, 70, 0.9),
            make("Star", T::Glint, "#ffffff", 0.9, 0.34, 1, 0, 6.9, 0.2, 0, 3, 0.5),
            make("Halo", T::Ring, "#ffffff", 0.14, 0.17, 1, 0, 0, 0.3, 1.0, 6, 0.8),
            make("Ghosts", T::MultiIris, "#7fd0a0", 0.14, 0.032, 1, 1.0, 0, 0.2, 0.9, 11, 0.8)}),
        preset("Anamorphic Blue", "Anamorphic", 0.45, {
            make("Core", T::Glow, "#eaf4ff", 4.5, 0.04, 1, 0, 0, 0.5),
            make("Blue bloom", T::Glow, "#1f55ff", 0.8, 0.3, 0.45, 0, 0, 0.8),
            make("Main streak", T::Streak, "#2f6dff", 2.2, 0.95, 0.045, 0, 0, 0.35, 0, 6, 0.6),
            make("Hairline", T::Streak, "#cfe6ff", 2.0, 0.6, 0.012, 0, 0, 0.2, 0.15, 6, 0.9),
            make("Offset streak", T::Streak, "#6a4dff", 0.5, 0.45, 0.04, 1.65, 0, 0.5, 0.3, 6, 0.7),
            make("Low streak", T::Streak, "#2fa0ff", 0.35, 0.3, 0.03, 0.55, 0, 0.4, 0.2, 6, 0.8),
            make("Oval ghost", T::Iris, "#3f74ff", 0.16, 0.045, 2.0, 0.6, 0, 0.35, 0.7, 0, 0.3),
            make("Oval ghost far", T::Iris, "#38c0ff", 0.09, 0.08, 2.0, 1.5, 0, 0.6, 0.9, 0, 0.4),
            make("Edge hoop", T::Hoop, "#5a90ff", 0.3, 0.42, 1, 1.0, 0, 0.45, 0.4, 160, 0.5),
            make("Dust", T::LensTexture, "#5a90ff", 0.45, 1.0, 1, 0, 0, 0.45)}),
        preset("Amber Scope", "Anamorphic", 0.5, {
            make("Core", T::Glow, "#fff0d8", 4.5, 0.04, 1, 0, 0, 0.5),
            make("Bloom", T::Glow, "#ff8a20", 0.65, 0.3, 0.5, 0, 0, 0.8),
            make("Main streak", T::Streak, "#ff9a30", 1.8, 0.95, 0.035, 0, 0, 0.35, 0, 6, 0.8),
            make("Teal streak", T::Streak, "#20c8d8", 0.6, 0.5, 0.025, 1.8, 0, 0.35, 0, 6, 0.6),
            make("Sparks", T::Sparkle, "#ffd090", 1.4, 0.2, 0.35, 0, 0, 0.4, 0.2, 22, 0.6),
            make("Ovals", T::MultiIris, "#30b8c8", 0.13, 0.035, 1.9, 1.0, 0, 0.3, 0.4, 7, 0.6)}),
        preset("Studio Spot", "Studio", 0.3, {
            make("Core", T::Glow, "#ffffff", 6.0, 0.045, 1, 0, 0, 0.45),
            make("Cool halo", T::Glow, "#9fc4ff", 0.5, 0.28, 1, 0, 0, 0.8),
            make("Star", T::Glint, "#ffffff", 1.7, 0.3, 1, 0, 11.5, 0.3, 0, 4, 0.25),
            make("Fine rays", T::Shimmer, "#dce8ff", 1.4, 0.22, 1, 0, 0, 0.3, 0.3, 160, 0.6),
            make("Thin ring", T::Ring, "#bcd4ff", 0.2, 0.14, 1, 0, 0, 0.18, 0.8, 6, 0.4),
            make("Dust", T::LensTexture, "#c8dcff", 0.35, 1.0, 1, 0, 0, 0.35)}),
        preset("Soft Broadcast", "Studio", 0.15, {
            make("Core", T::Glow, "#fff8ee", 2.2, 0.075, 1, 0, 0, 0.65),
            make("Veil", T::Glow, "#ffd9b0", 0.4, 0.5, 1, 0, 0, 0.9),
            make("Gentle streak", T::Streak, "#ffe3c0", 0.55, 0.65, 0.06, 0, 0, 0.6, 0, 6, 0.3),
            make("Orbs", T::Orbs, "#ffd9b0", 0.2, 0.026, 1, 0, 0, 0.55, 0.35, 70, 0.8)}),
        preset("Stage Lights", "Studio", 0.5, {
            make("Core", T::Glow, "#ffffff", 5.0, 0.05, 1, 0, 0, 0.45),
            make("Violet bloom", T::Glow, "#8a3dff", 0.8, 0.42, 1, 0, 0, 0.85),
            make("Spikes", T::SpikeBall, "#c8a0ff", 1.5, 0.28, 1, 0, 0, 0.35, 0.4, 36, 0.85),
            make("Orbs", T::Orbs, "#a070ff", 0.3, 0.022, 1, 0, 0, 0.35, 0.8, 90, 0.9),
            make("Sparks", T::Sparkle, "#ffffff", 1.2, 0.25, 1, 0, 0, 0.3, 0.7, 20, 0.5),
            make("Dust", T::LensTexture, "#a878ff", 0.8, 1.0, 1, 0, 0, 0.6)}),
        preset("Sci-Fi Pulse", "Sci-Fi", 0.6, {
            make("Core", T::Glow, "#d8fbff", 5.0, 0.045, 1, 0, 0, 0.4),
            make("Cyan bloom", T::Glow, "#00b4ff", 0.7, 0.32, 1, 0, 0, 0.8),
            make("Streak", T::Streak, "#00e0ff", 1.5, 0.8, 0.022, 0, 0, 0.3, 0.7, 6, 1.0),
            make("Cross", T::Streak, "#b040ff", 0.8, 0.26, 0.028, 0, 90, 0.3, 0.4, 6, 0.8),
            make("Ring", T::Ring, "#40e8ff", 0.4, 0.16, 1, 0, 0, 0.1, 0.5, 6, 0.85),
            make("Spikes", T::SpikeBall, "#80f0ff", 1.0, 0.14, 1, 0, 0, 0.2, 0.3, 120, 0.8),
            make("Hex chain", T::MultiIris, "#00b0ff", 0.2, 0.04, 1, 1.0, 0, 0.12, 0.8, 9, 0.5),
            make("Hoop", T::Hoop, "#60d0ff", 0.35, 0.36, 1, 1.7, 0, 0.2, 0.9, 200, 0.7)}),
        preset("Neon Night", "Sci-Fi", 0.55, {
            make("Core", T::Glow, "#ffe6ff", 4.0, 0.045, 1, 0, 0, 0.5),
            make("Magenta bloom", T::Glow, "#ff1f9a", 0.75, 0.36, 1, 0, 0, 0.85),
            make("Streak", T::Streak, "#ff3fb8", 1.3, 0.8, 0.032, 0, -10.3, 0.4, 0.3, 6, 0.7),
            make("Shimmer", T::Shimmer, "#ff8ad8", 1.1, 0.26, 1, 0, 0, 0.5, 0.5, 80, 0.9),
            make("Caustic", T::Caustic, "#4f6bff", 0.2, 0.17, 1, 1.6, 0, 0.5, 0.8, 6, 0.8),
            make("Ghosts", T::MultiIris, "#5f5bff", 0.18, 0.05, 1, 1.0, 0, 0.3, 0.9, 8, 0.6),
            make("Dust", T::LensTexture, "#ff60c0", 0.55, 1.0, 1, 0, 0, 0.5)}),
        preset("Spectral Prism", "Sci-Fi", 0.8, {
            make("Core", T::Glow, "#ffffff", 4.5, 0.04, 1, 0, 0, 0.45),
            make("Halo", T::Glow, "#c8d4ff", 0.35, 0.28, 1, 0, 0, 0.8),
            make("Prism ring", T::Ring, "#ffffff", 0.28, 0.24, 1, 0, 0, 0.5, 1.0, 6, 0.6),
            make("Outer hoop", T::Hoop, "#ffffff", 0.4, 0.45, 1, 1.0, 0, 0.7, 1.0, 140, 0.8),
            make("Prism streak", T::Streak, "#ffffff", 0.9, 0.65, 0.04, 0, 28.6, 0.4, 1.0, 6, 0.4),
            make("Shimmer", T::Shimmer, "#ffffff", 1.0, 0.3, 1, 0, 0, 0.3, 0.9, 140, 0.8),
            make("Prism ghosts", T::MultiIris, "#a0a0ff", 0.13, 0.04, 1, 1.0, 0, 0.3, 1.0, 12, 0.9)}),
        preset("Ember Eclipse", "Sci-Fi", 0.45, {
            make("Core", T::Glow, "#fff2e0", 2.5, 0.03, 1, 0, 0, 0.45),
            make("Hot ring", T::Ring, "#ff8030", 0.9, 0.09, 1, 0, 0, 0.2, 0.2, 6, 0.25),
            make("Spikes", T::SpikeBall, "#ff9a50", 1.4, 0.3, 1, 0, 0, 0.25, 0.1, 160, 0.9),
            make("Caustic", T::Caustic, "#ff6a20", 0.5, 0.2, 1, 0, 149, 0.3, 0.3, 6, 0.9),
            make("Streak", T::Streak, "#ff5a20", 0.8, 0.7, 0.015, 0, 0, 0.25, 0.3, 6, 0.9),
            make("Sparks", T::Sparkle, "#ffb060", 1.3, 0.3, 1, 0, 0, 0.35, 0.2, 28, 0.5)}),
    };
}

double read(const QJsonObject &object, const char *key, double fallback,
            double minimum, double maximum)
{
    const double value = object.value(QLatin1String(key)).toDouble(fallback);
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

} // namespace

/* Shared by every renderer; released with the last one. */
class Textures {
public:
    ~Textures()
    {
        for (gs_texture_t *texture : textures)
            if (texture)
                gs_texture_destroy(texture);
    }

    static std::shared_ptr<Textures> acquire()
    {
        static std::mutex mutex;
        static std::weak_ptr<Textures> shared;
        std::lock_guard<std::mutex> lock(mutex);
        if (auto existing = shared.lock())
            return existing;
        auto loaded = std::make_shared<Textures>();
        for (int i = 0; i < TexCount; ++i)
            loaded->textures[static_cast<size_t>(i)] = load(kTextureNames[i]);
        shared = loaded;
        return loaded;
    }

    std::array<gs_texture_t *, TexCount> textures{};

private:
    /* Ghosts and orbs are often drawn far below their native size, so the
     * mip chain is built here. */
    static gs_texture_t *load(const char *name)
    {
        const std::string path = fxm::resolve_asset_path(
            std::string("effect-transitions/shaders/lens-flare/textures/") + name + ".png");
        std::vector<QImage> levels;
        levels.push_back(QImage(QString::fromStdString(path)).convertToFormat(QImage::Format_ARGB32));
        if (path.empty() || levels.front().isNull()) {
            FXM_LOG_WARNING("Effects", QStringLiteral("Lens flare texture %1 is missing")
                                           .arg(QString::fromLatin1(name)));
            return nullptr;
        }
        while (levels.back().width() > 1 || levels.back().height() > 1) {
            const QImage &last = levels.back();
            levels.push_back(last.scaled(std::max(1, last.width() / 2), std::max(1, last.height() / 2),
                                         Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                 .convertToFormat(QImage::Format_ARGB32));
        }
        std::vector<const uint8_t *> data;
        data.reserve(levels.size());
        for (const QImage &level : levels)
            data.push_back(level.constBits());
        return gs_texture_create(static_cast<uint32_t>(levels.front().width()),
                                 static_cast<uint32_t>(levels.front().height()), GS_BGRA,
                                 static_cast<uint32_t>(data.size()), data.data(), 0);
    }
};

bool Definition::animated() const
{
    return flicker > 0.0001 || shimmer_speed > 0.0001;
}

const char *object_type_id(ObjectType type) { return info(type).id; }
const char *object_type_name(ObjectType type) { return info(type).name; }

Object default_object(ObjectType type)
{
    Object o = make(info(type).name, type, "#ffe2b8", 1.0, 0.3, 1, 0, 0, 0.5, 0.3, 40, 0.6);
    switch (type) {
    case ObjectType::Glow: o.brightness = 2.0; o.scale = 0.2; o.softness = 0.7; break;
    case ObjectType::Streak: o.stretch = 0.04; o.scale = 0.7; o.brightness = 1.4; break;
    case ObjectType::Iris: o.brightness = 0.2; o.scale = 0.06; o.distance = 0.8; o.complexity = 7; break;
    case ObjectType::Ring: o.brightness = 0.25; o.scale = 0.2; o.dispersion = 1.0; break;
    case ObjectType::Glint: o.complexity = 3; break;
    case ObjectType::Sparkle: o.brightness = 1.4; o.complexity = 20; break;
    case ObjectType::Hoop: o.brightness = 0.35; o.distance = 1.6; o.dispersion = 1.0; break;
    case ObjectType::Caustic: o.brightness = 0.4; o.scale = 0.2; o.distance = 1.4; break;
    case ObjectType::LensTexture: o.brightness = 0.6; o.scale = 1.0; break;
    case ObjectType::MultiIris: o.brightness = 0.17; o.scale = 0.045; o.distance = 1.0; o.complexity = 10; break;
    case ObjectType::Orbs: o.brightness = 0.25; o.scale = 0.025; o.complexity = 60; break;
    default: break;
    }
    return o;
}

const std::vector<Definition> &builtin_presets()
{
    static const std::vector<Definition> presets = [] {
        std::vector<Definition> all = make_presets();
        for (Definition &d : all)
            assign_background_glow(d);
        return all;
    }();
    return presets;
}

const Definition *builtin_preset(const QString &name)
{
    for (const Definition &definition : builtin_presets())
        if (definition.name == name)
            return &definition;
    return nullptr;
}

std::string definition_to_json(const Definition &definition)
{
    QJsonArray objects;
    for (const Object &o : definition.objects) {
        QJsonObject item;
        item.insert(QStringLiteral("name"), o.name);
        item.insert(QStringLiteral("type"), QString::fromLatin1(object_type_id(o.type)));
        item.insert(QStringLiteral("color"), o.color.name());
        item.insert(QStringLiteral("brightness"), o.brightness);
        item.insert(QStringLiteral("scale"), o.scale);
        item.insert(QStringLiteral("stretch"), o.stretch);
        item.insert(QStringLiteral("distance"), o.distance);
        item.insert(QStringLiteral("rotation"), o.rotation);
        item.insert(QStringLiteral("softness"), o.softness);
        item.insert(QStringLiteral("dispersion"), o.dispersion);
        item.insert(QStringLiteral("complexity"), o.complexity);
        item.insert(QStringLiteral("randomness"), o.randomness);
        item.insert(QStringLiteral("visible"), o.visible);
        if (o.background)
            item.insert(QStringLiteral("background"), true);
        objects.append(item);
    }
    QJsonObject root;
    root.insert(QStringLiteral("flare"), 1);
    root.insert(QStringLiteral("name"), definition.name);
    root.insert(QStringLiteral("folder"), definition.folder);
    root.insert(QStringLiteral("aberration"), definition.aberration);
    root.insert(QStringLiteral("edgeFlareUp"), definition.edge_flare_up);
    root.insert(QStringLiteral("flicker"), definition.flicker);
    root.insert(QStringLiteral("flickerSpeed"), definition.flicker_speed);
    root.insert(QStringLiteral("shimmerSpeed"), definition.shimmer_speed);
    root.insert(QStringLiteral("elements"), objects);
    /* The background glow has been chosen (possibly none): keep the choice.
     * 2: the stack carries its own Atmosphere layer for it. */
    root.insert(QStringLiteral("backgroundLayer"), 2);
    return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool definition_from_json(const std::string &json, Definition *definition)
{
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromStdString(json));
    const QJsonObject root = document.object();
    if (!definition || !root.contains(QStringLiteral("flare")) ||
        !root.value(QStringLiteral("elements")).isArray())
        return false;
    Definition d;
    d.name = root.value(QStringLiteral("name")).toString();
    d.folder = root.value(QStringLiteral("folder")).toString();
    d.aberration = read(root, "aberration", 0.35, 0.0, 1.0);
    d.edge_flare_up = read(root, "edgeFlareUp", 0.8, 0.0, 2.0);
    d.flicker = read(root, "flicker", 0.0, 0.0, 1.0);
    d.flicker_speed = read(root, "flickerSpeed", 3.0, 0.0, 30.0);
    d.shimmer_speed = read(root, "shimmerSpeed", 0.0, 0.0, 4.0);
    for (const QJsonValue &value : root.value(QStringLiteral("elements")).toArray()) {
        if (static_cast<int>(d.objects.size()) >= kMaxObjects)
            break;
        const QJsonObject item = value.toObject();
        const QString id = item.value(QStringLiteral("type")).toString();
        int type = -1;
        for (int i = 0; i < kObjectTypeCount; ++i)
            if (id == QLatin1String(kTypes[i].id))
                type = i;
        if (type < 0)
            continue;
        Object o = default_object(static_cast<ObjectType>(type));
        o.name = item.value(QStringLiteral("name")).toString(o.name).left(80);
        const QColor color(item.value(QStringLiteral("color")).toString());
        if (color.isValid())
            o.color = color;
        o.brightness = read(item, "brightness", o.brightness, 0.0, 20.0);
        o.scale = read(item, "scale", o.scale, 0.001, 3.0);
        o.stretch = read(item, "stretch", o.stretch, 0.002, 8.0);
        o.distance = read(item, "distance", o.distance, -3.0, 4.0);
        o.rotation = read(item, "rotation", o.rotation, -360.0, 360.0);
        o.softness = read(item, "softness", o.softness, 0.0, 1.0);
        o.dispersion = read(item, "dispersion", o.dispersion, 0.0, 1.0);
        o.complexity = read(item, "complexity", o.complexity, 0.0, 200.0);
        o.randomness = read(item, "randomness", o.randomness, 0.0, 1.0);
        o.visible = item.value(QStringLiteral("visible")).toBool(true);
        o.background = item.value(QStringLiteral("background")).toBool(false);
        d.objects.push_back(std::move(o));
    }
    /* Flares saved before the Atmosphere layer existed get one. */
    if (root.value(QStringLiteral("backgroundLayer")).toInt(0) < 2)
        assign_background_glow(d);
    *definition = std::move(d);
    return true;
}

void assign_background_glow(Definition &definition)
{
    int brightest = -1, widest = -1;
    for (int i = 0; i < static_cast<int>(definition.objects.size()); ++i) {
        Object &o = definition.objects[static_cast<size_t>(i)];
        o.background = false;
        if (o.type != ObjectType::Glow || std::abs(o.distance) >= 0.001)
            continue;
        if (brightest < 0 || o.brightness > definition.objects[static_cast<size_t>(brightest)].brightness)
            brightest = i;
    }
    if (brightest < 0)
        return;   /* no glow on the light: nothing for the haze to scatter */
    for (int i = 0; i < static_cast<int>(definition.objects.size()); ++i) {
        const Object &o = definition.objects[static_cast<size_t>(i)];
        if (o.type != ObjectType::Glow || std::abs(o.distance) >= 0.001)
            continue;
        if (widest < 0 || o.scale > definition.objects[static_cast<size_t>(widest)].scale)
            widest = i;
    }
    const Object &bloom = definition.objects[static_cast<size_t>(widest)];
    const Object &core = definition.objects[static_cast<size_t>(brightest)];
    if (static_cast<int>(definition.objects.size()) >= kMaxObjects) {
        if (widest != brightest)
            definition.objects[static_cast<size_t>(widest)].background = true;
        return;
    }
    /* Atmospheric scatter: the light's colour, a little paler than its bloom
     * (haze scatters every wavelength), faint and wide, with no rim. */
    Object haze = default_object(ObjectType::Glow);
    haze.name = QStringLiteral("Atmosphere");
    const QColor tone = bloom.color;
    const QColor light = core.color;
    haze.color = QColor::fromRgbF(tone.redF() * 0.6 + light.redF() * 0.4,
                                  tone.greenF() * 0.6 + light.greenF() * 0.4,
                                  tone.blueF() * 0.6 + light.blueF() * 0.4);
    haze.brightness = 0.22;
    haze.scale = std::clamp(bloom.scale * 0.8, 0.3, 0.6);
    haze.stretch = 1.0;
    haze.softness = 0.45;
    haze.dispersion = 0.0;
    haze.background = true;
    /* Behind every other layer of the stack: it is the farthest light. */
    definition.objects.insert(definition.objects.begin(), haze);
}

double background_glow_extent(const Definition &definition)
{
    double extent = 0.0;
    for (const Object &o : definition.objects)
        if (o.visible && o.background && o.brightness > 0.0)
            extent = std::max(extent, o.scale * std::max(1.0, o.stretch));
    return extent;
}

double glow_core_radius(const Definition &definition)
{
    double radius = 0.0;
    for (const Object &o : definition.objects) {
        if (o.visible && !o.background && o.type == ObjectType::Glow &&
            std::abs(o.distance) < 0.001 && o.brightness > 0.0)
            radius = std::max(radius, o.scale * 0.05);  /* the saturated centre */
    }
    return radius > 0.0 ? radius : 0.004;
}

Definition effect_definition(const LayerEffect &effect)
{
    Definition definition;
    if (definition_from_json(effect.extension_parameters_json, &definition))
        return definition;
    static const char *const kByProfile[] = {
        "Natural Sun", "Anamorphic Blue", "Golden Hour", "Sci-Fi Pulse", "Soft Broadcast"};
    const int profile = std::clamp(effect.effect_profile, 0, 4);
    return *builtin_preset(QString::fromLatin1(kByProfile[profile]));
}

QColor effect_tint(const LayerEffect &effect, uint32_t argb)
{
    Definition stored;
    if (argb == 0xFFFFD59A && !definition_from_json(effect.extension_parameters_json, &stored))
        return QColor(255, 255, 255);
    return QColor((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
}

double effect_rotation(const LayerEffect &effect, double angle)
{
    Definition stored;
    if (angle == 135.0 && !definition_from_json(effect.extension_parameters_json, &stored))
        return 0.0;
    return angle;
}

namespace {
QJsonObject parameters_object(const LayerEffect &effect);
} // namespace

void store_definition(LayerEffect &effect, const Definition &definition)
{
    Definition stored;
    if (!definition_from_json(effect.extension_parameters_json, &stored)) {
        if (effect.effect_angle == 135.0f) {
            effect.effect_angle = 0.0f;
            effect.angle_prop.static_value = 0.0;
        }
        if (effect.effect_color == 0xFFFFD59A) {
            effect.effect_color = 0xFFFFFFFF;
            effect.color_r.static_value = effect.color_g.static_value =
                effect.color_b.static_value = 255.0;
        }
    }
    const SourceLink link = effect_source(effect);
    const bool had_source = effect.extension_parameters_json.find("\"source\"") != std::string::npos;
    const bool had_lens = effect.extension_parameters_json.find("\"lens\"") != std::string::npos;
    const LensState lens = effect_lens(effect);
    effect.extension_parameters_json = definition_to_json(definition);
    effect.effect_animated = definition.animated();
    /* The source and the lens belong to the effect, not to the stack. */
    if (had_source || link.mode != SourceMode::Manual || !link.light_id.empty())
        store_source(effect, link);
    if (had_lens)
        store_lens(effect, lens);
}

LensState effect_lens(const LayerEffect &effect)
{
    LensState lens;
    if (effect.extension_parameters_json.find("\"lens\"") == std::string::npos)
        return lens;
    const QJsonObject object = parameters_object(effect).value(QStringLiteral("lens")).toObject();
    lens.dirt = read(object, "dirt", 1.0, 0.0, 2.0);
    lens.dust = read(object, "dust", 1.0, 0.0, 2.0);
    lens.dispersion = read(object, "dispersion", 1.0, 0.0, 2.0);
    lens.edge_flash = read(object, "edgeFlash", 0.0, 0.0, 2.0);
    lens.edge_strike = read(object, "edgeStrike", 0.0, 0.0, 2.0);
    return lens;
}

void store_lens(LayerEffect &effect, const LensState &lens)
{
    Definition definition;
    if (!definition_from_json(effect.extension_parameters_json, &definition))
        store_definition(effect, effect_definition(effect));
    QJsonObject root = parameters_object(effect);
    QJsonObject object;
    object.insert(QStringLiteral("dirt"), lens.dirt);
    object.insert(QStringLiteral("dust"), lens.dust);
    object.insert(QStringLiteral("dispersion"), lens.dispersion);
    object.insert(QStringLiteral("edgeFlash"), lens.edge_flash);
    object.insert(QStringLiteral("edgeStrike"), lens.edge_strike);
    root.insert(QStringLiteral("lens"), object);
    effect.extension_parameters_json = QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

void apply_lens(Definition &definition, const LensState &lens)
{
    definition.edge_flash = lens.edge_flash;
    definition.edge_strike = lens.edge_strike;
    definition.aberration = std::clamp(definition.aberration * lens.dispersion, 0.0, 2.0);
    for (Object &o : definition.objects)
        o.dispersion = std::clamp(o.dispersion * lens.dispersion, 0.0, 2.0);
    bool textured = false;
    for (const Object &o : definition.objects)
        textured = textured || (o.visible && o.type == ObjectType::LensTexture && o.brightness > 0.0);
    if (textured) {
        definition.dust_amount = lens.dust;
        definition.dirt_amount = lens.dirt;
        return;
    }
    /* No lens texture in the stack: only what is asked beyond its design. */
    definition.dust_amount = std::max(0.0, lens.dust - 1.0);
    definition.dirt_amount = std::max(0.0, lens.dirt - 1.0);
    if (definition.dust_amount <= 0.0 && definition.dirt_amount <= 0.0 &&
        static_cast<int>(definition.objects.size()) < kMaxObjects)
        return;
    if (static_cast<int>(definition.objects.size()) >= kMaxObjects)
        return;
    Object glass = default_object(ObjectType::LensTexture);
    glass.name = QStringLiteral("Lens");
    for (const Object &o : definition.objects)
        if (o.visible && o.type == ObjectType::Glow) {
            glass.color = o.color;
            break;
        }
    glass.dispersion = std::clamp(0.3 * lens.dispersion, 0.0, 1.0);
    definition.objects.push_back(glass);
}

namespace {
QJsonObject parameters_object(const LayerEffect &effect)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(effect.extension_parameters_json)).object();
}
}

SourceLink effect_source(const LayerEffect &effect)
{
    SourceLink link;
    if (effect.extension_parameters_json.find("\"source\"") == std::string::npos)
        return link;
    const QJsonObject source = parameters_object(effect).value(QStringLiteral("source")).toObject();
    link.mode = static_cast<SourceMode>(std::clamp(source.value(QStringLiteral("mode")).toInt(0), 0, 2));
    link.light_id = source.value(QStringLiteral("light")).toString().toStdString();
    link.light_color = source.value(QStringLiteral("lightColor")).toBool(true);
    link.depth_scale = source.value(QStringLiteral("depthScale")).toBool(true);
    link.occlusion = source.value(QStringLiteral("occlusion")).toBool(true);
    link.layer_order = source.value(QStringLiteral("layerOrder")).toBool(false);
    link.background_glow = source.value(QStringLiteral("backgroundGlow")).toBool(true);
    return link;
}

void store_source(LayerEffect &effect, const SourceLink &link)
{
    Definition definition;
    if (!definition_from_json(effect.extension_parameters_json, &definition)) {
        definition = effect_definition(effect);
        store_definition(effect, definition);
    }
    QJsonObject root = parameters_object(effect);
    QJsonObject source;
    source.insert(QStringLiteral("mode"), static_cast<int>(link.mode));
    source.insert(QStringLiteral("light"), QString::fromStdString(link.light_id));
    source.insert(QStringLiteral("lightColor"), link.light_color);
    source.insert(QStringLiteral("depthScale"), link.depth_scale);
    source.insert(QStringLiteral("occlusion"), link.occlusion);
    source.insert(QStringLiteral("layerOrder"), link.layer_order);
    source.insert(QStringLiteral("backgroundGlow"), link.background_glow);
    root.insert(QStringLiteral("source"), source);
    effect.extension_parameters_json = QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
    effect.effect_animated = definition.animated() || link.mode != SourceMode::Manual;
}

bool effect_follows_scene(const LayerEffect &effect)
{
    return effect.type == LayerEffectType::LensFlare &&
           effect_source(effect).mode != SourceMode::Manual;
}

std::vector<SceneSource> scene_sources(const Title &title, double title_time,
                                       const SourceLink &link, const QVector3D &point,
                                       const std::function<bool(const Layer &)> &visible)
{
    namespace t3 = fxm::transform3d;
    std::vector<SceneSource> sources;
    t3::CameraRenderState camera;
    QVector3D eye(static_cast<float>(title.width) * 0.5f, static_cast<float>(title.height) * 0.5f, -1000.0f);
    bool perspective = true;
    float far_clip = 10000.0f;
    if (t3::camera_render_state(title, title_time, camera)) {
        bool invertible = false;
        const QMatrix4x4 inverse = camera.view.inverted(&invertible);
        if (invertible)
            eye = inverse.map(QVector3D());
        perspective = camera.projection != CameraProjection::Orthographic;
        far_clip = camera.far_clip;
    }
    /* The canvas plane is where a source keeps its authored size. */
    const QVector3D canvas_middle(static_cast<float>(title.width) * 0.5f,
                                  static_cast<float>(title.height) * 0.5f, 0.0f);
    const double reference = (canvas_middle - eye).length();
    /* `emitter` is the radius of the glowing body in scene units. */
    const auto place = [&](const QVector3D &world, SceneSource &source, bool sized, double emitter) {
        if (!t3::project_world_point(title, world, title_time, source.canvas))
            return false;
        if (!std::isfinite(source.canvas.x()) || !std::isfinite(source.canvas.y()))
            return false;
        const double distance = (world - eye).length();
        source.world = world;
        source.distance = distance;
        source.spatial = sized;
        const double apparent = perspective && reference > 1.0 && distance > 1.0
            ? std::clamp(reference / distance, 0.05, 20.0) : 1.0;
        source.radius = std::max(1.5, emitter * apparent);
        if (sized && link.depth_scale) {
            source.depth_scale = std::clamp(apparent, 0.2, 5.0);
            /* Less of a distant light's flux enters the lens. */
            source.intensity *= std::sqrt(std::clamp(apparent, 0.25, 2.0));
        }
        return true;
    };

    if (link.mode == SourceMode::Point3D) {
        SceneSource source;
        if (place(point, source, true, 12.0))
            sources.push_back(source);
        return sources;
    }
    if (link.mode != SourceMode::SceneLights)
        return sources;

    int stack_index = -1;
    for (const auto &layer : title.layers) {
        ++stack_index;
        if (!layer || layer->type != LayerType::Light || !layer->light.enabled)
            continue;
        if (!link.light_id.empty() && layer->id != link.light_id)
            continue;
        if (visible && !visible(*layer))
            continue;
        const TitleLight &light = layer->light;
        if (light.type == TitleLightType::Ambient)
            continue;
        const uint32_t argb = evaluated_light_color(light, title_time);
        const double alpha = ((argb >> 24) & 0xFF) / 255.0;
        SceneSource source;
        source.intensity = std::max(0.0, light.intensity.evaluate(title_time) / 100.0) * alpha;
        if (source.intensity <= 0.0001)
            continue;
        source.color = QColor((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
        source.layer_index = stack_index;
        /* The flare inherits the light: its Intensity drives the brightness
         * (above), its Source Size drives only the hot core. 15 is the
         * default Source Size. */
        const double emitter = std::clamp(light.source_size.evaluate(title_time), 0.1, 100000.0);
        source.size = std::clamp(emitter / 15.0, 0.2, 5.0);
        const QMatrix4x4 world = t3::layer_world_matrix(title, *layer, title_time);
        const Vec3Value p = evaluated_light_position(light, title_time);
        const Vec3Value q = evaluated_light_target(light, title_time);
        const QVector3D position = world.map(QVector3D(static_cast<float>(p.x), static_cast<float>(p.y),
                                                       static_cast<float>(p.z)));
        const QVector3D target = world.map(QVector3D(static_cast<float>(q.x), static_cast<float>(q.y),
                                                     static_cast<float>(q.z)));
        QVector3D direction = target - position;
        if (direction.lengthSquared() <= 0.000001f)
            direction = QVector3D(0.0f, 0.0f, 1.0f);
        direction.normalize();

        if (light.type == TitleLightType::Parallel) {
            /* A parallel light is the sun: it sits at infinity, against its
             * direction, and only shows when the camera looks towards it. */
            if (!perspective)
                continue;
            if (!place(eye - direction * (far_clip * 0.45f), source, false, 0.0))
                continue;
            source.spatial = true;   /* everything in the scene is in front of the sun */
            source.distance = std::numeric_limits<double>::infinity();
            source.radius = std::max(2.0, title.width * 0.012 * source.size);
        } else {
            if (!place(position, source, true, emitter))
                continue;
            if (light.type == TitleLightType::Spot) {
                /* A spot only flares the lens it points at. */
                QVector3D to_eye = eye - position;
                if (to_eye.lengthSquared() <= 0.000001f)
                    continue;
                to_eye.normalize();
                const double outer = std::clamp(light.cone_angle.evaluate(title_time), 0.1, 179.0) *
                                     0.5 * kPiValue / 180.0;
                const double feather = std::clamp(light.cone_feather.evaluate(title_time) / 100.0, 0.0, 1.0);
                /* Some light still reaches the lens just outside the cone. */
                const double cos_outer = std::cos(std::min(kPiValue, outer * 1.25 + 0.05));
                const double cos_inner = std::cos(outer * (1.0 - feather));
                const double facing = QVector3D::dotProduct(direction, to_eye);
                const double x = std::clamp((facing - cos_outer) / std::max(0.0001, cos_inner - cos_outer), 0.0, 1.0);
                source.visibility = x * x * (3.0 - 2.0 * x);
                if (source.visibility <= 0.001)
                    continue;
            }
            if (title_light_has_profile(light)) {
                source.visibility *= t3::light_profile_share(
                    light, direction, t3::light_profile_across(light, world, title_time),
                    eye - position);
                if (source.visibility <= 0.001)
                    continue;
            }
        }
        sources.push_back(source);
    }
    return sources;
}

void initialize_effect(LayerEffect &effect)
{
    effect.extension_parameters_json = definition_to_json(builtin_presets().front());
    effect.effect_angle = 0.0f;
}

Renderer::Renderer() = default;

namespace {
/* How each element answers to its light being covered, after how lenses
 * behave: images of the aperture and internal reflections (ghosts, irises,
 * halos, hoops, caustics, lens dirt, veil) keep their size, which the optics
 * set, and lose light with the visible flux. Light that spreads from the
 * source itself (glow, streaks) reaches less far as the source dims, so it
 * shrinks. Diffraction (rays, glints) sharpens while the source narrows to a
 * sliver behind an edge, so it swells near half cover before it shrinks. */
struct OcclusionResponse {
    float shrink_x = 0.0f;   /* size along the element's length: visible^x */
    float shrink_y = 0.0f;
    float dim = 1.0f;        /* light: visible^dim */
    float edge = 0.0f;       /* swell at half cover */
};

OcclusionResponse occlusion_response(ObjectType type)
{
    switch (type) {
    case ObjectType::Glow: return {0.55f, 0.55f, 0.45f, 0.0f};
    case ObjectType::Streak: return {0.85f, 0.25f, 0.5f, 0.0f};
    case ObjectType::Rays:
    case ObjectType::SpikeBall: return {0.45f, 0.45f, 0.6f, 0.3f};
    case ObjectType::Glint:
    case ObjectType::Sparkle:
    case ObjectType::Shimmer: return {0.4f, 0.4f, 0.6f, 0.4f};
    default: return {};
    }
}

void set_occlusion_response(gs_effect_t *effect, const OcclusionResponse &response)
{
    if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "occlusionShrink")) {
        vec2 value;
        vec2_set(&value, response.shrink_x, response.shrink_y);
        gs_effect_set_vec2(p, &value);
    }
    if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "occlusionDim"))
        gs_effect_set_float(p, response.dim);
    if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "occlusionEdge"))
        gs_effect_set_float(p, response.edge);
}
} // namespace

void Renderer::bind_visibility(gs_effect_t *effect, const Frame &frame) const
{
    const bool strip = visibility_ && frame.visibility_slot >= 0;
    set_texture(effect, "visibilityImage", strip ? visibility_ : all_visible_);
    set_float(effect, "visibilityU", strip ? (frame.visibility_slot % kVisibilitySlots + 0.5) / kVisibilitySlots
                                           : 0.5);
}

Renderer::~Renderer()
{
    if (light_)
        gs_texrender_destroy(light_);
    for (gs_texrender_t *target : halation_)
        if (target)
            gs_texrender_destroy(target);
    if (quad_)
        gs_vertexbuffer_destroy(quad_);
    if (all_visible_)
        gs_texture_destroy(all_visible_);
    if (uncovered_)
        gs_texture_destroy(uncovered_);
}

bool Renderer::accumulate(gs_effect_t *effect, const Definition &definition, const Frame &frame)
{
    return accumulate(effect, definition, std::vector<Frame>{frame});
}

bool Renderer::accumulate(gs_effect_t *effect, const Definition &definition,
                          const std::vector<Frame> &frames)
{
    if (!effect || frames.empty())
        return false;
    const Frame &frame = frames.front();
    if (frame.width == 0 || frame.height == 0)
        return false;
    if (!textures_)
        textures_ = Textures::acquire();
    if (!light_)
        light_ = gs_texrender_create(GS_RGBA16F, GS_ZS_NONE);
    for (gs_texrender_t *&target : halation_)
        if (!target)
            target = gs_texrender_create(GS_RGBA16F, GS_ZS_NONE);
    if (!quad_) {
        gs_render_start(true);
        static const float corners[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        for (const auto &corner : corners) {
            gs_texcoord(corner[0], corner[1], 0);
            gs_vertex2f(corner[0], corner[1]);
        }
        quad_ = gs_render_save();
    }
    if (!all_visible_) {
        static const uint8_t white[4] = {255, 255, 255, 255};
        const uint8_t *data = white;
        all_visible_ = gs_texture_create(1, 1, GS_RGBA, 1, &data, 0);
    }
    if (!uncovered_) {
        static const uint8_t black[4] = {0, 0, 0, 0};
        const uint8_t *data = black;
        uncovered_ = gs_texture_create(1, 1, GS_RGBA, 1, &data, 0);
    }
    if (!light_ || !halation_[0] || !halation_[1] || !quad_ || !all_visible_ || !uncovered_)
        return false;

    gs_blend_state_push();
    gs_enable_depth_test(false);
    gs_enable_stencil_test(false);
    gs_set_cull_mode(GS_NEITHER);
    gs_enable_color(true, true, true, true);
    gs_texrender_reset(light_);
    const bool begun = gs_texrender_begin(light_, frame.width, frame.height);
    if (begun) {
        vec4 clear;
        vec4_zero(&clear);
        gs_clear(GS_CLEAR_COLOR, &clear, 1.0f, 0);
        gs_ortho(0.0f, static_cast<float>(frame.width), 0.0f, static_cast<float>(frame.height),
                 -100.0f, 100.0f);
        gs_enable_blending(true);
        gs_blend_function(GS_BLEND_ONE, GS_BLEND_ONE);
        gs_load_vertexbuffer(quad_);
        gs_load_indexbuffer(nullptr);
        for (const Frame &each : frames) {
            if (each.width != frame.width || each.height != frame.height ||
                each.frame_width <= 0.0 || each.brightness <= 0.0)
                continue;
            draw_veil(effect, definition, each);
            draw_stack(effect, definition, each);
        }
        gs_load_vertexbuffer(nullptr);
        gs_texrender_end(light_);
        blur_halation(effect, frame.width, frame.height);
    }
    gs_blend_state_pop();
    return begun;
}

namespace {
/* How close the light is to crossing the edge of the frame: 1 on the edge,
 * falling off within a few hundredths of the frame width on either side.
 * `across` is set when the nearest edge is a left or right one. */
double gate_crossing(const Frame &frame, bool *across)
{
    const double x = frame.light_in_frame.x();
    const double y = frame.light_in_frame.y();
    const double aspect = frame.frame_aspect;
    const double horizontal = std::min(std::abs(x), std::abs(1.0 - x));
    const double vertical = std::min(std::abs(y), std::abs(1.0 - y)) * aspect;
    /* Past a corner the light is off the picture in both directions. */
    const bool beyond_x = x < 0.0 || x > 1.0;
    const bool beyond_y = y < 0.0 || y > 1.0;
    double distance = std::min(horizontal, vertical);
    bool side = horizontal <= vertical;
    if (beyond_x && !beyond_y) { distance = horizontal; side = true; }
    if (beyond_y && !beyond_x) { distance = vertical; side = false; }
    if (beyond_x && beyond_y)
        distance = std::hypot(horizontal, vertical);
    if (across)
        *across = side;
    const double width = 0.022;
    return std::exp(-(distance / width) * (distance / width));
}

/* Objects that sit on the light rather than travel along the lens axis. */
bool on_source(const Object &o)
{
    switch (o.type) {
    case ObjectType::Glow: case ObjectType::Rays: case ObjectType::Glint:
    case ObjectType::Shimmer: case ObjectType::SpikeBall: case ObjectType::Sparkle:
    case ObjectType::Ring:
        return std::abs(o.distance) < 0.001;
    default:
        return false;
    }
}

/* Internal reflections: they travel along the axis through the frame centre. */
bool is_reflection(ObjectType type)
{
    return type == ObjectType::Iris || type == ObjectType::MultiIris ||
           type == ObjectType::Hoop || type == ObjectType::Caustic;
}

/* Past the frame edge, in frame widths: the source's own image is gone by
 * kGateCut, the lens light it caused fades over kGateFade. */
constexpr double kGateCut = 0.03;
constexpr double kGateFade = 0.06;

/* How far the light is outside the frame, in frame widths. */
double outside_frame(const Frame &frame)
{
    const double x = frame.light_in_frame.x(), y = frame.light_in_frame.y();
    const double dx = std::max({0.0, -x, x - 1.0});
    const double dy = std::max({0.0, -y, y - 1.0}) * frame.frame_aspect;
    return std::hypot(dx, dy);
}
} // namespace

void Renderer::draw_stack(gs_effect_t *effect, const Definition &definition, const Frame &frame)
{
    const QPointF source = frame.light;
    const QPointF middle = frame.middle;
    const double axis = std::atan2(middle.y() - source.y(), middle.x() - source.x());
    const double time = definition.shimmer_speed > 0.0 ? frame.time * definition.shimmer_speed * 5.0 : 0.0;
    const double flicker = definition.flicker > 0.0
        ? 1.0 + definition.flicker * (value_noise(frame.time * definition.flicker_speed) * 2.0 - 1.0)
        : 1.0;
    /* Dynamic triggering: the flare flares up as the source nears the edge. */
    const double edge = std::clamp(
        (std::max(std::abs(frame.light_in_frame.x() - 0.5),
                  std::abs(frame.light_in_frame.y() - 0.5)) - 0.28) / 0.22, 0.0, 1.0);
    /* Light offset from the lens centre, in frame widths. */
    const QPointF offset = (source - middle) / frame.frame_width;
    const double off_axis = std::hypot(offset.x(), offset.y());
    /* Reflections collapse onto the light at the centre of the lens and grow
     * as it moves off axis. */
    const double centred = std::clamp(off_axis / 0.3, 0.0, 1.0);
    const double outside = outside_frame(frame);
    const double reflection_gain = 0.5 + 0.5 * centred * centred * (3.0 - 2.0 * centred);
    /* Past the frame gate the light no longer reaches the picture: the image
     * of the source (core, glow, rays, streak) is cut off as it crosses the
     * edge, and the lens light it caused (reflections, dirt, orbs) dies away
     * just after. */
    const double cut = std::clamp(outside / kGateCut, 0.0, 1.0);
    const double source_past = 1.0 - cut * cut * (3.0 - 2.0 * cut);
    const double lens_past = std::exp(-(outside / kGateFade) * (outside / kGateFade));
    /* The aperture is part of the lens: every polygon reflection and the
     * diffraction star share its orientation whatever the light does. */
    const double aperture = frame.rotation + 0.35;
    /* Rays from scratches and dust change as the light crosses the glass. */
    const double light_phase = offset.x() * 1.7 + offset.y() * 1.1;

    const auto draw = [&](const Object &o, QPointF at, double half_x, double half_y,
                          const QColor &color, double power, double rotation, double seed,
                          double aperture_rotation, double phase) {
        const TypeInfo &type = info(o.type);
        /* libobs drops parameter values when a technique ends. */
        set_point(effect, "canvas", frame.width, frame.height);
        set_point(effect, "lightPos", source.x(), source.y());
        set_float(effect, "frameWidth", frame.frame_width);
        set_point(effect, "elementCenter", at.x(), at.y());
        set_point(effect, "elementExtent", half_x, half_y);
        if (gs_eparam_t *tint = param(effect, "tint")) {
            vec4 value;
            vec4_set(&value,
                     static_cast<float>(color.redF() * frame.tint.redF()),
                     static_cast<float>(color.greenF() * frame.tint.greenF()),
                     static_cast<float>(color.blueF() * frame.tint.blueF()),
                     static_cast<float>(power));
            gs_effect_set_vec4(tint, &value);
        }
        set_float(effect, "elementRotation", rotation);
        /* The background glow lies behind what covers the light: it is not
         * dimmed by the cover but hidden pixel by pixel where it stands. */
        const bool behind = coverage_ && o.background;
        if (behind) {
            set_texture(effect, "visibilityImage", all_visible_);
            set_float(effect, "visibilityU", 0.5);
            set_occlusion_response(effect, OcclusionResponse{});
        } else {
            bind_visibility(effect, frame);
            set_occlusion_response(effect, occlusion_response(o.type));
        }
        set_texture(effect, "coverageImage", behind ? coverage_ : uncovered_);
        set_float(effect, "glowProfile", o.background && o.type == ObjectType::Glow ? 1.0 : 0.0);
        set_float(effect, "dustAmount", definition.dust_amount);
        set_float(effect, "dirtAmount", definition.dirt_amount);
        set_float(effect, "backgroundMask", behind ? 1.0 : 0.0);
        set_float(effect, "apertureRotation", aperture_rotation);
        set_float(effect, "lightPhase", phase);
        set_float(effect, "softness", o.softness);
        set_float(effect, "dispersion", o.dispersion);
        set_float(effect, "complexity", o.complexity);
        set_float(effect, "randomness", o.randomness);
        set_float(effect, "elementSeed", seed);
        set_float(effect, "flareTime", time);
        /* Ghost atlas cell: polygon, round, rimmed bubble, soft blob. */
        int cell = o.complexity >= 3.0 ? 0 : 1;
        if (o.softness > 0.62)
            cell = 3;
        else if (o.complexity < 3.0 && o.softness < 0.32)
            cell = 2;
        set_float(effect, "ghostCell", cell);
        const double element_off_axis = QLineF(at, middle).length() / (frame.frame_width * 0.5);
        set_float(effect, "ghostVignette", std::clamp((element_off_axis - 0.18) * 0.8, 0.0, 0.65));
        if (type.texture != TexNone)
            set_texture(effect, "elementTexture",
                        textures_->textures[static_cast<size_t>(type.texture)]);
        while (gs_effect_loop(effect, type.technique))
            gs_draw(GS_TRISTRIP, 0, 4);
    };

    /* The hot core is the brightest glow sitting on the light: only it
     * follows the light's Source Size, the bloom around it keeps its size. */
    double core_brightness = 0.0;
    for (const Object &o : definition.objects)
        if (o.visible && !o.background && o.type == ObjectType::Glow && on_source(o))
            core_brightness = std::max(core_brightness, o.brightness);
    const auto hot_core = [&](const Object &o) {
        return o.type == ObjectType::Glow && !o.background && on_source(o) &&
               o.brightness >= core_brightness * 0.5;
    };

    /* Glare is the light's own scatter: a dimmer light shows less of it, so
     * the blooms, rays and stars on the light shrink with its energy while
     * the reflections (aperture images) keep their size and only dim. */
    const double glare = std::clamp(std::pow(std::max(frame.brightness, 0.001), 0.3), 0.3, 1.8);
    const auto glare_bound = [&](const Object &o) {
        if (!on_source(o) && !(o.type == ObjectType::Streak && std::abs(o.distance) < 0.001))
            return false;
        switch (o.type) {
        case ObjectType::Glow: return !o.background && !hot_core(o);
        case ObjectType::Rays: case ObjectType::Shimmer: case ObjectType::SpikeBall:
        case ObjectType::Glint: case ObjectType::Sparkle: case ObjectType::Streak:
            return true;
        default: return false;
        }
    };

    bool gate_across = true;
    const double gate = (definition.edge_flash > 0.0 || definition.edge_strike > 0.0)
        ? gate_crossing(frame, &gate_across) : 0.0;
    const double gate_flash = 1.0 + std::clamp(definition.edge_flash, 0.0, 2.0) * gate * 1.6;

    int index = 0;
    for (const Object &o : definition.objects) {
        ++index;
        if (!o.visible || o.brightness <= 0.0)
            continue;
        const TypeInfo &type = info(o.type);
        if (type.texture != TexNone && !textures_->textures[static_cast<size_t>(type.texture)])
            continue;
        const QPointF at = source + (middle - source) * o.distance;
        const double half = o.scale * frame.scale * frame.frame_width *
                            (on_source(o) ? frame.source_scale : 1.0) *
                            (hot_core(o) ? frame.core_scale : 1.0) *
                            (glare_bound(o) ? glare : 1.0);
        const double rotation = o.rotation * kPiValue / 180.0;
        const bool source_bound = o.type == ObjectType::Glow || o.type == ObjectType::Streak ||
                                  o.type == ObjectType::LensTexture;
        const bool on_light = on_source(o) || o.background ||
            (o.type == ObjectType::Streak && std::abs(o.distance) < 0.001);
        double power = o.brightness * frame.brightness * flicker * gate_flash *
            (on_light ? source_past : lens_past) *
            (1.0 + edge * definition.edge_flare_up * (source_bound ? 1.0 : 0.3));
        if (is_reflection(o.type))
            power *= reflection_gain;
        /* The diffraction star belongs to the aperture; the other bursts
         * evolve with the light's position. */
        const double phase = o.type == ObjectType::Glint ? light_phase * 0.2 : light_phase;

        if (o.type == ObjectType::LensTexture) {
            draw(o, middle, frame.frame_width * 0.5, frame.frame_width * 0.28125, o.color, power,
                 0.0, index, 0.0, 0.0);
        } else if (o.type == ObjectType::MultiIris) {
            const int count = std::clamp(static_cast<int>(o.complexity), 1, 40);
            Object one = o;
            one.complexity = scatter(index, 99) > 0.5 ? 7.0 : 0.0;
            const double base_hue = std::max(0.0, static_cast<double>(o.color.hslHueF()));
            for (int i = 0; i < count; ++i) {
                const double position = 0.18 + (i + scatter(index, i) * 0.9) / count * 2.1 * o.distance;
                const double grow = 0.25 + 1.9 * std::pow(scatter(index, i + 40), 2.2);
                const double size = half * grow;
                /* One lens, one set of coatings: reflections share a few hues
                 * instead of each picking its own. */
                const double pick = scatter(index, i + 80);
                const double coat = pick < 0.55 ? 0.0 : pick < 0.8 ? 0.075 : -0.11;
                const double hue = std::fmod(base_hue + coat * (0.4 + o.randomness) +
                    (scatter(index, i + 200) - 0.5) * 0.05 * o.randomness + 1.0, 1.0);
                const double saturation = std::clamp(
                    o.color.hslSaturationF() * (1.15 - 0.25 * std::min(grow, 1.5)), 0.0, 1.0);
                const QColor color = QColor::fromHslF(static_cast<float>(hue),
                    static_cast<float>(saturation), static_cast<float>(o.color.lightnessF()));
                /* A larger reflection is further out of focus and spreads the
                 * same light over more glass, so it is softer and dimmer. */
                one.softness = std::clamp(o.softness + (grow - 0.7) * 0.16 +
                                          (scatter(index, i + 120) - 0.5) * 0.2, 0.05, 0.95);
                const double energy = std::clamp(std::pow(0.7 / grow, 0.5), 0.6, 1.6);
                const bool round = o.stretch == 1.0;
                const double turn = round ? axis : rotation;
                draw(one, source + (middle - source) * position, size, size * o.stretch, color,
                     power * energy * (0.55 + 0.6 * scatter(index, i + 160)), turn,
                     index + i * 0.31, round ? aperture : turn, 0.0);
            }
        } else if (o.type == ObjectType::Orbs) {
            const int count = std::clamp(static_cast<int>(o.complexity), 1, 160);
            Object one = o;
            one.complexity = 0.0;
            for (int i = 0; i < count; ++i) {
                const QPointF where = middle + QPointF((scatter(index, i) - 0.5) * frame.frame_width,
                    (scatter(index, i + 500) - 0.5) * frame.frame_width * 0.5625);
                const double d = QLineF(where, source).length() / (frame.frame_width * 0.42);
                const double lit = std::exp(-d * d) + 0.04;
                const double size = half * (0.2 + 1.6 * std::pow(scatter(index, i + 900), 2.0));
                draw(one, where, size, size * o.stretch, o.color,
                     power * lit * (0.3 + scatter(index, i + 1300)), 0.0, index + i * 0.17,
                     aperture, 0.0);
            }
        } else {
            const bool follows_axis = (o.type == ObjectType::Iris && o.stretch == 1.0) ||
                o.type == ObjectType::Hoop || o.type == ObjectType::Caustic;
            /* Ghosts swell as the source drifts away from the frame centre. */
            const double swell = o.type == ObjectType::Iris ? 1.0 + 0.5 * edge : 1.0;
            /* The streak texture only fills the middle of its strip. */
            const double tall = o.type == ObjectType::Streak ? 1.8 : 1.0;
            const double turn = rotation + (follows_axis ? axis : frame.rotation);
            const bool aperture_shaped = (o.type == ObjectType::Iris && o.stretch == 1.0) ||
                                         o.type == ObjectType::Glint;
            draw(o, at, half * swell, half * swell * o.stretch * tall, o.color, power,
                 turn, index * 1.37, aperture_shaped ? aperture + rotation : turn, phase);
        }
    }

    /* The gate strike: one long, thin line of light through the source,
     * perpendicular to the edge it crosses, in the colour of the light. */
    if (definition.edge_strike > 0.0 && gate > 0.002 && textures_->textures[static_cast<size_t>(TexStreak)]) {
        Object strike = default_object(ObjectType::Streak);
        strike.softness = 0.25;
        strike.dispersion = std::clamp(definition.aberration, 0.0, 1.0);
        strike.randomness = 0.2;
        QColor color(255, 244, 228);
        double brightest = -1.0;
        for (const Object &o : definition.objects)
            if (o.visible && !o.background && o.type == ObjectType::Glow && o.brightness > brightest) {
                brightest = o.brightness;
                color = o.color;
            }
        const double power = std::clamp(definition.edge_strike, 0.0, 2.0) * gate * frame.brightness *
                             flicker * 2.2;
        const double turn = frame.rotation + (gate_across ? 0.0 : kPiValue * 0.5);
        draw(strike, source, frame.frame_width * 1.25, frame.frame_width * 0.012 * 1.8, color,
             power, turn, 977.0, turn, 0.0);
    }
}

/* Veiling glare: a bright source lifts the whole lens a little, which ties
 * the objects into one image instead of separate sprites on top of it. */
void Renderer::draw_veil(gs_effect_t *effect, const Definition &definition, const Frame &frame)
{
    double energy = 0.0, r = 0.0, g = 0.0, b = 0.0;
    for (const Object &o : definition.objects) {
        if (!o.visible || o.background || o.type != ObjectType::Glow)
            continue;
        const double weight = o.brightness * std::min(o.scale, 0.35);
        energy += weight;
        r += o.color.redF() * weight;
        g += o.color.greenF() * weight;
        b += o.color.blueF() * weight;
    }
    if (energy <= 0.0001)
        return;
    const double edge = std::clamp(
        (std::max(std::abs(frame.light_in_frame.x() - 0.5),
                  std::abs(frame.light_in_frame.y() - 0.5)) - 0.28) / 0.22, 0.0, 1.0);
    const double outside = outside_frame(frame);
    const double gate = definition.edge_flash > 0.0 ? gate_crossing(frame, nullptr) : 0.0;
    const double power = std::min(energy, 1.2) * 0.075 * frame.brightness *
        /* crossing the gate, the whole lens flashes */
        (1.0 + std::clamp(definition.edge_flash, 0.0, 2.0) * gate * 7.0) *
        /* a dirty lens scatters more of the light into a haze around it */
        (0.35 + 0.65 * std::pow(std::clamp(definition.dirt_amount, 0.0, 2.0), 1.6)) *
        (1.0 + edge * definition.edge_flare_up * 0.5) *
        std::exp(-(outside / kGateFade) * (outside / kGateFade));
    if (power <= 0.0001)
        return;
    const double half = frame.frame_width * 1.1 * std::sqrt(std::max(0.05, frame.scale));
    set_point(effect, "canvas", frame.width, frame.height);
    set_point(effect, "elementCenter", frame.light.x(), frame.light.y());
    set_point(effect, "elementExtent", half, half);
    if (gs_eparam_t *tint = param(effect, "tint")) {
        vec4 value;
        vec4_set(&value, static_cast<float>(r / energy * frame.tint.redF()),
                 static_cast<float>(g / energy * frame.tint.greenF()),
                 static_cast<float>(b / energy * frame.tint.blueF()), static_cast<float>(power));
        gs_effect_set_vec4(tint, &value);
    }
    set_float(effect, "elementRotation", 0.0);
    bind_visibility(effect, frame);
    set_occlusion_response(effect, OcclusionResponse{});
    set_texture(effect, "coverageImage", uncovered_);
    set_float(effect, "backgroundMask", 0.0);
    set_float(effect, "softness", 1.0);
    set_float(effect, "elementSeed", 0.0);
    while (gs_effect_loop(effect, "Veil"))
        gs_draw(GS_TRISTRIP, 0, 4);
}

/* Two separable passes at quarter size. */
void Renderer::blur_halation(gs_effect_t *effect, uint32_t width, uint32_t height)
{
    const uint32_t small_width = std::max(1u, width / 4u);
    const uint32_t small_height = std::max(1u, height / 4u);
    gs_texture_t *from = gs_texrender_get_texture(light_);
    for (int pass = 0; pass < 6 && from; ++pass) {
        gs_texrender_t *to = halation_[static_cast<size_t>(pass & 1)];
        gs_texrender_reset(to);
        if (!gs_texrender_begin(to, small_width, small_height))
            return;
        gs_ortho(0.0f, static_cast<float>(small_width), 0.0f, static_cast<float>(small_height),
                 -100.0f, 100.0f);
        gs_enable_blending(false);
        const double spread = pass < 2 ? 1.0 : pass < 4 ? 2.6 : 6.0;
        set_texture(effect, "image", from);
        set_point(effect, "blurStep", pass & 1 ? 0.0 : spread / small_width,
                  pass & 1 ? spread / small_height : 0.0);
        while (gs_effect_loop(effect, "Blur"))
            gs_draw_sprite(from, 0, small_width, small_height);
        gs_texrender_end(to);
        from = gs_texrender_get_texture(to);
    }
}

void Renderer::bind_composite(gs_effect_t *effect, const Definition &definition,
                              const Frame &frame) const
{
    set_texture(effect, "flareImage", gs_texrender_get_texture(light_));
    set_texture(effect, "bloomImage", gs_texrender_get_texture(halation_[1]));
    set_point(effect, "canvas", frame.width, frame.height);
    set_float(effect, "aberration", definition.aberration);
    set_float(effect, "flareTime", definition.animated() ? frame.time : 0.0);
}

} // namespace fxm::flare
