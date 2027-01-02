#include "new-title.h"

#include "../model/project.h"

#include <QColor>
#include <QDateTime>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace flux::vision {

namespace {

const QString kBlankName = QStringLiteral("FluxBlankTitle");

QJsonObject still(double x, double y)
{
    return {{"keyframes", QJsonArray()}, {"static_value", QJsonObject{{"x", x}, {"y", y}, {"z", 0.0}}}};
}

QJsonObject still(double value) { return {{"keyframes", QJsonArray()}, {"static_value", value}}; }

/* A number is written twice: as it is, and as what can have keyframes. */
void number(QJsonObject &layer, const QString &name, double value)
{
    layer[name] = value;
    layer[name + QStringLiteral("_prop")] = still(value);
}

void color(QJsonObject &layer, const QString &name, const QColor &value)
{
    layer[name] = double(value.rgba());
    layer[name + QStringLiteral("_a")] = still(value.alpha());
    layer[name + QStringLiteral("_r")] = still(value.red());
    layer[name + QStringLiteral("_g")] = still(value.green());
    layer[name + QStringLiteral("_b")] = still(value.blue());
}

/* `make` is given the title and its text layer. */
template <typename Make>
QByteArray made(const QByteArray &blank, const QString &name, int width, int height, double fps, const Make &make)
{
    QJsonObject root = QJsonDocument::fromJson(blank).object(), title = root.value("title").toObject();
    QJsonArray layers = title.value("layers").toArray();
    if (layers.isEmpty())
        return {};
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    for (auto it = root.begin(); it != root.end(); ++it)
        if (it.value() == QJsonValue(kBlankName))
            it.value() = name;
    root["creation_date"] = now;
    title["id"] = new_uuid();
    title["name"] = name;
    title["creation_date"] = now;
    title["width"] = width;
    title["height"] = height;
    title["frame_rate"] = fps;
    QJsonObject layer = layers.first().toObject();
    layer["id"] = new_uuid();
    layer["text_content"] = name;
    layer["position"] = still(width / 2.0, height / 2.0);
    /* Made again from the layer's own values when it is opened. */
    layer.remove("rich_text");
    make(title, layer);
    layers[0] = layer;
    title["layers"] = layers;
    root["title"] = title;
    return QJsonDocument(root).toJson();
}

} // namespace

QByteArray new_title(const QByteArray &blank, const QString &name, int width, int height, double fps)
{
    return made(blank, name, width, height, fps, [](QJsonObject &, QJsonObject &) {});
}

QByteArray text_title(const QByteArray &blank, const QString &name, const QString &text, const TextLook &look,
                      int width, int height, double fps)
{
    return made(blank, name, width, height, fps, [&](QJsonObject &title, QJsonObject &layer) {
        const auto word = [&](const char *key) {
            return look.value(QLatin1String(key), text_default(QLatin1String(key), false));
        };
        const auto value = [&](const char *key) { return word(key).toDouble(); };
        const auto on = [&](const char *key) { return word(key) == QLatin1String("1"); };
        const TextPlace place = text_place(text, look, width, height);
        const double size = place.size, scale = std::min(width, height) / 1080.0;

        /* Comes, waits there for the clip's end, and goes: what moves it in
         * and out can be added in Flux Motion. */
        title["duration"] = 5.0;
        title["playback_mode"] = 2;
        title["pause_time"] = title["loop_start"] = title["loop_end"] = 2.5;

        layer["text_content"] = text;
        layer["font_family"] = word("font");
        const QString style = on("bold") ? on("italic") ? QStringLiteral("Bold Italic") : QStringLiteral("Bold")
                              : on("italic") ? QStringLiteral("Italic") : QStringLiteral("Regular");
        layer["font_style"] = QFontDatabase::styles(word("font")).contains(style) ? style : QString();
        layer["font_bold"] = on("bold");
        layer["font_italic"] = on("italic");
        layer["font_size"] = std::max(1, int(std::lround(size)));
        layer["font_size_prop"] = still(std::max(1, int(std::lround(size))));
        number(layer, "char_tracking", value("tracking") / 100 * size);
        layer["text_leading"] = place.step - place.line;
        layer["align_h"] = word("align") == QLatin1String("left") ? 0 : word("align") == QLatin1String("right") ? 2 : 1;
        layer["align_v"] = 1;
        color(layer, "text_color", QColor(word("color")));

        /* A box of the words' own size, that grows with them. One that has to
         * wrap would become as wide as it may, away from where they were. */
        const double wide = std::ceil(place.words.width()) + 2, tall = std::ceil(place.words.height());
        layer["rect_width"] = wide;
        layer["rect_height"] = tall;
        layer["size"] = still(wide, tall);
        layer["position"] = still(place.words.center().x(), place.words.center().y());
        layer["text_box_width_to_text"] = !place.wrapped;
        layer["text_box_height_to_text"] = true;
        layer["max_text_box_width"] = width * 0.9;
        layer["max_text_box_height"] = double(height);
        layer["max_text_box_width_overridden"] = layer["max_text_box_height_overridden"] = true;

        if (const double stroke = value("stroke") * scale; stroke > 0) {
            layer["outline_enabled"] = true;
            layer["stroke_fill_type"] = 1;
            layer["outline_alignment"] = 0; /* outside */
            layer["outline_join_style"] = 1;
            number(layer, "stroke_width", stroke);
            color(layer, "stroke_color", QColor(word("stroke_color")));
        }
        /* Named here, and filled in from the layer's values below. */
        QJsonArray effects;
        if (on("box")) {
            const double opacity = std::clamp(value("box_opacity") / 100, 0.0, 1.0);
            effects.append(QJsonObject{{"type", 0}, {"enabled", true}});
            layer["background_enabled"] = true;
            layer["background_enabled_prop"] = still(1);
            number(layer, "background_opacity", opacity);
            color(layer, "background_color", QColor(word("box_color")));
            for (const char *side : {"left", "right", "top", "bottom"})
                number(layer, QStringLiteral("background_padding_") + QLatin1String(side),
                       size * (side[0] == 'l' || side[0] == 'r' ? 0.35 : 0.14));
            for (const char *corner : {"tl", "tr", "br", "bl"})
                number(layer, QStringLiteral("background_corner_radius_") + QLatin1String(corner), size * 0.12);
        }
        if (const double shadow = std::clamp(value("shadow") / 100, 0.0, 1.0); shadow > 0) {
            effects.append(QJsonObject{{"type", 2}, {"enabled", true}});
            layer["shadow_enabled"] = true;
            layer["shadow_enabled_prop"] = still(1);
            number(layer, "shadow_opacity", shadow);
            number(layer, "shadow_distance", size * 0.04 * std::sqrt(2.0));
            number(layer, "shadow_angle", 135);
            number(layer, "shadow_blur", size * 0.05);
            color(layer, "shadow_color", QColor(Qt::black));
        }
        layer["effects"] = effects;
    });
}

} // namespace flux::vision
