#include "mogrt-exporter.h"

#include "layer-transition.h"
#include "path-geometry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace fxm::mogrt {
namespace {

constexpr double kEpsilon = 1e-6;
constexpr double kThird = 100.0 / 3.0;

/* ── Keyframe tracks ──────────────────────────────────────────────────
 * "o"/"i" are the outgoing and incoming interpolation of a key: l(inear),
 * h(old) or b(ezier) with speed (units per second) and influence (%). */

struct OutKey {
    double t = 0.0;
    double v = 0.0;
    char out = 'l';
    char in = 'l';
    double out_speed = 0.0, out_influence = kThird;
    double in_speed = 0.0, in_influence = kThird;
};

std::vector<OutKey> convert_keys(AnimatedProperty property)
{
    std::sort(property.keyframes.begin(), property.keyframes.end(),
              [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });

    /* The legacy quadratic ease-in-out is two quadratic halves. */
    for (size_t i = 0; i + 1 < property.keyframes.size(); ++i) {
        const Keyframe left = property.keyframes[i];
        const Keyframe right = property.keyframes[i + 1];
        if (left.temporal_velocity_explicit || right.temporal_velocity_explicit ||
            left.easing != EasingType::EaseInOut ||
            std::abs(right.value - left.value) < kEpsilon)
            continue;
        Keyframe middle = left;
        middle.time = 0.5 * (left.time + right.time);
        middle.value = 0.5 * (left.value + right.value);
        middle.easing = EasingType::EaseOut;
        property.keyframes[i].easing = EasingType::EaseIn;
        property.keyframes.insert(property.keyframes.begin() + i + 1, middle);
        ++i;
    }

    std::vector<OutKey> keys;
    for (const Keyframe &key : property.keyframes) {
        OutKey out;
        out.t = key.time;
        out.v = key.value;
        keys.push_back(out);
    }

    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const TemporalBezierSegment s = property.temporal_segment(i);
        const double span = s.end_time - s.start_time;
        const double delta = s.end_value - s.start_value;
        OutKey &a = keys[i];
        OutKey &b = keys[i + 1];
        if (s.hold) {
            a.out = 'h';
            continue;
        }
        if (span <= kEpsilon)
            continue;
        const double slope = delta / span;
        auto bezier = [&](double out_speed, double out_influence,
                          double in_speed, double in_influence) {
            a.out = b.in = 'b';
            a.out_speed = out_speed;
            a.out_influence = out_influence;
            b.in_speed = in_speed;
            b.in_influence = in_influence;
        };
        if (!s.legacy) {
            bezier(s.outgoing_speed, 100.0 * s.outgoing_influence,
                   s.incoming_speed, 100.0 * s.incoming_influence);
            continue;
        }
        switch (s.legacy_easing) {
        case EasingType::EaseIn:
            bezier(0.0, kThird, 2.0 * slope, kThird);
            break;
        case EasingType::EaseOut:
            bezier(2.0 * slope, kThird, 0.0, kThird);
            break;
        case EasingType::EaseInOut: /* only flat segments remain */
            break;
        case EasingType::Bezier: {
            const double x1 = std::clamp((double)s.legacy_cx1, 0.001, 1.0);
            const double x2 = std::clamp((double)s.legacy_cx2, 0.0, 0.999);
            bezier(slope * s.legacy_cy1 / x1, 100.0 * x1,
                   slope * (1.0 - s.legacy_cy2) / (1.0 - x2), 100.0 * (1.0 - x2));
            break;
        }
        default:
            break;
        }
    }
    return keys;
}

QJsonObject static_track(double value)
{
    return QJsonObject{{QStringLiteral("v"), value}};
}

QJsonObject keyed_track(const std::vector<OutKey> &keys)
{
    QJsonArray array;
    for (const OutKey &k : keys) {
        QJsonObject o{{QStringLiteral("t"), k.t}, {QStringLiteral("v"), k.v},
                      {QStringLiteral("o"), QString(QLatin1Char(k.out))},
                      {QStringLiteral("i"), QString(QLatin1Char(k.in))}};
        if (k.out == 'b') {
            o.insert(QStringLiteral("os"), k.out_speed);
            o.insert(QStringLiteral("oi"), std::clamp(k.out_influence, 0.1, 100.0));
        }
        if (k.in == 'b') {
            o.insert(QStringLiteral("is"), k.in_speed);
            o.insert(QStringLiteral("ii"), std::clamp(k.in_influence, 0.1, 100.0));
        }
        array.append(o);
    }
    return QJsonObject{{QStringLiteral("keys"), array}};
}

/* Linear keys sampled at the title frame rate, with collinear runs removed. */
QJsonObject sampled_track(const std::function<double(double)> &value,
                          double start, double end, double fps)
{
    const int frames = std::max(1, static_cast<int>(std::ceil((end - start) * fps)));
    std::vector<OutKey> keys;
    for (int i = 0; i <= frames; ++i) {
        OutKey k;
        k.t = std::min(end, start + i / fps);
        k.v = value(k.t);
        while (keys.size() >= 2) {
            const OutKey &a = keys[keys.size() - 2];
            const OutKey &b = keys.back();
            const double expected = a.v + (k.v - a.v) * (b.t - a.t) / std::max(kEpsilon, k.t - a.t);
            if (std::abs(expected - b.v) > 0.01)
                break;
            keys.pop_back();
        }
        keys.push_back(k);
    }
    const bool constant = std::all_of(keys.begin(), keys.end(), [&](const OutKey &k) {
        return std::abs(k.v - keys.front().v) < 1e-4;
    });
    return constant ? static_track(keys.front().v) : keyed_track(keys);
}

/* ── Transitions ──────────────────────────────────────────────────────*/

enum class Channel { Opacity, Scale, X, Y, Blur, Wipe };

/* Value of one channel at the fully-hidden end of a transition, or false when
 * the transition does not drive that channel. */
bool hidden_value(const LayerTransition &t, Channel channel, double &value)
{
    using T = LayerTransitionType;
    using D = LayerTransitionDirection;
    const bool wipe = t.type == T::Wipe;
    const bool slide = t.type == T::Slide || t.type == T::BlurSlide;
    switch (channel) {
    case Channel::Opacity:
        value = 0.0;
        return !wipe;
    case Channel::Scale:
        value = t.scale_from;
        return t.type == T::Scale || t.type == T::ZoomBlur;
    case Channel::X:
        if (!slide || t.direction == D::Up || t.direction == D::Down)
            return false;
        value = t.direction == D::Right ? t.offset : -t.offset;
        return true;
    case Channel::Y:
        if (!slide || (t.direction != D::Up && t.direction != D::Down))
            return false;
        value = t.direction == D::Up ? -t.offset : t.offset;
        return true;
    case Channel::Blur:
        value = std::max(0.0, t.blur_amount);
        return t.type == T::OpacityBlur || t.type == T::BlurSlide || t.type == T::ZoomBlur;
    case Channel::Wipe:
        value = 0.0;
        return wipe;
    }
    return false;
}

double rest_value(Channel channel)
{
    return channel == Channel::Opacity || channel == Channel::Scale ||
                   channel == Channel::Wipe ? 1.0 : 0.0;
}

EasingType mirrored(EasingType easing)
{
    if (easing == EasingType::EaseIn) return EasingType::EaseOut;
    if (easing == EasingType::EaseOut) return EasingType::EaseIn;
    return easing;
}

/* The transition curve of a channel as an ordinary animated property. An
 * unset result means no transition drives the channel. */
bool transition_property(const Layer &layer, Channel channel,
                         AnimatedProperty &result,
                         const LayerTransition *only = nullptr)
{
    result = AnimatedProperty{"transition", rest_value(channel)};
    const double length = std::max(0.0, layer.out_time - layer.in_time);
    for (const LayerTransition &t : layer.transitions) {
        double hidden = 0.0;
        if (!t.enabled || (only && &t != only) || !hidden_value(t, channel, hidden))
            continue;
        const double duration = std::clamp(t.duration, 1e-3, std::max(1e-3, length));
        const EasingType easing = t.easing == EasingType::Bezier ? EasingType::EaseInOut : t.easing;
        Keyframe a, b;
        if (t.edge == LayerTransitionEdge::In) {
            a.time = layer.in_time;
            a.value = hidden;
            a.easing = easing;
            b.time = layer.in_time + duration;
            b.value = rest_value(channel);
            b.easing = EasingType::Linear;
        } else {
            a.time = layer.out_time - duration;
            a.value = rest_value(channel);
            a.easing = mirrored(easing);
            b.time = layer.out_time;
            b.value = hidden;
            b.easing = EasingType::Linear;
        }
        result.keyframes.push_back(a);
        result.keyframes.push_back(b);
    }
    std::stable_sort(result.keyframes.begin(), result.keyframes.end(),
                     [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    for (size_t i = 1; i < result.keyframes.size();) {
        if (result.keyframes[i].time - result.keyframes[i - 1].time < 1e-4)
            result.keyframes.erase(result.keyframes.begin() + i);
        else
            ++i;
    }
    return !result.keyframes.empty();
}

/* Authored keyframes count from the layer's In point; the exported tracks (and
 * the transition curves) use title time. */
AnimatedProperty in_title_time(AnimatedProperty property, const Layer &layer)
{
    for (Keyframe &k : property.keyframes)
        k.time += layer.in_time;
    return property;
}

/* Combines an authored property (already in output units through `convert`)
 * with the transition driving the same channel. */
QJsonObject combined_track(const AnimatedProperty &base, const Layer &layer,
                           Channel channel, bool additive, double unit,
                           double fps)
{
    AnimatedProperty transition;
    const bool has_transition = transition_property(layer, channel, transition);
    if (!has_transition) {
        if (!base.is_animated())
            return static_track(base.static_value * unit);
        AnimatedProperty scaled = in_title_time(base, layer);
        for (Keyframe &k : scaled.keyframes) {
            k.value *= unit;
            k.incoming_speed *= unit;
            k.outgoing_speed *= unit;
        }
        return keyed_track(convert_keys(scaled));
    }
    if (!base.is_animated()) {
        for (Keyframe &k : transition.keyframes)
            k.value = (additive ? base.static_value + k.value
                                : base.static_value * k.value) * unit;
        return keyed_track(convert_keys(transition));
    }
    return sampled_track(
        [&](double t) {
            const double a = base.evaluate(t - layer.in_time);
            const double b = transition.evaluate(t);
            return (additive ? a + b : a * b) * unit;
        },
        layer.in_time, layer.out_time, fps);
}

/* One component of a 2D/3D vector track as a scalar property. */
AnimatedProperty component(const AnimatedVectorProperty &vector, int axis,
                           double fps, double start, double end)
{
    auto pick = [axis](const Vec2Value &v) { return axis == 0 ? v.x : v.y; };
    AnimatedProperty result{vector.name, pick(vector.static_value)};
    if (!vector.is_animated())
        return result;
    const bool exact = std::all_of(vector.keyframes.begin(), vector.keyframes.end(),
        [](const VectorKeyframe &k) {
            return !k.temporal_velocity_explicit && !k.rove_across_time &&
                   k.spatial_mode == SpatialInterpolationMode::Linear;
        });
    if (exact) {
        for (const VectorKeyframe &k : vector.keyframes) {
            Keyframe key;
            key.time = k.time;
            key.value = pick(k.value);
            key.easing = k.easing;
            key.cx1 = k.cx1; key.cy1 = k.cy1;
            key.cx2 = k.cx2; key.cy2 = k.cy2;
            result.keyframes.push_back(key);
        }
        return result;
    }
    /* Curved paths and authored velocities are reproduced frame by frame. */
    const int frames = std::max(1, static_cast<int>(std::ceil((end - start) * fps)));
    for (int i = 0; i <= frames; ++i) {
        Keyframe key;
        key.time = std::min(end, start + i / fps);
        key.value = pick(vector.evaluate(key.time));
        key.easing = EasingType::Linear;
        result.keyframes.push_back(key);
    }
    return result;
}

/* ── Description helpers ──────────────────────────────────────────────*/

QJsonArray rgb(uint32_t argb)
{
    return QJsonArray{((argb >> 16) & 0xFF) / 255.0, ((argb >> 8) & 0xFF) / 255.0,
                      (argb & 0xFF) / 255.0};
}

double alpha_of(uint32_t argb) { return ((argb >> 24) & 0xFF) / 255.0; }

uint32_t channel_color(const AnimatedProperty &a, const AnimatedProperty &r,
                       const AnimatedProperty &g, const AnimatedProperty &b,
                       double t)
{
    auto byte = [t](const AnimatedProperty &p) {
        return static_cast<uint32_t>(std::clamp(std::lround(p.evaluate(t)), 0L, 255L));
    };
    return (byte(a) << 24) | (byte(r) << 16) | (byte(g) << 8) | byte(b);
}

bool colors_animated(const AnimatedProperty &r, const AnimatedProperty &g,
                     const AnimatedProperty &b)
{
    return r.is_animated() || g.is_animated() || b.is_animated();
}

/* A time at which the layer is fully visible and at rest. */
double rest_time(const Title &title, const Layer &layer)
{
    const double hold = title.playback_mode == 1 ? title.loop_start
        : (title.playback_mode == 2 ? title.pause_time : 0.5 * title.duration);
    /* Layer time, which is what authored properties are evaluated at. */
    return std::clamp(hold - layer.in_time, 0.0,
                      std::max(0.0, layer.out_time - layer.in_time));
}

const LayerEffect *find_enabled_effect(const Layer &layer, LayerEffectType type)
{
    for (const LayerEffect &effect : layer.effects)
        if (effect.type == type && effect.enabled)
            return &effect;
    return nullptr;
}

QJsonObject describe_text(const Title &title, const Layer &layer,
                          QStringList &warnings)
{
    const double t = rest_time(title, layer);
    const QString content = QString::fromStdString(layer.text_content);
    const QString family = QString::fromStdString(layer.font_family);
    const QString style = QString::fromStdString(layer.font_style);
    const double size = std::max(1.0, layer.font_size_prop.is_animated()
        ? layer.font_size_prop.evaluate(t) : double(layer.font_size));
    const double tracking = layer.char_tracking_prop.is_animated()
        ? layer.char_tracking_prop.evaluate(t) : double(layer.char_tracking);

    QFont font(family);
    if (!style.isEmpty())
        font.setStyleName(style);
    font.setPixelSize(static_cast<int>(std::lround(size)));
    if (layer.font_bold) font.setBold(true);
    if (layer.font_italic) font.setItalic(true);
    font.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
    if (layer.text_style == 1)
        font.setCapitalization(QFont::AllUppercase);
    const QFontMetricsF metrics(font);

    const bool hug = layer.text_box_width_to_text;
    double width = layer.rect_width;
    const double height = layer.rect_height;
    double natural = 0.0;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &line : lines)
        natural = std::max(natural, metrics.horizontalAdvance(line));
    if (hug)
        width = std::min(std::ceil(natural),
                         std::max(1.0, double(layer.max_text_box_width)));

    int line_count = lines.size();
    if (!hug && layer.text_overflow_mode == 0) {
        line_count = 0;
        for (const QString &line : lines) {
            QTextLayout text_layout(line, font);
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            text_layout.setTextOption(option);
            text_layout.beginLayout();
            int wrapped = 0;
            for (;;) {
                QTextLine text_line = text_layout.createLine();
                if (!text_line.isValid()) break;
                text_line.setLineWidth(std::max(1.0, width));
                ++wrapped;
            }
            text_layout.endLayout();
            line_count += std::max(1, wrapped);
        }
    }
    const bool boxed = !hug && layer.text_overflow_mode == 0 &&
                       (line_count > 1 || height >= metrics.lineSpacing() * 1.9);

    const double line_height = metrics.lineSpacing() + layer.text_leading;
    const double block = metrics.height() + (line_count - 1) * line_height;
    const double top_edge = -layer.origin_y * height;
    const double block_top = layer.align_v == 0 ? top_edge
        : (layer.align_v == 2 ? top_edge + height - block
                              : top_edge + 0.5 * (height - block));
    const int justify = layer.align_h == 1 ? 1 : (layer.align_h == 2 ? 2 : 0);
    const double anchor_x = -layer.origin_x * width + width * 0.5 * justify;

    const uint32_t color = channel_color(layer.text_color_a, layer.text_color_r,
                                         layer.text_color_g, layer.text_color_b, t);
    if (colors_animated(layer.text_color_r, layer.text_color_g, layer.text_color_b))
        warnings << QStringLiteral("%1: animated text colour is exported as a fixed colour.")
                        .arg(QString::fromStdString(layer.name));
    if (layer.rich_text.ranges.size() > 1)
        warnings << QStringLiteral("%1: mixed text styles are exported with the layer's base style.")
                        .arg(QString::fromStdString(layer.name));
    if (layer.type == LayerType::Clock)
        warnings << QStringLiteral("%1: the clock is exported as ordinary, non-running text.")
                        .arg(QString::fromStdString(layer.name));
    if (!layer.text_animators.animators.empty())
        warnings << QStringLiteral("%1: text animators are not exported.")
                        .arg(QString::fromStdString(layer.name));

    QJsonObject text{
        {QStringLiteral("content"), content},
        {QStringLiteral("family"), family},
        {QStringLiteral("style"), style},
        {QStringLiteral("bold"), layer.font_bold},
        {QStringLiteral("italic"), layer.font_italic},
        {QStringLiteral("size"), size},
        {QStringLiteral("tracking"), tracking * 1000.0 / size},
        {QStringLiteral("allCaps"), layer.text_style == 1},
        {QStringLiteral("color"), rgb(color)},
        {QStringLiteral("alpha"), alpha_of(color)},
        {QStringLiteral("justify"), justify},
        {QStringLiteral("x"), anchor_x},
        {QStringLiteral("baseline"), block_top + metrics.ascent()},
        {QStringLiteral("leading"), layer.text_leading != 0.0f || line_count > 1 ? line_height : 0.0},
        {QStringLiteral("boxed"), boxed},
        {QStringLiteral("boxLeft"), -layer.origin_x * width},
        {QStringLiteral("boxTop"), block_top},
        {QStringLiteral("boxWidth"), width},
        {QStringLiteral("boxHeight"), std::max(height - (block_top - top_edge), block + line_height)},
        {QStringLiteral("fitWidth"), !hug && !boxed && layer.text_overflow_mode == 2 ? width : 0.0},
        {QStringLiteral("expose"), layer.expose_text}};

    if (const LayerEffect *bg = find_enabled_effect(layer, LayerEffectType::BackgroundColor)) {
        const uint32_t bg_color = channel_color(bg->color_a, bg->color_r, bg->color_g, bg->color_b, t);
        const double pl = bg->effect_padding_left, pr = bg->effect_padding_right;
        const double pt = bg->effect_padding_top, pb = bg->effect_padding_bottom;
        text.insert(QStringLiteral("background"), QJsonObject{
            {QStringLiteral("color"), rgb(bg_color)},
            {QStringLiteral("opacity"), alpha_of(bg_color) * bg->effect_opacity},
            {QStringLiteral("followText"), hug},
            {QStringLiteral("padLeft"), pl},
            {QStringLiteral("padRight"), pr},
            {QStringLiteral("left"), -layer.origin_x * width - pl},
            {QStringLiteral("top"), top_edge - pt},
            {QStringLiteral("width"), width + pl + pr},
            {QStringLiteral("height"), height + pt + pb},
            {QStringLiteral("radius"), bg->effect_corner_radius_tl}});
        if (bg->effect_fill_type != 0)
            warnings << QStringLiteral("%1: the gradient text background is exported as a solid colour.")
                            .arg(QString::fromStdString(layer.name));
    }
    return text;
}

QJsonObject describe_shape(const Title &title, const Layer &layer,
                           QStringList &warnings)
{
    const double t = rest_time(title, layer);
    double w = layer.rect_width, h = layer.rect_height;
    if (layer.type == LayerType::ColorSolid) {
        w = title.width;
        h = title.height;
    } else if (layer.size.is_animated()) {
        const Vec2Value v = layer.size.evaluate(t);
        w = v.x;
        h = v.y;
        warnings << QStringLiteral("%1: animated size is exported at its resting size (animate Scale instead).")
                        .arg(QString::fromStdString(layer.name));
    }
    const double ox = layer.type == LayerType::ColorSolid ? 0.5 : layer.origin_x;
    const double oy = layer.type == LayerType::ColorSolid ? 0.5 : layer.origin_y;
    const QRectF box(-ox * w, -oy * h, w, h);

    QJsonObject shape;
    const bool rectangle = layer.type == LayerType::ColorSolid ||
        layer.type == LayerType::SolidRect ||
        layer.shape_type == ShapeType::Rectangle ||
        layer.shape_type == ShapeType::RoundedRectangle;
    const bool uniform = layer.corner_radius_tl == layer.corner_radius_tr &&
        layer.corner_radius_tl == layer.corner_radius_br &&
        layer.corner_radius_tl == layer.corner_radius_bl &&
        layer.corner_bevel_roundness >= 99.9f;
    if (rectangle && (uniform || layer.type == LayerType::ColorSolid)) {
        shape = {{QStringLiteral("kind"), QStringLiteral("rect")},
                 {QStringLiteral("size"), QJsonArray{w, h}},
                 {QStringLiteral("center"), QJsonArray{box.center().x(), box.center().y()}},
                 {QStringLiteral("radius"), layer.type == LayerType::ColorSolid ? 0.0 : double(layer.corner_radius_tl)}};
    } else if (!rectangle && layer.shape_type == ShapeType::Ellipse) {
        shape = {{QStringLiteral("kind"), QStringLiteral("ellipse")},
                 {QStringLiteral("size"), QJsonArray{w, h}},
                 {QStringLiteral("center"), QJsonArray{box.center().x(), box.center().y()}}};
    } else {
        Layer geometry = layer;
        if (geometry.type == LayerType::SolidRect)
            geometry.shape_type = ShapeType::RoundedRectangle;
        const bool closed = geometry.shape_type == ShapeType::Path
            ? geometry.path_closed : geometry.shape_type != ShapeType::Line;
        std::vector<BezierPathPoint> points = geometry.shape_type == ShapeType::Path
            ? geometry.path_points
            : fxm::painter_path_to_bezier_points(fxm::layer_shape_path(geometry, box), box, closed);
        QJsonArray contours;
        QJsonArray vertices, in, out;
        auto flush = [&]() {
            if (!vertices.isEmpty())
                contours.append(QJsonObject{{QStringLiteral("v"), vertices},
                                            {QStringLiteral("i"), in},
                                            {QStringLiteral("o"), out},
                                            {QStringLiteral("closed"), closed}});
            vertices = {};
            in = {};
            out = {};
        };
        for (const BezierPathPoint &point : points) {
            if (point.starts_subpath)
                flush();
            const QPointF p = fxm::path_point_to_local(point, box);
            const QPointF i = point.has_in ? fxm::path_in_handle_to_local(point, box) - p : QPointF();
            const QPointF o = point.has_out ? fxm::path_out_handle_to_local(point, box) - p : QPointF();
            vertices.append(QJsonArray{p.x(), p.y()});
            in.append(QJsonArray{i.x(), i.y()});
            out.append(QJsonArray{o.x(), o.y()});
        }
        flush();
        shape = {{QStringLiteral("kind"), QStringLiteral("path")},
                 {QStringLiteral("contours"), contours}};
    }

    const uint32_t color = channel_color(layer.fill_color_a, layer.fill_color_r,
                                         layer.fill_color_g, layer.fill_color_b, t);
    const bool line = !rectangle && layer.shape_type == ShapeType::Line;
    if (!line) {
        shape.insert(QStringLiteral("fill"), rgb(color));
        shape.insert(QStringLiteral("fillAlpha"), alpha_of(color));
    }
    if (colors_animated(layer.fill_color_r, layer.fill_color_g, layer.fill_color_b))
        warnings << QStringLiteral("%1: animated fill colour is exported as a fixed colour.")
                        .arg(QString::fromStdString(layer.name));
    if (layer.fill_type == 1) {
        const double radians = layer.gradient_angle * 3.14159265358979323846 / 180.0;
        const QPointF c(box.left() + layer.gradient_center_x * w,
                        box.top() + layer.gradient_center_y * h);
        const double half = 0.5 * layer.gradient_scale *
            (std::abs(std::cos(radians)) * w + std::abs(std::sin(radians)) * h);
        const QPointF delta(std::cos(radians) * half, std::sin(radians) * half);
        const bool radial = layer.gradient_type == 1;
        const QPointF start = radial ? c : c - delta;
        shape.insert(QStringLiteral("gradient"), QJsonObject{
            {QStringLiteral("radial"), radial},
            {QStringLiteral("start"), QJsonArray{start.x(), start.y()}},
            {QStringLiteral("end"), QJsonArray{(c + delta).x(), (c + delta).y()}},
            {QStringLiteral("startColor"), rgb(layer.gradient_start_color)},
            {QStringLiteral("endColor"), rgb(layer.gradient_end_color)}});
        if (!layer.gradient_stops.empty() || layer.gradient_type == 2)
            warnings << QStringLiteral("%1: the gradient is simplified to two colours.")
                            .arg(QString::fromStdString(layer.name));
    }
    return shape;
}

QString blend_name(EffectBlendMode mode)
{
    switch (mode) {
    case EffectBlendMode::Multiply: return QStringLiteral("MULTIPLY");
    case EffectBlendMode::Additive: return QStringLiteral("ADD");
    case EffectBlendMode::Screen: return QStringLiteral("SCREEN");
    case EffectBlendMode::Overlay: return QStringLiteral("OVERLAY");
    case EffectBlendMode::Color: return QStringLiteral("COLOR");
    default: return QString();
    }
}

QString matte_name(MaskMode mode)
{
    switch (mode) {
    case MaskMode::Alpha:
    case MaskMode::Clipping: return QStringLiteral("ALPHA");
    case MaskMode::InvertedAlpha:
    case MaskMode::InvertedClipping: return QStringLiteral("ALPHA_INVERTED");
    case MaskMode::Luma: return QStringLiteral("LUMA");
    case MaskMode::InvertedLuma: return QStringLiteral("LUMA_INVERTED");
    default: return QString();
    }
}

QString escape_non_ascii(const QByteArray &json)
{
    const QString text = QString::fromUtf8(json);
    QString result;
    result.reserve(text.size());
    for (const QChar c : text) {
        if (c.unicode() < 128)
            result.append(c);
        else
            result.append(QStringLiteral("\\u%1").arg(static_cast<uint>(c.unicode()), 4, 16, QLatin1Char('0')));
    }
    return result;
}

} // namespace

Timing default_timing(const Title &title)
{
    const double duration = std::max(0.0, title.duration);
    Timing timing;
    if (title.playback_mode == 1) {
        timing.intro = std::clamp(title.loop_start, 0.0, duration);
        timing.outro = std::clamp(duration - title.loop_end, 0.0, duration - timing.intro);
        return timing;
    }
    const double split = title.playback_mode == 2
        ? std::clamp(title.pause_time, 0.0, duration) : 0.5 * duration;
    double intro_end = 0.0;
    double outro_start = duration;
    auto include = [&](double time) {
        if (time <= split + kEpsilon) intro_end = std::max(intro_end, time);
        else outro_start = std::min(outro_start, time);
    };
    for (const auto &layer : title.layers) {
        if (!layer)
            continue;
        if (layer->in_time > kEpsilon) include(layer->in_time);
        if (layer->out_time < duration - kEpsilon) include(layer->out_time);
        for (const LayerTransition &t : layer->transitions) {
            if (!t.enabled)
                continue;
            if (t.edge == LayerTransitionEdge::In)
                intro_end = std::max(intro_end, layer->in_time + t.duration);
            else
                outro_start = std::min(outro_start, layer->out_time - t.duration);
        }
        const double in = layer->in_time;
        for (const VectorKeyframe &k : layer->position.keyframes) include(in + k.time);
        for (const VectorKeyframe &k : layer->scale.keyframes) include(in + k.time);
        for (const Keyframe &k : layer->rotation.keyframes) include(in + k.time);
        for (const Keyframe &k : layer->opacity.keyframes) include(in + k.time);
    }
    timing.intro = std::clamp(intro_end, 0.0, duration);
    timing.outro = std::clamp(duration - outro_start, 0.0, duration - timing.intro);
    return timing;
}

QString safe_template_name(const QString &name)
{
    QString safe = name.trimmed();
    safe.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1F]")),
                 QStringLiteral("_"));
    while (safe.endsWith(QLatin1Char('.')))
        safe.chop(1);
    return safe.isEmpty() ? QStringLiteral("Flux Motion Template") : safe.left(100);
}

QJsonObject describe_title(const Title &title, const Options &options,
                           QStringList &warnings)
{
    const double fps = title.frame_rate > 0.0 ? title.frame_rate : 30.0;
    const double duration = std::max(1.0 / fps, title.duration);

    std::map<std::string, const Layer *> by_id;
    std::set<std::string> matte_sources, transform_parents;
    for (const auto &layer : title.layers) {
        if (!layer) continue;
        by_id[layer->id] = layer.get();
        if (!layer->mask_source_id.empty() && layer->mask_mode != MaskMode::None)
            matte_sources.insert(layer->mask_source_id);
        transform_parents.insert(layer->transform_parent_id.empty()
            ? layer->parent_id : layer->transform_parent_id);
    }

    QSet<QString> names;
    QJsonArray layers;
    for (const auto &pointer : title.layers) {
        if (!pointer)
            continue;
        const Layer &layer = *pointer;
        const QString original = QString::fromStdString(layer.name);

        QString kind;
        switch (layer.type) {
        case LayerType::Text:
        case LayerType::Clock: kind = QStringLiteral("text"); break;
        case LayerType::SolidRect:
        case LayerType::Shape:
        case LayerType::ColorSolid: kind = QStringLiteral("shape"); break;
        case LayerType::Image: kind = QStringLiteral("image"); break;
        case LayerType::Video: kind = QStringLiteral("video"); break;
        case LayerType::Audio: kind = QStringLiteral("audio"); break;
        case LayerType::Group:
        case LayerType::Asset:
        case LayerType::Empty: kind = QStringLiteral("null"); break;
        default:
            warnings << QStringLiteral("%1: this layer type has no After Effects equivalent and was skipped.")
                            .arg(original);
            continue;
        }
        /* Hidden layers matter only while they serve as a matte or parent. */
        if (!layer.visible && !matte_sources.count(layer.id) &&
            !transform_parents.count(layer.id))
            continue;

        QString name = original.isEmpty() ? QStringLiteral("Layer") : original;
        name.replace(QLatin1Char('"'), QLatin1Char('\''));
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        const QString stem = name;
        for (int i = 2; names.contains(name.toLower()); ++i)
            name = QStringLiteral("%1 %2").arg(stem).arg(i);
        names.insert(name.toLower());

        const double start = std::clamp(layer.in_time, 0.0, duration);
        const double end = std::clamp(layer.out_time, start, duration);
        const double length = std::max(0.0, layer.out_time - layer.in_time);
        const AnimatedProperty x = component(layer.position, 0, fps, 0.0, length);
        const AnimatedProperty y = component(layer.position, 1, fps, 0.0, length);
        const AnimatedProperty sx = component(layer.scale, 0, fps, 0.0, length);
        const AnimatedProperty sy = component(layer.scale, 1, fps, 0.0, length);

        QJsonObject transform{
            {QStringLiteral("x"), combined_track(x, layer, Channel::X, true, 1.0, fps)},
            {QStringLiteral("y"), combined_track(y, layer, Channel::Y, true, 1.0, fps)},
            {QStringLiteral("scaleX"), combined_track(sx, layer, Channel::Scale, false, 100.0, fps)},
            {QStringLiteral("scaleY"), combined_track(sy, layer, Channel::Scale, false, 100.0, fps)},
            {QStringLiteral("rotation"), layer.rotation.is_animated()
                 ? keyed_track(convert_keys(in_title_time(layer.rotation, layer)))
                 : static_track(layer.rotation.static_value)},
            {QStringLiteral("opacity"), combined_track(layer.opacity, layer, Channel::Opacity, false, 100.0, fps)}};

        QJsonObject item{
            {QStringLiteral("id"), QString::fromStdString(layer.id)},
            {QStringLiteral("name"), name},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("in"), start},
            {QStringLiteral("out"), end},
            {QStringLiteral("visible"), layer.visible},
            {QStringLiteral("transform"), transform}};

        const std::string parent = layer.transform_parent_id.empty()
            ? layer.parent_id : layer.transform_parent_id;
        if (by_id.count(parent))
            item.insert(QStringLiteral("parent"), QString::fromStdString(parent));
        /* Group opacity and visibility timing apply to the members. */
        const auto group = by_id.find(layer.parent_id);
        if (group != by_id.end() && layer_type_is_container(group->second->type))
            item.insert(QStringLiteral("opacityParent"), QString::fromStdString(layer.parent_id));
        item.insert(QStringLiteral("isParent"), transform_parents.count(layer.id) > 0);

        const QString blend = blend_name(layer.blend_mode);
        if (!blend.isEmpty())
            item.insert(QStringLiteral("blend"), blend);
        const QString matte = matte_name(layer.mask_mode);
        if (!matte.isEmpty() && by_id.count(layer.mask_source_id)) {
            item.insert(QStringLiteral("matte"), matte);
            item.insert(QStringLiteral("matteSource"), QString::fromStdString(layer.mask_source_id));
            item.insert(QStringLiteral("matteSourceVisible"),
                        mask_mode_is_clipping(layer.mask_mode) ||
                        layer.matte_visibility_mode == MatteVisibilityMode::VisibleAndMatte);
        }

        AnimatedProperty blur;
        if (transition_property(layer, Channel::Blur, blur))
            item.insert(QStringLiteral("blur"), keyed_track(convert_keys(blur)));
        QJsonArray wipes;
        for (const LayerTransition &t : layer.transitions) {
            if (!t.enabled)
                continue;
            AnimatedProperty reveal;
            if (transition_property(layer, Channel::Wipe, reveal, &t)) {
                using D = LayerTransitionDirection;
                const QString side = t.direction == D::Right ? QStringLiteral("right")
                    : t.direction == D::Up ? QStringLiteral("bottom")
                    : t.direction == D::Down ? QStringLiteral("top")
                    : QStringLiteral("left");
                for (Keyframe &k : reveal.keyframes)
                    k.value *= 100.0;
                wipes.append(QJsonObject{{QStringLiteral("from"), side},
                                         {QStringLiteral("softness"), t.softness},
                                         {QStringLiteral("reveal"), keyed_track(convert_keys(reveal))}});
            }
            if (layer_transition_type_is_text(t.type) ||
                t.type == LayerTransitionType::Blocks ||
                t.type == LayerTransitionType::ImageWipe ||
                t.type == LayerTransitionType::Clock ||
                t.type == LayerTransitionType::Iris ||
                t.type == LayerTransitionType::GradientWipe)
                warnings << QStringLiteral("%1: the \"%2\" transition is exported as a fade.")
                                .arg(original, QString::fromStdString(t.display_name));
        }
        if (!wipes.isEmpty())
            item.insert(QStringLiteral("wipes"), wipes);

        if (const LayerEffect *shadow = find_enabled_effect(layer, LayerEffectType::DropShadow)) {
            const double t = rest_time(title, layer);
            const uint32_t color = channel_color(shadow->color_a, shadow->color_r,
                                                 shadow->color_g, shadow->color_b, t);
            item.insert(QStringLiteral("shadow"), QJsonObject{
                {QStringLiteral("color"), rgb(color)},
                {QStringLiteral("opacity"), alpha_of(color) * shadow->effect_opacity},
                {QStringLiteral("angle"), shadow->effect_angle},
                {QStringLiteral("distance"), shadow->effect_distance},
                {QStringLiteral("softness"), shadow->effect_size}});
        }
        if (const LayerEffect *outline = find_enabled_effect(layer, LayerEffectType::Outline)) {
            if (outline->effect_size > 0.0f && outline->effect_fill_type != 0) {
                const double t = rest_time(title, layer);
                item.insert(QStringLiteral("stroke"), QJsonObject{
                    {QStringLiteral("color"), rgb(channel_color(outline->color_a, outline->color_r,
                                                                outline->color_g, outline->color_b, t))},
                    {QStringLiteral("width"), outline->effect_size}});
            }
        }
        for (const LayerEffect &effect : layer.effects) {
            if (effect.enabled && effect.type != LayerEffectType::DropShadow &&
                effect.type != LayerEffectType::Outline &&
                !(effect.type == LayerEffectType::BackgroundColor && kind == QStringLiteral("text"))) {
                warnings << QStringLiteral("%1: one or more layer effects are not exported.").arg(original);
                break;
            }
        }
        if (layer.dimension_mode != LayerDimensionMode::TwoD)
            warnings << QStringLiteral("%1: 3D transforms are exported as 2D.").arg(original);
        if (layer.use_as_scene_mask)
            warnings << QStringLiteral("%1: OBS scene masks do not exist in Premiere.").arg(original);

        if (kind == QStringLiteral("text")) {
            item.insert(QStringLiteral("text"), describe_text(title, layer, warnings));
        } else if (kind == QStringLiteral("shape")) {
            item.insert(QStringLiteral("shape"), describe_shape(title, layer, warnings));
        } else if (kind != QStringLiteral("null")) {
            const QString source = QString::fromStdString(
                layer.type == LayerType::Image ? layer.image_path
                : layer.type == LayerType::Video ? layer.video_source : layer.audio_source);
            if (source.isEmpty() || !QFileInfo::exists(source)) {
                warnings << QStringLiteral("%1: the media file is missing and was skipped.").arg(original);
                continue;
            }
            const double media_in = layer.type == LayerType::Video ? layer.video_in_point
                : (layer.type == LayerType::Audio ? layer.audio_in_point : 0.0);
            item.insert(QStringLiteral("media"), QJsonObject{
                {QStringLiteral("path"), QDir::fromNativeSeparators(QFileInfo(source).absoluteFilePath())},
                {QStringLiteral("inPoint"), media_in},
                {QStringLiteral("width"), layer.rect_width},
                {QStringLiteral("height"), layer.rect_height},
                {QStringLiteral("originX"), layer.origin_x},
                {QStringLiteral("originY"), layer.origin_y},
                {QStringLiteral("fit"), layer.image_box_mode == ImageBoxMode::StretchToFill
                     ? QStringLiteral("stretch") : QStringLiteral("contain")}});
            if (layer.image_box_mode != ImageBoxMode::StretchToFill &&
                layer.image_box_mode != ImageBoxMode::FitImageToBox)
                warnings << QStringLiteral("%1: the image box mode is exported as Fit.").arg(original);
        }
        layers.append(item);
    }
    if (!title.external_data_sources.empty())
        warnings << QStringLiteral("Live external data is exported with the authored values.");
    warnings.removeDuplicates();

    const double intro = std::clamp(options.timing.intro, 0.0, duration);
    return QJsonObject{
        {QStringLiteral("name"), safe_template_name(options.template_name)},
        {QStringLiteral("width"), title.width},
        {QStringLiteral("height"), title.height},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("duration"), duration},
        {QStringLiteral("intro"), intro},
        {QStringLiteral("outro"), std::clamp(options.timing.outro, 0.0, duration - intro)},
        {QStringLiteral("posterTime"), std::clamp(title.playback_mode == 0 ? 0.5 * duration
            : (title.playback_mode == 1 ? title.loop_start : title.pause_time), 0.0, duration)},
        {QStringLiteral("layers"), layers}};
}

bool write_script(const Title &title, const Options &options,
                  const QString &builder_path, Script &result, QString *error)
{
    auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    QFile builder(builder_path);
    if (builder_path.isEmpty() || !builder.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("The After Effects builder script (data/mogrt/mogrt-builder.jsx) is missing."));
    if (!QDir().mkpath(options.work_folder) || !QDir().mkpath(options.output_folder))
        return fail(QStringLiteral("Could not create the export folders."));

    const QString name = safe_template_name(options.template_name);
    const QDir work(options.work_folder);
    result.script_path = work.filePath(name + QStringLiteral(".jsx"));
    result.project_path = work.filePath(name + QStringLiteral(".aep"));
    result.result_path = work.filePath(name + QStringLiteral(".result.txt"));
    result.mogrt_path = QDir(options.output_folder).filePath(name + QStringLiteral(".mogrt"));
    result.warnings.clear();

    QJsonObject scene = describe_title(title, options, result.warnings);
    scene.insert(QStringLiteral("outputFolder"), QDir::fromNativeSeparators(QDir(options.output_folder).absolutePath()));
    scene.insert(QStringLiteral("mogrtPath"), QDir::fromNativeSeparators(QFileInfo(result.mogrt_path).absoluteFilePath()));
    scene.insert(QStringLiteral("projectPath"), QDir::fromNativeSeparators(QFileInfo(result.project_path).absoluteFilePath()));
    scene.insert(QStringLiteral("resultPath"), QDir::fromNativeSeparators(QFileInfo(result.result_path).absoluteFilePath()));

    const QString source = QStringLiteral("var FXM_SCENE = ") +
        escape_non_ascii(QJsonDocument(scene).toJson(QJsonDocument::Indented)) +
        QStringLiteral(";\n") + QString::fromUtf8(builder.readAll());
    QSaveFile file(result.script_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(source.toUtf8()) < 0 || !file.commit())
        return fail(QStringLiteral("Could not write %1.").arg(QDir::toNativeSeparators(result.script_path)));
    QFile::remove(result.result_path);
    return true;
}

} // namespace fxm::mogrt
