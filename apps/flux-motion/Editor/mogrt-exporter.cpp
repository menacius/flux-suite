#include "external-data-library.h"
#include "mogrt-exporter.h"

#include "layer-transition.h"
#include "path-geometry.h"
#include "style-preset-runtime.h"
#include "title-rich-text.h"
#include "title-text-layout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <vector>
#include "fxm-static-regex.h"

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
    const bool text_slide = t.type == T::TextSlide || t.type == T::TextBlurSlide;
    const bool slide = t.type == T::Slide || t.type == T::BlurSlide || text_slide;
    switch (channel) {
    case Channel::Opacity:
        value = 0.0;
        return !wipe && (!text_slide || t.text_slide_fade);
    case Channel::Scale:
        value = t.scale_from;
        return t.type == T::Scale || t.type == T::ZoomBlur || t.type == T::TextScale;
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
        return t.type == T::OpacityBlur || t.type == T::BlurSlide || t.type == T::ZoomBlur ||
               t.type == T::TextBlur || t.type == T::TextBlurSlide;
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

/* Animated colour channels, sampled per frame into linear keys. */
QJsonArray color_keys(const Layer &layer, const AnimatedProperty &r,
                      const AnimatedProperty &g, const AnimatedProperty &b, double fps)
{
    const double length = std::max(0.0, layer.out_time - layer.in_time);
    const int frames = std::max(1, static_cast<int>(std::ceil(length * fps)));
    auto at = [&](int frame) {
        const double time = std::min(length, frame / fps);
        return rgb(channel_color(r, r, g, b, time));
    };
    QJsonArray keys;
    for (int i = 0; i <= frames; ++i) {
        const QJsonArray value = at(i);
        /* Only the first and last frame of an unchanged run are needed. */
        if (i > 0 && i < frames && value == at(i - 1) && value == at(i + 1))
            continue;
        keys.append(QJsonObject{{QStringLiteral("t"), layer.in_time + std::min(length, i / fps)},
                                {QStringLiteral("v"), value}});
    }
    return keys;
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

/* The rich-text document of a layer at one time, built like the renderer
 * builds it. */
RichTextDocument text_document(const Layer &layer, double t, const std::string &content)
{
    RichTextDocument canonical = rich_text_document_canonical_copy(layer);
    if (canonical.plain_text != content) {
        const RichTextCharFormat insertion = rich_text_effective_typing_format(canonical);
        rich_text_document_replace_text_canonical(
            canonical, content, insertion,
            canonical.has_typing_format ? canonical.typing_format_mask : 0);
    }
    RichTextEvaluatedDefaults defaults;
    defaults.font_size = std::max(1, static_cast<int>(std::lround(layer.font_size_prop.evaluate(t))));
    defaults.tracking = static_cast<float>(layer.char_tracking_prop.evaluate(t));
    defaults.scale_x = static_cast<float>(layer.char_scale_x_prop.evaluate(t));
    defaults.scale_y = static_cast<float>(layer.char_scale_y_prop.evaluate(t));
    defaults.baseline_shift = static_cast<float>(layer.baseline_shift_prop.evaluate(t));
    defaults.solid_fill_color = channel_color(layer.text_color_a, layer.text_color_r,
                                              layer.text_color_g, layer.text_color_b, t);
    defaults.align_h = canonical.default_paragraph_format.align_h;
    defaults.align_v = canonical.default_paragraph_format.align_v;
    defaults.indent_left = static_cast<float>(layer.paragraph_indent_left_prop.evaluate(t));
    defaults.indent_right = static_cast<float>(layer.paragraph_indent_right_prop.evaluate(t));
    defaults.indent_first_line = static_cast<float>(layer.paragraph_indent_first_line_prop.evaluate(t));
    defaults.line_spacing = canonical.default_paragraph_format.line_spacing;
    defaults.space_before = static_cast<float>(layer.paragraph_space_before_prop.evaluate(t));
    defaults.space_after = static_cast<float>(layer.paragraph_space_after_prop.evaluate(t));
    defaults.hyphenate = canonical.default_paragraph_format.hyphenate;
    return rich_text_document_with_auto_styles_canonical(
        rich_text_document_with_evaluated_defaults_canonical(std::move(canonical), defaults),
        fxm::style_presets::resolve_text_preset);
}

ImmutableTextLayout lay_out(const RichTextDocument &document, const Layer &layer,
                            double width, double height, int overflow_mode)
{
    TextLayoutRequest request;
    request.document = document;
    request.max_width = static_cast<float>(std::max(0.0, width));
    request.max_height = static_cast<float>(std::max(0.0, height));
    request.minimum_horizontal_fit = std::clamp(layer.text_fit_min_scale, 0.05f, 1.0f);
    request.overflow_mode = overflow_mode;
    return cached_text_layout(request);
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

    const int overflow = layer.text_overflow_mode;
    QString shown = content;
    if (overflow == 2) {
        shown.replace(QLatin1Char('\r'), QLatin1Char(' '));
        shown.replace(QLatin1Char('\n'), QLatin1Char(' '));
    }
    const RichTextDocument document = text_document(layer, t, shown.toUtf8().toStdString());

    const bool hug = layer.text_box_width_to_text;
    const bool hug_height = layer.text_box_height_to_text;
    double width = layer.size.is_animated() ? layer.size.evaluate(t).x : double(layer.rect_width);
    double height = layer.size.is_animated() ? layer.size.evaluate(t).y : double(layer.rect_height);
    if (hug) {
        const ImmutableTextLayout natural = lay_out(document, layer, 0.0, 0.0, 1);
        if (natural && natural->valid)
            width = std::min(std::ceil(std::max(1.0f, natural->natural_width)),
                             std::max(1.0f, layer.max_text_box_width));
    }
    if (hug_height) {
        const ImmutableTextLayout natural = lay_out(document, layer, width, 0.0, overflow);
        if (natural && natural->valid)
            height = std::min(std::ceil(std::max(1.0f, natural->natural_height)),
                              std::max(1.0f, layer.max_text_box_height));
    }
    const ImmutableTextLayout layout =
        lay_out(document, layer, std::max(1.0, width), std::max(1.0, height), overflow);
    const double left_edge = -layer.origin_x * width;
    const double top_edge = -layer.origin_y * height;

    const RichTextParagraphFormat paragraph = rich_text_paragraph_format_at(document, 0);
    const int align = paragraph.align_h;
    int justify = (align == 1 || align == 4) ? 1 : ((align == 2 || align == 5) ? 2 : 0);

    int line_count = 1;
    double anchor_x = left_edge + width * 0.5 * justify;
    double baseline = top_edge + 0.5 * height + 0.35 * size;
    double leading = 1.2 * size;
    QStringList laid_out;
    if (layout && layout->valid && !layout->lines.empty()) {
        const auto &lines = layout->lines;
        line_count = static_cast<int>(lines.size());
        /* A box hugging one line has no room to align in: it grows away from
         * its anchor, and edited text has to do the same. */
        if (hug && line_count == 1)
            justify = layer.origin_x < 0.25f ? 0 : (layer.origin_x > 0.75f ? 2 : 1);
        auto baseline_of = [&](const TextLayoutLine &line) {
            return double(line.glyph_count > 0 ? layout->glyphs[line.glyph_begin].y : line.baseline);
        };
        const TextLayoutLine &first = lines.front();
        baseline = top_edge + baseline_of(first);
        leading = line_count > 1
            ? (baseline_of(lines.back()) - baseline_of(first)) / (line_count - 1)
            : first.height + paragraph.line_spacing;
        /* The aligned point of what is actually drawn: the glyphs of each
         * line that starts a paragraph, which share any first-line indent. */
        double anchors = 0.0;
        int anchored = 0;
        for (const TextLayoutLine &line : lines) {
            const bool starts = line.byte_start == 0 || layout->text[line.byte_start - 1] == '\n';
            double from = 0.0, to = 0.0;
            bool inked = false;
            for (uint32_t i = line.glyph_begin; i < line.glyph_begin + line.glyph_count; ++i) {
                const TextLayoutGlyph &glyph = layout->glyphs[i];
                if (glyph.ink_width <= 0.0f)
                    continue;
                const double end = double(glyph.x) + glyph.advance_x;
                from = inked ? std::min(from, double(glyph.x)) : double(glyph.x);
                to = inked ? std::max(to, end) : end;
                inked = true;
            }
            if (starts && inked) {
                anchors += from + (to - from) * 0.5 * justify;
                ++anchored;
            }
            QString part = QString::fromUtf8(layout->text.data() + line.byte_start,
                                             static_cast<qsizetype>(line.byte_length));
            while (!part.isEmpty() && part.back().isSpace())
                part.chop(1);
            laid_out << part;
        }
        anchor_x = left_edge + (anchored ? anchors / anchored
            : first.x + first.width * 0.5 * justify);
    } else {
        warnings << QStringLiteral("%1: the text could not be measured; check its position.")
                        .arg(QString::fromStdString(layer.name));
    }
    const bool boxed = !hug && overflow == 0 && line_count > shown.count(QLatin1Char('\n')) + 1;
    /* How much of a line added in Premiere moves the block upwards. */
    const double rise = hug_height ? std::clamp(double(layer.origin_y), 0.0, 1.0)
        : (layer.align_v == 2 ? 1.0 : (layer.align_v == 1 ? 0.5 : 0.0));

    const uint32_t color = channel_color(layer.text_color_a, layer.text_color_r,
                                         layer.text_color_g, layer.text_color_b, t);
    if (layer.rich_text.ranges.size() > 1)
        warnings << QStringLiteral("%1: mixed text styles are exported with the layer's base style.")
                        .arg(QString::fromStdString(layer.name));
    if (layer.type == LayerType::Clock)
        warnings << QStringLiteral("%1: the clock is exported as ordinary, non-running text.")
                        .arg(QString::fromStdString(layer.name));
    const auto &animators = layer.text_animators.animators;
    if (std::any_of(animators.begin(), animators.end(), [](const TextAnimator &animator) {
            return animator.enabled && !animator.transition_managed;
        }))
        warnings << QStringLiteral("%1: text animators are not exported.")
                        .arg(QString::fromStdString(layer.name));

    QJsonObject text{
        {QStringLiteral("content"), shown},
        {QStringLiteral("wrapped"), laid_out.join(QLatin1Char('\n'))},
        {QStringLiteral("lines"), line_count},
        {QStringLiteral("rise"), rise},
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
        {QStringLiteral("justifyAll"), boxed && align >= 3},
        {QStringLiteral("x"), anchor_x},
        {QStringLiteral("baseline"), baseline},
        {QStringLiteral("leading"), leading},
        {QStringLiteral("boxed"), boxed},
        {QStringLiteral("boxWidth"), width},
        {QStringLiteral("boxHeight"), height + 2.0 * leading},
        {QStringLiteral("fitWidth"), !hug && !boxed && overflow == 2 ? width : 0.0},
        {QStringLiteral("expose"), layer.expose_text}};

    if (colors_animated(layer.text_color_r, layer.text_color_g, layer.text_color_b)) {
        if (find_enabled_effect(layer, LayerEffectType::Outline))
            warnings << QStringLiteral("%1: animated colour of outlined text is exported as a fixed colour.")
                            .arg(QString::fromStdString(layer.name));
        else
            text.insert(QStringLiteral("colorKeys"),
                        color_keys(layer, layer.text_color_r, layer.text_color_g,
                                   layer.text_color_b, title.frame_rate > 0.0 ? title.frame_rate : 30.0));
    }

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
            {QStringLiteral("left"), left_edge - pl},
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
    const double fps = title.frame_rate > 0.0 ? title.frame_rate : 30.0;
    if (layer.type != LayerType::ColorSolid && layer.size.is_animated()) {
        const QString kind = shape.value(QStringLiteral("kind")).toString();
        if (kind == QStringLiteral("path")) {
            warnings << QStringLiteral("%1: the animated size of this shape is exported at its resting size.")
                            .arg(QString::fromStdString(layer.name));
        } else {
            const double length = std::max(0.0, layer.out_time - layer.in_time);
            auto track = [&](int axis) {
                return keyed_track(convert_keys(
                    in_title_time(component(layer.size, axis, fps, 0.0, length), layer)));
            };
            shape.insert(QStringLiteral("sizeX"), track(0));
            shape.insert(QStringLiteral("sizeY"), track(1));
            /* The centre follows the size around the layer origin. */
            shape.insert(QStringLiteral("centerFactor"), QJsonArray{0.5 - ox, 0.5 - oy});
        }
    }
    if (!line && layer.fill_type != 1 &&
        colors_animated(layer.fill_color_r, layer.fill_color_g, layer.fill_color_b))
        shape.insert(QStringLiteral("fillKeys"),
                     color_keys(layer, layer.fill_color_r, layer.fill_color_g,
                                layer.fill_color_b, fps));
    if (layer.fill_type == 1) {
        const double radians = layer.gradient_angle * 3.14159265358979323846 / 180.0;
        const QPointF c(box.left() + layer.gradient_center_x * w,
                        box.top() + layer.gradient_center_y * h);
        /* The renderer lays a gradient along the longer side of the box. */
        const double half = 0.5 * layer.gradient_scale * std::max(w, h);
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
        for (const VectorKeyframe &k : layer->size.keyframes) include(in + k.time);
    }
    timing.intro = std::clamp(intro_end, 0.0, duration);
    timing.outro = std::clamp(duration - outro_start, 0.0, duration - timing.intro);
    return timing;
}

/* After Effects misreads the size of some SVG files (millimetres over a
 * differing viewBox) and crops them, so vector images are handed over as PNG.
 * Returns an empty string when the file cannot be rendered. */
static QString rasterize_svg(const QString &source, double box_width,
                             double box_height, const QString &folder)
{
    QSvgRenderer renderer(source);
    QSizeF natural = renderer.viewBoxF().size();
    if (natural.isEmpty())
        natural = renderer.defaultSize();
    if (!renderer.isValid() || natural.isEmpty() || folder.isEmpty() || !QDir().mkpath(folder))
        return QString();
    /* Oversampled so that scale animations stay sharp. */
    const double longest = std::clamp(4.0 * std::max(box_width, box_height), 512.0, 4096.0);
    const QSize size = natural.scaled(longest, longest, Qt::KeepAspectRatio)
                           .toSize().expandedTo(QSize(1, 1));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    painter.end();
    const QString target = QDir(folder).absoluteFilePath(
        QStringLiteral("%1-%2.png").arg(QFileInfo(source).completeBaseName())
            .arg(static_cast<qulonglong>(qHash(source)), 0, 16));
    return image.save(target, "PNG") ? target : QString();
}

QString safe_template_name(const QString &name)
{
    QString safe = name.trimmed();
    safe = fxm_safe_file_name(safe);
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
            if (layer_transition_type_is_text(t.type) &&
                t.type != LayerTransitionType::TextWipe &&
                t.unit != LayerTransitionUnit::Sentence)
                warnings << QStringLiteral("%1: the \"%2\" transition animates the whole text at once.")
                                .arg(original, QString::fromStdString(t.display_name));
            if (t.type == LayerTransitionType::TextWipe ||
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
        /* The Motion Blur effect becomes the layer's motion blur switch. */
        if (const LayerEffect *motion = find_enabled_effect(layer, LayerEffectType::MotionBlur)) {
            if (motion->effect_opacity > 0.0f && motion->effect_size > 0.0f)
                item.insert(QStringLiteral("motionBlur"), QJsonObject{
                    {QStringLiteral("angle"), std::clamp(double(motion->effect_size), 0.0, 720.0)},
                    {QStringLiteral("centered"), motion->effect_centered},
                    {QStringLiteral("samples"), std::clamp(motion->effect_samples, 2, 64)}});
        }
        const std::pair<bool, const char *> unsupported[] = {
            {layer.font_size_prop.is_animated(), "font size"},
            {layer.char_tracking_prop.is_animated(), "tracking"},
            {layer.origin_prop.is_animated(), "anchor point"},
            {layer.stroke_width_prop.is_animated(), "stroke width"}};
        for (const auto &property : unsupported)
            if (property.first)
                warnings << QStringLiteral("%1: the animated %2 is exported at its resting value.")
                                .arg(original, QString::fromLatin1(property.second));
        for (const LayerEffect &effect : layer.effects) {
            if (effect.enabled && effect.type != LayerEffectType::DropShadow &&
                effect.type != LayerEffectType::MotionBlur &&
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
            QString source = QString::fromStdString(
                layer.type == LayerType::Image ? layer.image_path
                : layer.type == LayerType::Video ? layer.video_source : layer.audio_source);
            if (source.isEmpty() || !QFileInfo::exists(source)) {
                warnings << QStringLiteral("%1: the media file is missing and was skipped.").arg(original);
                continue;
            }
            if (source.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive) ||
                source.endsWith(QStringLiteral(".svgz"), Qt::CaseInsensitive)) {
                const QString png = rasterize_svg(source, layer.rect_width, layer.rect_height,
                                                  options.work_folder);
                if (png.isEmpty())
                    warnings << QStringLiteral("%1: the SVG could not be converted and may look different.")
                                    .arg(original);
                else
                    source = png;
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
    if (fxm::data_library::title_uses_data_sources(title))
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
    /* After Effects takes the script path unquoted: keep spaces out of it. */
    QString script_name = name;
    script_name.replace(FXM_STATIC_REGEX(QStringLiteral("\\s")), QStringLiteral("_"));
    result.script_path = work.filePath(script_name + QStringLiteral(".jsx"));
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
