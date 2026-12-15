#pragma once

/* Shared building blocks of the built-in template series: palette, fonts and
 * the Builder that authors ordinary Flux Motion layers. Internal to the
 * builtin-templates*.cpp translation units. */

#include "builtin-templates.h"
#include "title-rich-text.h"

#include <QFont>
#include <QFontMetricsF>
#include <QString>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>

namespace fxm::templates::kit {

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

inline void set_channels(AnimatedProperty &a, AnimatedProperty &r, AnimatedProperty &g,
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

inline void hold_at(Title &title, double duration, double pause)
{
    title.duration = duration;
    title.playback_mode = 2;
    title.pause_time = pause;
    title.loop_start = pause;
    title.loop_end = pause;
}

inline void loop_between(Title &title, double duration, double start, double end)
{
    title.duration = duration;
    title.playback_mode = 1;
    title.loop_type = 0;
    title.loop_start = start;
    title.loop_end = end;
    title.pause_time = start;
}

using Dir = LayerTransitionDirection;

/* ── Scene-mask windows ──────────────────────────────────────────────
 * Each window is a thin frame, a dark idle fill and the scene-mask layer on
 * top. Until an OBS scene is assigned the window reads as an empty screen. */
inline void window(Builder &b, const std::string &name, double x, double y, double w,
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

inline std::shared_ptr<Layer> label(const std::shared_ptr<Layer> &layer)
{
    layer->expose_text = false; /* fixed wording, kept out of the cue table */
    return layer;
}

constexpr uint32_t kStudio = 0xFF0A101C;
constexpr uint32_t kSlate = 0xFF152036;
constexpr uint32_t kElectric = 0xFF2F7BFF;
constexpr uint32_t kSteel = 0xFF9FB3D1;

constexpr uint32_t kIndigo = 0xFF15123B;
constexpr uint32_t kIndigoSoft = 0xFF252061;
constexpr uint32_t kViolet = 0xFF6C4CFF;
constexpr uint32_t kTeal = 0xFF2EE6B6;
constexpr uint32_t kMist = 0xFFC9C6F5;

/* ── Keyframes ───────────────────────────────────────────────────────
 * Times are seconds from the layer's In point, like every keyframe. */
struct Key {
    double time;
    double value;
};

struct Key2 {
    double time;
    double x;
    double y;
};

inline void keys(AnimatedProperty &property, std::initializer_list<Key> list,
                 EasingType easing = EasingType::EaseInOut)
{
    property.keyframes.clear();
    for (const Key &key : list) {
        Keyframe frame;
        frame.time = key.time;
        frame.value = key.value;
        frame.easing = easing;
        property.keyframes.push_back(frame);
    }
    if (!property.keyframes.empty())
        property.static_value = property.keyframes.front().value;
}

inline void keys(AnimatedVectorProperty &property, std::initializer_list<Key2> list,
                 EasingType easing = EasingType::EaseInOut)
{
    property.keyframes.clear();
    for (const Key2 &key : list) {
        VectorKeyframe frame;
        frame.time = key.time;
        frame.value.x = key.x;
        frame.value.y = key.y;
        frame.easing = easing;
        property.keyframes.push_back(frame);
    }
    if (!property.keyframes.empty()) {
        property.static_value.x = property.keyframes.front().value.x;
        property.static_value.y = property.keyframes.front().value.y;
    }
    property.recalculate_rove_times();
}

/* Horizontal scale animation with the vertical scale kept at 100 %. */
inline void keys_scale_x(Layer &layer, std::initializer_list<Key> list,
                         EasingType easing = EasingType::EaseInOut)
{
    layer.scale_lock = false;
    layer.scale.keyframes.clear();
    for (const Key &key : list) {
        VectorKeyframe frame;
        frame.time = key.time;
        frame.value = {key.value, 1.0, 1.0};
        frame.easing = easing;
        layer.scale.keyframes.push_back(frame);
    }
    if (!layer.scale.keyframes.empty())
        layer.scale.static_value = layer.scale.keyframes.front().value;
}

/* Uniform scale animation. */
inline void keys_scale(Layer &layer, std::initializer_list<Key> list,
                       EasingType easing = EasingType::EaseInOut)
{
    layer.scale_lock = true;
    layer.scale.keyframes.clear();
    for (const Key &key : list) {
        VectorKeyframe frame;
        frame.time = key.time;
        frame.value = {key.value, key.value, 1.0};
        frame.easing = easing;
        layer.scale.keyframes.push_back(frame);
    }
    if (!layer.scale.keyframes.empty())
        layer.scale.static_value = layer.scale.keyframes.front().value;
}

/* Puts a layer in 3D space at (x, y, z) in title units. */
inline void place_3d(Layer &layer, double x, double y, double z)
{
    layer.position.static_value = {x, y, z};
    layer.position_z.static_value = z;
    set_layer_dimension_mode_preserving_position_track(layer, LayerDimensionMode::ThreeD);
    layer.position_3d.static_value = {x, y, z};
    layer.position_3d.keyframes.clear();
    layer.depth_mode = LayerDepthMode::Automatic;
    layer.depth_test = true;
    layer.write_to_depth = true;
}

/* Series built in the other builtin-templates*.cpp files. */
void build_live_events(Builder &b, int id, const std::string &main);
void build_seminars(Builder &b, int id, const std::string &main);
void build_stinger(Builder &b, int id, const std::string &main);
void build_virtual_set(Builder &b, int id, const std::string &main);

/* Folder the Virtual Set models and textures are read from. Built-in
 * templates installed into a library use a copy inside that library, so the
 * saved files stay valid whichever host wrote them. */
void set_virtual_set_asset_root(const QString &path);
QString virtual_set_asset_root();

} // namespace fxm::templates::kit
