#pragma once

/* Flux Flare: the Lens Flare effect as a stack of lens objects.
 *
 * The stack lives in LayerEffect::extension_parameters_json. Brightness, scale,
 * rotation, tint, opacity and position stay on the effect's own (keyframeable)
 * properties. The renderer is shared by the compositor and the designer. */

#include <QColor>
#include <QPointF>
#include <QString>
#include <QVector3D>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct gs_effect;
typedef struct gs_effect gs_effect_t;
struct gs_texture;
typedef struct gs_texture gs_texture_t;
struct gs_texture_render;
typedef struct gs_texture_render gs_texrender_t;
struct gs_vertex_buffer;
typedef struct gs_vertex_buffer gs_vertbuffer_t;
struct LayerEffect;
struct Layer;
struct Title;

namespace fxm::flare {

enum class ObjectType {
    Glow, Streak, Rays, Iris, Ring, Glint, Shimmer, SpikeBall,
    Sparkle, Hoop, Caustic, LensTexture, MultiIris, Orbs, Count
};
constexpr int kObjectTypeCount = static_cast<int>(ObjectType::Count);
constexpr int kMaxObjects = 32;

struct Object {
    QString name;
    ObjectType type = ObjectType::Glow;
    QColor color = QColor(255, 255, 255);
    double brightness = 1.0;
    double scale = 0.3;      /* half size relative to the frame width */
    double stretch = 1.0;    /* height / width */
    double distance = 0.0;   /* 0 = light, 1 = frame centre, 2 = mirrored */
    double rotation = 0.0;   /* degrees */
    double softness = 0.5;
    double dispersion = 0.0;
    double complexity = 6.0;
    double randomness = 0.3;
    bool visible = true;
    /* Background glow: atmospheric scatter around the light. It stays behind
     * whatever covers the light and keeps glowing around it, unoccluded. */
    bool background = false;
};

struct Definition {
    QString name;
    QString folder;
    double aberration = 0.35;
    double edge_flare_up = 0.8;
    double flicker = 0.0;
    double flicker_speed = 3.0;
    double shimmer_speed = 0.0;
    std::vector<Object> objects;
    /* Set by apply_lens at render time, never saved with the stack. */
    double dust_amount = 1.0;   /* specks on the glass (lens textures) */
    double dirt_amount = 1.0;   /* smudges, hairs and the veiling haze they cause */
    double edge_flash = 0.0;    /* the lens flashes as the light crosses the frame edge */
    double edge_strike = 0.0;   /* the gate's edge diffracts it into a strike */

    bool animated() const;
};

/* Stable English identifiers; the UI translates its own labels. */
const char *object_type_id(ObjectType type);
const char *object_type_name(ObjectType type);
Object default_object(ObjectType type);

const std::vector<Definition> &builtin_presets();
const Definition *builtin_preset(const QString &name);

std::string definition_to_json(const Definition &definition);
bool definition_from_json(const std::string &json, Definition *definition);
/* The stack an effect renders. Flares saved by the previous Lens Flare have no
 * stack and get the preset closest to their profile. */
Definition effect_definition(const LayerEffect &effect);
/* Marks the wide glow (bloom, veil) of a stack that has never chosen its
 * background glow: the largest glow on the light other than the hot core. */
void assign_background_glow(Definition &definition);
/* Half size of the background glow, as a fraction of the frame width at
 * scale 1; 0 when the stack has none. */
double background_glow_extent(const Definition &definition);
/* Radius of the main glow's hot core, as a fraction of the frame width at
 * scale 1. Occlusion measures how much of this disc is covered, weighted
 * towards its centre like the glow's own light. */
double glow_core_radius(const Definition &definition);
/* Tint colour of an effect; the previous default amber counts as untinted. */
QColor effect_tint(const LayerEffect &effect, uint32_t argb);
/* Rotation in degrees; the generic 135 degree default of older flares is none. */
double effect_rotation(const LayerEffect &effect, double angle);
/* Gives an effect its own stack, converting the old defaults on the way. */
void store_definition(LayerEffect &effect, const Definition &definition);
/* Makes a new Lens Flare carry the default stack. */
void initialize_effect(LayerEffect &effect);

/* Where the light of a flare comes from. It is part of the effect, not of the
 * look, so presets never carry it and applying a preset keeps it. */
enum class SourceMode { Manual = 0, Point3D = 1, SceneLights = 2 };

struct SourceLink {
    SourceMode mode = SourceMode::Manual;
    std::string light_id;          /* scene lights: one Light layer, empty = all */
    bool light_color = true;       /* scene lights: tint each flare by its light */
    bool depth_scale = true;       /* 3D: the source shrinks with distance */
    bool occlusion = true;         /* 3D objects in front of the light hide it */
    bool layer_order = false;      /* layers stacked above the light hide it too */
    bool background_glow = true;   /* occluded: the background glow stays behind */
};

/* The state of the lens the flare is seen through. Like the source it belongs
 * to the effect: presets never carry it and applying one keeps it. 1 is the
 * look the stack was designed with; 0 removes it; 2 doubles it. A stack with
 * no lens texture gets one above 1. */
struct LensState {
    double dirt = 1.0;
    double dust = 1.0;
    double dispersion = 1.0;
    /* The frame gate: as the light crosses the edge of the picture the lens
     * flashes, and the gate's straight edge diffracts the light into a strike
     * across the frame, perpendicular to that edge. 0 = off. */
    double edge_flash = 0.0;
    double edge_strike = 0.0;
};

LensState effect_lens(const LayerEffect &effect);
void store_lens(LayerEffect &effect, const LensState &lens);
/* The stack as this lens shows it. */
void apply_lens(Definition &definition, const LensState &lens);

SourceLink effect_source(const LayerEffect &effect);
void store_source(LayerEffect &effect, const SourceLink &link);
/* True when the flare moves with the camera or the lights rather than with its
 * own properties only; such output cannot be cached by its parameters. */
bool effect_follows_scene(const LayerEffect &effect);

/* One light of the scene as the active camera sees it. */
struct SceneSource {
    QPointF canvas;            /* title canvas pixels */
    QColor color = QColor(255, 255, 255);
    double intensity = 1.0;    /* light intensity, 1 = 100 % */
    double depth_scale = 1.0;  /* apparent size of the source against z = 0 */
    double size = 1.0;         /* the light's own source size and brightness */
    double visibility = 1.0;   /* spot cone facing the lens */
    double radius = 12.0;      /* apparent radius of the emitter, canvas pixels */
    double glow_radius = 0.0;  /* half size of the background glow, canvas pixels */
    bool spatial = false;      /* has a position in the scene, for depth tests */
    QVector3D world;           /* scene position (spatial sources) */
    double distance = 0.0;     /* from the camera; infinite for the sun */
    int layer_index = -1;      /* stacking place of the light layer, -1 none */
};

/* Projects the sources of a 3D or scene-light flare through the active camera.
 * `point` is the 3D position (canvas pixels, z away from the camera) used by
 * SourceMode::Point3D. `visible` decides whether a Light layer takes part.
 * Sources behind the camera are left out. */
std::vector<SceneSource> scene_sources(const Title &title, double title_time,
                                       const SourceLink &link, const QVector3D &point,
                                       const std::function<bool(const Layer &)> &visible);

/* Placement of one flare on a surface, in surface pixels. */
struct Frame {
    uint32_t width = 0;
    uint32_t height = 0;
    QPointF light;
    QPointF middle;            /* centre of the lens: the middle of the frame */
    QPointF light_in_frame;    /* light position relative to the frame, 0..1 */
    double frame_width = 0.0;  /* sizes are relative to this */
    double frame_aspect = 0.5625; /* frame height / width */
    double rotation = 0.0;     /* radians */
    double brightness = 1.0;
    double scale = 1.0;
    double source_scale = 1.0; /* extra size of the objects sitting on the light */
    double core_scale = 1.0;   /* extra size of the hot core (the light's Source Size) */
    QColor tint = QColor(255, 255, 255);
    double time = 0.0;
    int visibility_slot = -1;  /* texel of the occlusion strip, -1 = unoccluded */
};

/* Width of the strip that holds how visible each flare source is. */
constexpr int kVisibilitySlots = 256;

class Textures;

/* Owns the accumulation targets. Every call, including destruction, must be
 * made inside the libobs graphics context. */
class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    /* Sums the objects' light into a floating point surface and blurs a
     * quarter size copy of it. */
    bool accumulate(gs_effect_t *effect, const Definition &definition, const Frame &frame);
    /* Several lights share one lens: their objects sum into the same surface.
     * The frames must all have the same size. */
    bool accumulate(gs_effect_t *effect, const Definition &definition,
                    const std::vector<Frame> &frames);
    /* Binds the results to the "Draw" technique, which composites them. */
    void bind_composite(gs_effect_t *effect, const Definition &definition,
                        const Frame &frame) const;
    /* The occlusion strip read by the objects: texel `visibility_slot` of
     * each frame is how much of its source is uncovered. Null: all visible. */
    void set_visibility(gs_texture_t *strip) { visibility_ = strip; }
    /* Background glow: how covered each pixel of the frame is by what stands
     * in front of the light. With it set, the background objects ignore the
     * occlusion strip and are masked per pixel instead. Null: no split. */
    void set_coverage(gs_texture_t *coverage) { coverage_ = coverage; }

private:
    void draw_stack(gs_effect_t *effect, const Definition &definition, const Frame &frame);
    void draw_veil(gs_effect_t *effect, const Definition &definition, const Frame &frame);
    void bind_visibility(gs_effect_t *effect, const Frame &frame) const;
    void blur_halation(gs_effect_t *effect, uint32_t width, uint32_t height);

    std::shared_ptr<Textures> textures_;
    gs_texrender_t *light_ = nullptr;
    std::array<gs_texrender_t *, 2> halation_{};
    gs_vertbuffer_t *quad_ = nullptr;
    gs_texture_t *visibility_ = nullptr;
    gs_texture_t *all_visible_ = nullptr;
    gs_texture_t *coverage_ = nullptr;
    gs_texture_t *uncovered_ = nullptr;
};

} // namespace fxm::flare
