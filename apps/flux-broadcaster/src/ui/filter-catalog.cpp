#include "filter-catalog.h"

#include "vst3-catalog.h"

#include "../engine/media/audio-filters.h"
#include "../engine/media/nvidia-afx.h"
#include "../engine/nvidia-vfx.h"
#include "../engine/plugins/plugin-manager.h"

using namespace flux::broadcaster::engine;

namespace {

QVariantMap param(const QString &key, const QString &label, const QString &type, double min, double max, double step,
                  double value, const QString &unit = {})
{
    return QVariantMap{{QStringLiteral("key"), key},   {QStringLiteral("label"), label},
                       {QStringLiteral("type"), type}, {QStringLiteral("min"), min},
                       {QStringLiteral("max"), max},   {QStringLiteral("step"), step},
                       {QStringLiteral("value"), value}, {QStringLiteral("unit"), unit}};
}

/* A range: two numbers kept under two keys (from, to) and shown as one slider
 * with two handles. `value` and `valueHigh` are the defaults. */
QVariantMap rangeParam(const QString &key, const QString &keyHigh, const QString &label, double min, double max,
                       double step, double value, double valueHigh)
{
    QVariantMap map = param(key, label, QStringLiteral("range"), min, max, step, value);
    map.insert(QStringLiteral("keyHigh"), keyHigh);
    map.insert(QStringLiteral("valueHigh"), valueHigh);
    return map;
}

/* A choice: the value is the index of the option. */
QVariantMap choiceParam(const QString &key, const QString &label, const QStringList &options, int value)
{
    QVariantMap map = param(key, label, QStringLiteral("choice"), 0, options.size() - 1, 1, value);
    map.insert(QStringLiteral("options"), options);
    return map;
}

/* A parameter shown only while the choice `key` has one of `values`. */
QVariantMap when(QVariantMap map, const QString &key, const QVariantList &values)
{
    map.insert(QStringLiteral("whenKey"), key);
    map.insert(QStringLiteral("whenValues"), values);
    return map;
}

/* The kinds under one heading of the add menu. */
QVariantList grouped(const QString &group, const QVariantList &kinds)
{
    QVariantList list;
    for (const QVariant &kind : kinds) {
        QVariantMap map = kind.toMap();
        map.insert(QStringLiteral("group"), group);
        list.append(map);
    }
    return list;
}

QVariantMap filter_kind(const QString &id, const QString &label, const QVariantList &params)
{
    return QVariantMap{{QStringLiteral("kind"), id}, {QStringLiteral("label"), label}, {QStringLiteral("params"), params}};
}

} // namespace

QVariantMap filter_param(const QString &key, const QString &label, const QString &type, double min, double max,
                         double step, double value, const QString &unit)
{
    return param(key, label, type, min, max, step, value, unit);
}

/* Audio filters from plugins, after the built-in ones. */
static QVariantList pluginAudioFilterKinds()
{
    QVariantList list;
    for (const PluginAudioFilterKind &kind : PluginManager::instance().audioFilterKinds()) {
        QVariantList params;
        for (const PluginParam &p : kind.params)
            params.append(param(QString::fromStdString(p.key), QString::fromStdString(p.label), QStringLiteral("number"),
                                p.min, p.max, p.step, p.defaultValue, QString::fromStdString(p.unit)));
        list.append(filter_kind(QString::fromStdString(kind.id),
                                QStringLiteral("%1 (%2)").arg(QString::fromStdString(kind.label), QString::fromStdString(kind.plugin)),
                                params));
    }
    return list;
}

/* The VST3 effects installed, in a group of their own. */
static QVariantList vst3FilterKinds(const QString &group, const QString &sidechain)
{
    QVariantList list;
    for (const Vst3Entry &entry : vst3Catalog()) {
        QVariantMap kind = filter_kind(
            QStringLiteral("vst3:") + entry.id,
            entry.vendor.isEmpty() ? entry.name : QStringLiteral("%1 (%2)").arg(entry.name, entry.vendor),
            {param(QStringLiteral("editor"), QString(), QStringLiteral("vsteditor"), 0, 0, 1, 0),
             param(QStringLiteral("sidechain"), sidechain, QStringLiteral("sidechain"), 0, 0, 1, 0)});
        kind.insert(QStringLiteral("group"), group);
        kind.insert(QStringLiteral("plugin"), true);
        kind.insert(QStringLiteral("text"), QVariantMap{{QStringLiteral("path"), entry.path}});
        list.append(kind);
    }
    return list;
}

/* Video filters from plugins, after the built-in ones. */
static QVariantList pluginVideoFilterKinds()
{
    QVariantList list;
    for (const PluginVideoFilterKind &kind : PluginManager::instance().videoFilterKinds()) {
        QVariantList params;
        for (const PluginFilterParam &p : kind.params) {
            const char *type = p.type == FLUX_PARAM_TOGGLE   ? "toggle"
                               : p.type == FLUX_PARAM_CHOICE ? "choice"
                               : p.type == FLUX_PARAM_HEADING ? "heading"
                                                              : "number";
            QVariantMap map = param(QString::fromStdString(p.key), QString::fromStdString(p.label),
                                    QLatin1String(type), p.min, p.max, p.step, p.defaultValue,
                                    QString::fromStdString(p.unit));
            if (p.type == FLUX_PARAM_CHOICE) {
                QStringList options;
                for (const std::string &option : p.options)
                    options.append(QString::fromStdString(option));
                map.insert(QStringLiteral("options"), options);
            }
            params.append(map);
        }
        QVariantMap map = filter_kind(QString::fromStdString(kind.id), QString::fromStdString(kind.label), params);
        map.insert(QStringLiteral("plugin"), true);
        map.insert(QStringLiteral("pickable"), (kind.flags & FLUX_VIDEO_FILTER_PICKABLE) != 0);
        map.insert(QStringLiteral("private"), (kind.flags & FLUX_VIDEO_FILTER_PRIVATE) != 0);
        list.append(map);
    }
    return list;
}

QVariantList FilterCatalog::blurParams()
{
    const QString number = QStringLiteral("number"), px = QStringLiteral("px"), percent = QStringLiteral("%");
    const QString type = QStringLiteral("type"), mask = QStringLiteral("mask");
    return {
        choiceParam(type, tr("Type"), {tr("Area"), tr("Directional"), tr("Zoom"), tr("Rotation")}, 0),
        when(choiceParam(QStringLiteral("algorithm"), tr("Quality"),
                         {tr("Gaussian"), tr("Box"), tr("Dual Kawase (fastest)")}, 0), type, {0}),
        when(param(QStringLiteral("radius"), tr("Radius"), number, 0, 250, 0.5, 12, px), type, {0, 1, 2}),
        when(param(QStringLiteral("angle"), tr("Angle"), number, -180, 180, 1, 0, QStringLiteral("°")), type, {1}),
        when(param(QStringLiteral("rotation"), tr("Rotation"), number, 0, 90, 0.5, 10, QStringLiteral("°")), type, {3}),
        when(param(QStringLiteral("center_x"), tr("Centre X"), number, 0, 100, 1, 50, percent), type, {2, 3}),
        when(param(QStringLiteral("center_y"), tr("Centre Y"), number, 0, 100, 1, 50, percent), type, {2, 3}),
        param(QStringLiteral("mix"), tr("Amount"), number, 0, 1, 0.01, 1),
        choiceParam(mask, tr("Mask"), {tr("Whole picture"), tr("Rectangle"), tr("Ellipse")}, 0),
        when(param(QStringLiteral("mask_x"), tr("Left"), number, -100, 100, 0.5, 25, percent), mask, {1, 2}),
        when(param(QStringLiteral("mask_y"), tr("Top"), number, -100, 100, 0.5, 25, percent), mask, {1, 2}),
        when(param(QStringLiteral("mask_width"), tr("Width"), number, 0, 200, 0.5, 50, percent), mask, {1, 2}),
        when(param(QStringLiteral("mask_height"), tr("Height"), number, 0, 200, 0.5, 50, percent), mask, {1, 2}),
        when(param(QStringLiteral("mask_feather"), tr("Feather"), number, 0, 500, 1, 20, px), mask, {1, 2}),
        when(param(QStringLiteral("mask_invert"), tr("Invert mask"), QStringLiteral("toggle"), 0, 1, 1, 0), mask, {1, 2}),
    };
}

QVariantList FilterCatalog::sdfEffectParams()
{
    const QString number = QStringLiteral("number"), color = QStringLiteral("color"),
                  toggle = QStringLiteral("toggle"), px = QStringLiteral("px");
    const QString shadow = QStringLiteral("shadow"), glow = QStringLiteral("glow"), inner = QStringLiteral("inner"),
                  outline = QStringLiteral("outline");
    return {
        param(QStringLiteral("padding"), tr("Shrink to make room"), number, 0, 45, 0.5, 0, QStringLiteral("%")),
        param(shadow, tr("Drop shadow"), toggle, 0, 1, 1, 1),
        when(param(QStringLiteral("shadow_color"), tr("Color"), color, 0, 0xffffff, 1, 0x000000), shadow, {1}),
        when(param(QStringLiteral("shadow_opacity"), tr("Opacity"), number, 0, 1, 0.01, 0.6), shadow, {1}),
        when(param(QStringLiteral("shadow_distance"), tr("Distance"), number, 0, 500, 1, 16, px), shadow, {1}),
        when(param(QStringLiteral("shadow_angle"), tr("Angle"), number, -180, 180, 1, 45, QStringLiteral("°")), shadow, {1}),
        when(param(QStringLiteral("shadow_spread"), tr("Spread"), number, 0, 100, 1, 0, px), shadow, {1}),
        when(param(QStringLiteral("shadow_softness"), tr("Softness"), number, 0, 200, 1, 16, px), shadow, {1}),
        param(outline, tr("Outline"), toggle, 0, 1, 1, 0),
        when(param(QStringLiteral("outline_color"), tr("Color"), color, 0, 0xffffff, 1, 0xffffff), outline, {1}),
        when(param(QStringLiteral("outline_opacity"), tr("Opacity"), number, 0, 1, 0.01, 1), outline, {1}),
        when(param(QStringLiteral("outline_width"), tr("Width"), number, 0, 100, 0.5, 4, px), outline, {1}),
        when(choiceParam(QStringLiteral("outline_position"), tr("Position"), {tr("Outside"), tr("Centre"), tr("Inside")}, 0),
             outline, {1}),
        param(glow, tr("Outer glow"), toggle, 0, 1, 1, 0),
        when(param(QStringLiteral("glow_color"), tr("Color"), color, 0, 0xffffff, 1, 0x40a0ff), glow, {1}),
        when(param(QStringLiteral("glow_opacity"), tr("Opacity"), number, 0, 1, 0.01, 0.8), glow, {1}),
        when(param(QStringLiteral("glow_size"), tr("Size"), number, 0, 300, 1, 30, px), glow, {1}),
        param(inner, tr("Inner glow"), toggle, 0, 1, 1, 0),
        when(param(QStringLiteral("inner_color"), tr("Color"), color, 0, 0xffffff, 1, 0xffffff), inner, {1}),
        when(param(QStringLiteral("inner_opacity"), tr("Opacity"), number, 0, 1, 0.01, 0.6), inner, {1}),
        when(param(QStringLiteral("inner_size"), tr("Size"), number, 0, 300, 1, 20, px), inner, {1}),
    };
}

QVariantList FilterCatalog::shapeMaskParams()
{
    const QString number = QStringLiteral("number"), px = QStringLiteral("px"), percent = QStringLiteral("%");
    const QString shape = QStringLiteral("shape");
    return {
        choiceParam(shape, tr("Shape"), {tr("Rounded rectangle"), tr("Ellipse"), tr("Circle")}, 0),
        when(param(QStringLiteral("corner"), tr("Corner radius"), number, 0, 1000, 1, 40, px), shape, {0}),
        param(QStringLiteral("feather"), tr("Feather"), number, 0, 500, 1, 0, px),
        param(QStringLiteral("x"), tr("Left"), number, -100, 100, 0.5, 0, percent),
        param(QStringLiteral("y"), tr("Top"), number, -100, 100, 0.5, 0, percent),
        param(QStringLiteral("width"), tr("Width"), number, 0, 200, 0.5, 100, percent),
        param(QStringLiteral("height"), tr("Height"), number, 0, 200, 0.5, 100, percent),
        param(QStringLiteral("invert"), tr("Invert mask"), QStringLiteral("toggle"), 0, 1, 1, 0),
    };
}

QVariantList FilterCatalog::colorGradeParams()
{
    const QString number = QStringLiteral("number"), color = QStringLiteral("color");
    return {
        param(QStringLiteral("exposure"), tr("Exposure"), number, -4, 4, 0.01, 0, QStringLiteral("EV")),
        param(QStringLiteral("temperature"), tr("Temperature"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("tint"), tr("Tint"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("contrast"), tr("Contrast"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("shadows"), tr("Shadows"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("highlights"), tr("Highlights"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("saturation"), tr("Saturation"), number, 0, 2, 0.01, 1),
        param(QStringLiteral("vibrance"), tr("Vibrance"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("lift_color"), tr("Lift colour"), color, 0, 0xffffff, 1, 0x808080),
        param(QStringLiteral("lift"), tr("Lift"), number, -0.5, 0.5, 0.01, 0),
        param(QStringLiteral("gamma_color"), tr("Gamma colour"), color, 0, 0xffffff, 1, 0x808080),
        param(QStringLiteral("gamma"), tr("Gamma"), number, -1, 1, 0.01, 0),
        param(QStringLiteral("gain_color"), tr("Gain colour"), color, 0, 0xffffff, 1, 0x808080),
        param(QStringLiteral("gain"), tr("Gain"), number, 0, 2, 0.01, 1),
        param(QStringLiteral("amount"), tr("Amount"), number, 0, 1, 0.01, 1),
    };
}

QVariantList FilterCatalog::transformParams()
{
    const QString number = QStringLiteral("number"), degrees = QStringLiteral("°"), percent = QStringLiteral("%");
    return {
        param(QStringLiteral("rotation_x"), tr("Rotation X"), number, -180, 180, 1, 0, degrees),
        param(QStringLiteral("rotation_y"), tr("Rotation Y"), number, -180, 180, 1, 0, degrees),
        param(QStringLiteral("rotation_z"), tr("Rotation Z"), number, -180, 180, 1, 0, degrees),
        param(QStringLiteral("position_x"), tr("Position X"), number, -200, 200, 0.5, 0, percent),
        param(QStringLiteral("position_y"), tr("Position Y"), number, -200, 200, 0.5, 0, percent),
        param(QStringLiteral("scale"), tr("Scale"), number, 1, 500, 1, 100, percent),
        param(QStringLiteral("shear_x"), tr("Shear X"), number, -100, 100, 1, 0, percent),
        param(QStringLiteral("shear_y"), tr("Shear Y"), number, -100, 100, 1, 0, percent),
        param(QStringLiteral("fov"), tr("Perspective"), number, 0, 120, 1, 45, degrees),
    };
}

QVariantList FilterCatalog::sharpenParams()
{
    const QString number = QStringLiteral("number"), method = QStringLiteral("method");
    return {
        choiceParam(method, tr("Method"), {tr("Unsharp mask"), tr("Adaptive (no halos)")}, 0),
        param(QStringLiteral("amount"), tr("Sharpness"), number, 0, 1, 0.01, 0.25),
        param(QStringLiteral("radius"), tr("Radius"), number, 0.5, 10, 0.1, 1, QStringLiteral("px")),
        when(param(QStringLiteral("threshold"), tr("Threshold"), number, 0, 0.2, 0.005, 0), method, {0}),
    };
}

QVariantList FilterCatalog::styleParams(const QString &kind)
{
    const QString number = QStringLiteral("number"), color = QStringLiteral("color"),
                  toggle = QStringLiteral("toggle"), px = QStringLiteral("px"), degrees = QStringLiteral("°");
    const QString type = QStringLiteral("type"), effect = QStringLiteral("effect");
    const auto slider = [&number](const char *key, const QString &label, double min, double max, double step,
                                  double value, const QString &unit = {}) {
        return param(QString::fromLatin1(key), label, number, min, max, step, value, unit);
    };
    const auto swatch = [&color](const char *key, const QString &label, int value) {
        return param(QString::fromLatin1(key), label, color, 0, 0xffffff, 1, value);
    };
    if (kind == QLatin1String("emboss"))
        return {slider("angle", tr("Angle"), -180, 180, 1, 135, degrees),
                slider("distance", tr("Distance"), 0.5, 20, 0.5, 2, px),
                slider("depth", tr("Depth"), 0, 8, 0.1, 1.5),
                param(QStringLiteral("keep_color"), tr("Keep colour"), toggle, 0, 1, 1, 0),
                slider("amount", tr("Amount"), 0, 1, 0.01, 1)};
    if (kind == QLatin1String("edges"))
        return {slider("thickness", tr("Thickness"), 0.5, 8, 0.1, 1, px),
                slider("strength", tr("Strength"), 0, 10, 0.1, 2),
                slider("threshold", tr("Threshold"), 0, 1, 0.01, 0.08),
                swatch("color", tr("Color"), 0xffffff),
                choiceParam(QStringLiteral("background"), tr("Background"),
                            {tr("Black"), tr("Picture"), tr("Transparent")}, 0)};
    if (kind == QLatin1String("pixelate"))
        return {slider("size", tr("Size"), 1, 200, 1, 16, px),
                choiceParam(QStringLiteral("shape"), tr("Shape"), {tr("Squares"), tr("Hexagons")}, 0)};
    if (kind == QLatin1String("posterize"))
        return {slider("levels", tr("Levels"), 2, 32, 1, 5), slider("amount", tr("Amount"), 0, 1, 0.01, 1)};
    if (kind == QLatin1String("cartoon"))
        return {slider("levels", tr("Levels"), 2, 24, 1, 6), slider("ink", tr("Ink lines"), 0, 1, 0.01, 0.9),
                slider("thickness", tr("Thickness"), 0.5, 5, 0.1, 1.2, px)};
    if (kind == QLatin1String("oil_paint"))
        return {slider("radius", tr("Brush size"), 1, 16, 0.5, 5, px)};
    if (kind == QLatin1String("color_effect"))
        return {choiceParam(effect, tr("Effect"),
                            {tr("Black and white"), tr("Sepia"), tr("Negative"), tr("Two colours")}, 0),
                when(swatch("dark_color", tr("Dark colour"), 0x1a1040), effect, {3}),
                when(swatch("light_color", tr("Light colour"), 0xffd080), effect, {3}),
                slider("amount", tr("Amount"), 0, 1, 0.01, 1)};
    if (kind == QLatin1String("vignette"))
        return {slider("amount", tr("Amount"), 0, 1, 0.01, 0.7), slider("size", tr("Size"), 0, 1.5, 0.01, 0.65),
                slider("softness", tr("Softness"), 0, 1.5, 0.01, 0.5),
                slider("roundness", tr("Roundness"), 0, 1, 0.01, 0), swatch("color", tr("Color"), 0x000000)};
    if (kind == QLatin1String("chromatic"))
        return {choiceParam(type, tr("Type"), {tr("From the centre"), tr("Directional")}, 0),
                slider("amount", tr("Amount"), 0, 100, 0.5, 6, px),
                when(slider("angle", tr("Angle"), -180, 180, 1, 0, degrees), type, {1})};
    if (kind == QLatin1String("film_grain"))
        return {slider("amount", tr("Amount"), 0, 1, 0.01, 0.25), slider("size", tr("Size"), 1, 8, 0.5, 1, px),
                param(QStringLiteral("colored"), tr("Colour noise"), toggle, 0, 1, 1, 0)};
    if (kind == QLatin1String("old_screen"))
        return {slider("lines", tr("Scan lines"), 0, 1, 0.01, 0.4), slider("spacing", tr("Line spacing"), 2, 20, 1, 4, px),
                slider("curve", tr("Screen curve"), 0, 1, 0.01, 0.3), slider("roll", tr("Rolling band"), 0, 1, 0.01, 0.3)};
    if (kind == QLatin1String("glitch"))
        return {slider("amount", tr("Amount"), 0, 1, 0.01, 0.4), slider("block", tr("Band height"), 2, 200, 1, 24, px),
                slider("speed", tr("Speed"), 0.1, 5, 0.1, 1)};
    if (kind == QLatin1String("wave"))
        return {choiceParam(type, tr("Type"), {tr("Horizontal"), tr("Vertical"), tr("Ripples")}, 0),
                slider("amplitude", tr("Strength"), 0, 200, 1, 10, px),
                slider("length", tr("Wavelength"), 10, 2000, 1, 200, px), slider("speed", tr("Speed"), -5, 5, 0.1, 0.5)};
    if (kind == QLatin1String("mirror"))
        return {choiceParam(type, tr("Type"),
                            {tr("Left to right"), tr("Right to left"), tr("Top to bottom"), tr("Bottom to top"),
                             tr("Four ways"), tr("Kaleidoscope")}, 0),
                when(slider("segments", tr("Segments"), 2, 32, 1, 6), type, {5}),
                when(slider("angle", tr("Angle"), -180, 180, 1, 0, degrees), type, {5})};
    if (kind == QLatin1String("bloom"))
        return {slider("threshold", tr("Threshold"), 0, 1, 0.01, 0.7), slider("intensity", tr("Strength"), 0, 4, 0.05, 0.8),
                slider("radius", tr("Radius"), 2, 250, 1, 40, px), swatch("tint", tr("Tint"), 0xffffff)};
    if (kind == QLatin1String("denoise"))
        return {slider("radius", tr("Radius"), 1, 6, 1, 3, px), slider("strength", tr("Strength"), 0, 1, 0.01, 0.3)};
    return {};
}

QVariantList FilterCatalog::dynamicMaskParams(const QStringList &maskNames, const QVariantList &maskIds)
{
    const QString number = QStringLiteral("number");
    /* The value is the source's id, not the option's place. */
    const QStringList names = QStringList{tr("None")} + maskNames;
    const QVariantList ids = QVariantList{0} + maskIds;
    QVariantMap source = choiceParam(QStringLiteral("source"), tr("Mask source"), names, 0);
    source.insert(QStringLiteral("optionValues"), ids);
    return {
        source,
        choiceParam(QStringLiteral("channel"), tr("Channel"),
                    {tr("Transparency"), tr("Brightness"), tr("Red"), tr("Green"), tr("Blue")}, 0),
        param(QStringLiteral("low"), tr("Black point"), number, 0, 1, 0.01, 0),
        param(QStringLiteral("high"), tr("White point"), number, 0, 1, 0.01, 1),
        param(QStringLiteral("invert"), tr("Invert mask"), QStringLiteral("toggle"), 0, 1, 1, 0),
    };
}

QVariantList FilterCatalog::customShaderParams()
{
    const QString number = QStringLiteral("number");
    QVariantMap file = param(QStringLiteral("file"), tr("Shader file (.hlsl)"), QStringLiteral("file"), 0, 0, 0, 0);
    file.insert(QStringLiteral("dialogTitle"), tr("Choose a shader"));
    file.insert(QStringLiteral("nameFilter"), tr("HLSL shaders (*.hlsl)"));
    file.insert(QStringLiteral("shader"), true);
    return {
        file,
        param(QStringLiteral("p1"), tr("Value %1").arg(1), number, 0, 1, 0.01, 0.5),
        param(QStringLiteral("p2"), tr("Value %1").arg(2), number, 0, 1, 0.01, 0.5),
        param(QStringLiteral("p3"), tr("Value %1").arg(3), number, 0, 1, 0.01, 0.5),
        param(QStringLiteral("p4"), tr("Value %1").arg(4), number, 0, 1, 0.01, 0.5),
    };
}

/* Only where NVIDIA's runtime is installed. */
QVariantList FilterCatalog::nvidiaFilterKinds()
{
    if (!flux::broadcaster::media::nvidia_audio_effects_available())
        return {};
    return {filter_kind(QStringLiteral("noise_suppress_nvidia"), tr("Noise and echo removal (NVIDIA)"),
                        {choiceParam(QStringLiteral("mode"), tr("Removes"), {tr("Noise"), tr("Room echo"), tr("Both")}, 0),
                         param(QStringLiteral("intensity"), tr("Amount"), QStringLiteral("number"), 0, 1, 0.01, 1)})};
}

QVariantList FilterCatalog::nvidiaVideoFilterKinds()
{
    if (!flux::broadcaster::engine::nvidia_video_effects_available())
        return {};
    const QString number = QStringLiteral("number"), effect = QStringLiteral("effect"),
                  mode = QStringLiteral("mode");
    return grouped(tr("NVIDIA"), {
        filter_kind(QStringLiteral("nvidia_background"), tr("Background removal (NVIDIA)"),
                    {choiceParam(effect, tr("Background"), {tr("Remove"), tr("Blur")}, 0),
                     choiceParam(mode, tr("Quality"), {tr("Best"), tr("Fast")}, 0),
                     when(param(QStringLiteral("strength"), tr("Blur amount"), number, 0, 1, 0.05, 0.5), effect, {1})}),
        filter_kind(QStringLiteral("nvidia_cleanup"), tr("Artifact reduction (NVIDIA)"),
                    {choiceParam(mode, tr("Strength"), {tr("Gentle"), tr("Strong")}, 0)}),
        filter_kind(QStringLiteral("nvidia_denoise"), tr("Video noise removal (NVIDIA)"),
                    {choiceParam(mode, tr("Strength"), {tr("Gentle"), tr("Strong")}, 0)}),
        filter_kind(QStringLiteral("nvidia_upscale"), tr("Super resolution (NVIDIA)"),
                    {choiceParam(QStringLiteral("factor"), tr("Scale"),
                                 {QStringLiteral("1.33×"), QStringLiteral("1.5×"), QStringLiteral("2×"),
                                  QStringLiteral("3×"), QStringLiteral("4×")}, 1),
                     choiceParam(mode, tr("Picture"), {tr("Compressed"), tr("Clean")}, 0)}),
    });
}

QVariantList FilterCatalog::kinds(const QString &type, const QStringList &maskNames, const QVariantList &maskIds)
{
    const QString number = QStringLiteral("number"), color = QStringLiteral("color"), file = QStringLiteral("file");
    if (type == QLatin1String("audio"))
        return QVariantList{
            filter_kind(QStringLiteral("gain"), tr("Gain"), {param(QStringLiteral("db"), tr("Gain"), number, -30, 30, 0.1, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("noise_gate"), tr("Noise gate"),
                 {param(QStringLiteral("close_db"), tr("Close threshold"), number, -96, 0, 0.5, -32, QStringLiteral("dB")),
                  param(QStringLiteral("open_db"), tr("Open threshold"), number, -96, 0, 0.5, -26, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 1000, 1, 25, QStringLiteral("ms")),
                  param(QStringLiteral("hold_ms"), tr("Hold"), number, 0, 5000, 10, 200, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 5000, 10, 150, QStringLiteral("ms")),
                  param(QStringLiteral("sidechain"), tr("Sidechain (listen to)"), QStringLiteral("sidechain"), 0, 0, 1, 0)}),
            filter_kind(QStringLiteral("compressor"), tr("Compressor"),
                 {param(QStringLiteral("ratio"), tr("Ratio"), number, 1, 32, 0.5, 10, QStringLiteral(":1")),
                  param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -18, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 500, 1, 6, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 60, QStringLiteral("ms")),
                  param(QStringLiteral("output_db"), tr("Output gain"), number, -32, 32, 0.5, 0, QStringLiteral("dB")),
                  param(QStringLiteral("sidechain"), tr("Sidechain (listen to)"), QStringLiteral("sidechain"), 0, 0, 1, 0)}),
            filter_kind(QStringLiteral("limiter"), tr("Limiter"),
                 {param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -6, QStringLiteral("dB")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 60, QStringLiteral("ms"))}),
            filter_kind(QStringLiteral("expander"), tr("Expander"),
                 {param(QStringLiteral("ratio"), tr("Ratio"), number, 1, 20, 0.5, 2, QStringLiteral(":1")),
                  param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -40, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 100, 1, 10, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 50, QStringLiteral("ms")),
                  param(QStringLiteral("output_db"), tr("Output gain"), number, -32, 32, 0.5, 0, QStringLiteral("dB")),
                  param(QStringLiteral("sidechain"), tr("Sidechain (listen to)"), QStringLiteral("sidechain"), 0, 0, 1, 0)}),
            filter_kind(QStringLiteral("eq3"), tr("3-band equaliser"),
                 {param(QStringLiteral("low_db"), tr("Low"), number, -20, 20, 0.1, 0, QStringLiteral("dB")),
                  param(QStringLiteral("mid_db"), tr("Mid"), number, -20, 20, 0.1, 0, QStringLiteral("dB")),
                  param(QStringLiteral("high_db"), tr("High"), number, -20, 20, 0.1, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("invert"), tr("Invert polarity"), {}),
            filter_kind(QStringLiteral("noise_suppress"), tr("Noise suppression (RNNoise)"),
                 {param(QStringLiteral("mix"), tr("Amount"), number, 0, 1, 0.01, 1)}),
            filter_kind(QStringLiteral("noise_suppress_speex"), tr("Noise suppression (Speex)"),
                 {param(QStringLiteral("suppress_db"), tr("Suppression"), number, -60, 0, 1, -30, QStringLiteral("dB"))}),
        } + nvidiaFilterKinds() + pluginAudioFilterKinds() + vst3FilterKinds(tr("VST3 plugins"), tr("Plugin sidechain"));
    return grouped(tr("Colour"), {
            filter_kind(QStringLiteral("color_correction"), tr("Colour correction"),
                 {param(QStringLiteral("gamma"), tr("Gamma"), number, -3, 3, 0.01, 0),
                  param(QStringLiteral("contrast"), tr("Contrast"), number, -4, 4, 0.01, 0),
                  param(QStringLiteral("brightness"), tr("Brightness"), number, -1, 1, 0.01, 0),
                  param(QStringLiteral("saturation"), tr("Saturation"), number, -1, 5, 0.01, 0),
                  param(QStringLiteral("hue"), tr("Hue shift"), number, -180, 180, 1, 0, QStringLiteral("°")),
                  param(QStringLiteral("opacity"), tr("Opacity"), number, 0, 1, 0.01, 1),
                  param(QStringLiteral("multiply"), tr("Colour multiply"), color, 0, 0xffffff, 1, 0xffffff)}),
            filter_kind(QStringLiteral("color_grade"), tr("Colour grade"), colorGradeParams()),
            filter_kind(QStringLiteral("lut"), tr("Apply LUT"),
                 {param(QStringLiteral("file"), tr("LUT file (.cube)"), file, 0, 0, 0, 0),
                  param(QStringLiteral("amount"), tr("Amount"), number, 0, 1, 0.01, 1)}),
            filter_kind(QStringLiteral("color_effect"), tr("Black and white, sepia and more"), styleParams(QStringLiteral("color_effect"))),
            filter_kind(QStringLiteral("posterize"), tr("Posterize"), styleParams(QStringLiteral("posterize"))),
            filter_kind(QStringLiteral("vignette"), tr("Vignette"), styleParams(QStringLiteral("vignette"))),
        })
        + grouped(tr("Blur and sharpness"), {
            filter_kind(QStringLiteral("blur"), tr("Blur"), blurParams()),
            filter_kind(QStringLiteral("sharpen"), tr("Sharpen"), sharpenParams()),
            filter_kind(QStringLiteral("denoise"), tr("Noise reduction"), styleParams(QStringLiteral("denoise"))),
            filter_kind(QStringLiteral("bloom"), tr("Bloom"), styleParams(QStringLiteral("bloom"))),
        })
        + grouped(tr("Keys and masks"), {
            filter_kind(QStringLiteral("chroma_key"), tr("Chroma key"),
                 {param(QStringLiteral("key_color"), tr("Color"), color, 0, 0xffffff, 1, 0x00ff00),
                  param(QStringLiteral("threshold"), tr("Key threshold"), number, 0, 100, 1, 13),
                  param(QStringLiteral("smoothness"), tr("Smoothness"), number, 0, 100, 1, 0),
                  rangeParam(QStringLiteral("black_clip_low"), QStringLiteral("black_clip_high"), tr("Black clip"), 0, 255, 1, 0, 15),
                  rangeParam(QStringLiteral("white_clip_low"), QStringLiteral("white_clip_high"), tr("White clip"), 0, 255, 1, 200, 255),
                  param(QStringLiteral("spill"), tr("Spill Suppression"), number, 0, 1, 0.01, 0.8),
                  param(QStringLiteral("solidify"), tr("Solidify"), number, 0, 1, 0.01, 0.19),
                  param(QStringLiteral("edge_color"), tr("Edge Coloring"), number, 0, 5, 0.1, 1.7),
                  choiceParam(QStringLiteral("display"), tr("Display"),
                              {tr("Result"), tr("Alpha Channel : White"), tr("Alpha Channel : Black")}, 0)}),
            filter_kind(QStringLiteral("color_key"), tr("Colour key"),
                 {param(QStringLiteral("key_color"), tr("Key colour"), color, 0, 0xffffff, 1, 0x00ff00),
                  param(QStringLiteral("similarity"), tr("Similarity"), number, 0, 1, 0.01, 0.1),
                  param(QStringLiteral("smoothness"), tr("Smoothness"), number, 0, 1, 0.01, 0.05)}),
            filter_kind(QStringLiteral("shape_mask"), tr("Shape mask"), shapeMaskParams()),
            filter_kind(QStringLiteral("dynamic_mask"), tr("Mask from a source"), dynamicMaskParams(maskNames, maskIds)),
        })
        + grouped(tr("Stylise"), {
            filter_kind(QStringLiteral("sdf_effects"), tr("Shadow, glow and outline"), sdfEffectParams()),
            filter_kind(QStringLiteral("emboss"), tr("Emboss"), styleParams(QStringLiteral("emboss"))),
            filter_kind(QStringLiteral("edges"), tr("Edge detect"), styleParams(QStringLiteral("edges"))),
            filter_kind(QStringLiteral("pixelate"), tr("Pixelate"), styleParams(QStringLiteral("pixelate"))),
            filter_kind(QStringLiteral("cartoon"), tr("Cartoon"), styleParams(QStringLiteral("cartoon"))),
            filter_kind(QStringLiteral("oil_paint"), tr("Oil paint"), styleParams(QStringLiteral("oil_paint"))),
            filter_kind(QStringLiteral("film_grain"), tr("Film grain"), styleParams(QStringLiteral("film_grain"))),
            filter_kind(QStringLiteral("old_screen"), tr("Old screen"), styleParams(QStringLiteral("old_screen"))),
            filter_kind(QStringLiteral("glitch"), tr("Glitch"), styleParams(QStringLiteral("glitch"))),
        })
        + grouped(tr("Distort"), {
            filter_kind(QStringLiteral("transform_3d"), tr("3D transform"), transformParams()),
            filter_kind(QStringLiteral("wave"), tr("Waves"), styleParams(QStringLiteral("wave"))),
            filter_kind(QStringLiteral("mirror"), tr("Mirror and kaleidoscope"), styleParams(QStringLiteral("mirror"))),
            filter_kind(QStringLiteral("chromatic"), tr("Chromatic aberration"), styleParams(QStringLiteral("chromatic"))),
        })
        + grouped(tr("Advanced"), {
            filter_kind(QStringLiteral("custom_shader"), tr("Custom shader"), customShaderParams()),
        })
        + nvidiaVideoFilterKinds()
        + grouped(tr("Plugins"), pluginVideoFilterKinds());
}
