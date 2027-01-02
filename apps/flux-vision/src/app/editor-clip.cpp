/* The values of what is chosen: the forms that show them, their keyframes, and
 * the effects. */

#include "editor.h"

#include "catalog.h"

#include "core/render/text-picture.h"

#include "engine/sources/camera-play.h"
#include "engine/video-effects.h"

#include "flux-render/sets.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace flux::vision {

using namespace broadcaster::engine;

namespace {

QVariantMap row(const QString &key, const QString &label, const QString &type, double min = 0, double max = 1,
                double step = 1, double value = 0, const QString &unit = {})
{
    return {{QStringLiteral("key"), key},     {QStringLiteral("label"), label}, {QStringLiteral("type"), type},
            {QStringLiteral("min"), min},     {QStringLiteral("max"), max},     {QStringLiteral("step"), step},
            {QStringLiteral("value"), value}, {QStringLiteral("unit"), unit},
            {QStringLiteral("keyable"), key.startsWith(QLatin1String("p:"))}};
}
QVariantMap number(const QString &key, const QString &label, double min, double max, double step, double value,
                   const QString &unit = {})
{
    return row(key, label, QStringLiteral("number"), min, max, step, value, unit);
}
/* A text setting that is one of a few: options are { id, label }. */
QVariantMap pick(const QString &key, const QString &label, const QVariantList &options, const QString &value = {})
{
    QVariantMap map = row(key, label, QStringLiteral("pick"));
    map[QStringLiteral("options")] = options;
    map[QStringLiteral("text")] = value;
    return map;
}
QVariantMap flag(const QString &key, const QString &label, bool on = false)
{
    QVariantMap map = row(key, label, QStringLiteral("flag"));
    map[QStringLiteral("text")] = on ? QStringLiteral("1") : QStringLiteral("0");
    return map;
}
QVariantMap heading(const QString &label) { return row(QString(), label, QStringLiteral("heading")); }
QVariantMap option(const QString &id, const QString &label)
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("label"), label}};
}
QVariantMap group(const QString &title, const QVariantList &rows, const QString &icon)
{
    return {{QStringLiteral("title"), title}, {QStringLiteral("rows"), rows}, {QStringLiteral("icon"), icon},
            {QStringLiteral("effect"), 0}};
}
QJsonArray array_of(const MediaItem &item, const char *key)
{
    return QJsonDocument::fromJson(item.settings.value(QLatin1String(key)).toUtf8()).array();
}

/* "e:12:amount" */
bool effect_key(const QString &key, qint64 &effect, QString &name)
{
    const qsizetype colon = key.indexOf(QLatin1Char(':'), 2);
    if (colon < 0)
        return false;
    effect = key.mid(2, colon - 2).toLongLong();
    name = key.mid(colon + 1);
    return true;
}

const Param *find(const Clip &clip, const QString &key)
{
    if (key.startsWith(QLatin1String("p:"))) {
        const auto at = clip.params.constFind(key.mid(2));
        return at == clip.params.constEnd() ? nullptr : &*at;
    }
    qint64 id = 0;
    QString name;
    if (!key.startsWith(QLatin1String("e:")) || !effect_key(key, id, name))
        return nullptr;
    for (const Effect &effect : clip.effects)
        if (effect.id == id) {
            const auto at = effect.params.constFind(name);
            return at == effect.params.constEnd() ? nullptr : &*at;
        }
    return nullptr;
}

const char *const kEases[] = {"linear", "hold", "smooth", "start", "end"};

} // namespace

double Editor::clipTime(const Clip &clip) const
{
    const Sequence *s = active();
    const double frame = double(std::clamp(m_position, clip.start, std::max(clip.start, clip.end() - 1)));
    return clip.mediaTime(frame, s->rate);
}

Param *Editor::paramAt(Clip &clip, const QString &key, double fallback) const
{
    if (key.startsWith(QLatin1String("p:"))) {
        const QString name = key.mid(2);
        if (!clip.params.contains(name))
            clip.params.insert(name, Param(fallback));
        return &clip.params[name];
    }
    qint64 id = 0;
    QString name;
    if (key.startsWith(QLatin1String("e:")) && effect_key(key, id, name))
        for (Effect &effect : clip.effects)
            if (effect.id == id) {
                if (!effect.params.contains(name))
                    effect.params.insert(name, Param(fallback));
                return &effect.params[name];
            }
    return nullptr;
}

double Editor::defaultOf(const QString &key) const { return m_defaults.value(key); }

/* ---- the forms ---- */

void Editor::updateForm()
{
    QVariantList form;
    const Track *track = nullptr;
    const Sequence *s = active();
    if (const Transition *x = chosenTransition(&track)) {
        QVariantList rows;
        QVariantList kinds;
        for (const QVariant &entry : catalog::transitions())
            if (const QVariantMap kind = entry.toMap(); kind.value(QStringLiteral("audio")).toBool() == !track->video)
                kinds.append(option(kind.value(QStringLiteral("id")).toString(), kind.value(QStringLiteral("label")).toString()));
        rows.append(pick(QStringLiteral("x:kind"), tr("Transition"), kinds));
        rows.append(number(QStringLiteral("x:length"), tr("Length"), 0.04, 5, 0.04, 1, tr("s")));
        rows.append(number(QStringLiteral("x:curve"), tr("Curve"), -100, 100, 1, 0));
        if ((x->left && x->right) || edit::beside_fade(*track, *x))
            rows.append(pick(QStringLiteral("x:align"), tr("Place"),
                             {option(QStringLiteral("0"), tr("Across the cut")), option(QStringLiteral("1"), tr("After the cut")),
                              option(QStringLiteral("-1"), tr("Before the cut")), option(QStringLiteral("fade"), tr("Fades of each clip"))}));
        form.append(group(tr("Transition"), rows, QStringLiteral("transition")));
        QVariantList params;
        for (const QVariant &entry : catalog::transition_params(x->kind)) {
            QVariantMap param = entry.toMap();
            param[QStringLiteral("key")] = QStringLiteral("x:") + param.value(QStringLiteral("key")).toString();
            params.append(param);
        }
        if (!params.isEmpty())
            form.append(group(tr("Settings"), params, QStringLiteral("settings")));
    } else if (const Clip *clip = shownClip(&track)) {
        const MediaItem *item = std::as_const(m_project).item(clip->media);
        const MediaKind kind = item ? item->kind : MediaKind::File;
        QVariantList trackChoices{option(QString(), tr("Nothing"))};
        for (qsizetype i = s->tracks.size(); i-- > 0;)
            if (const Track &t = s->tracks[i]; t.video && t.id != track->id)
                trackChoices.append(option(QStringLiteral("track:%1").arg(t.id), t.name));

        if (track->video) {
            if (kind == MediaKind::Title && item) {
                QVariantList rows;
                for (const QJsonValue &v : array_of(*item, "fields")) {
                    const QJsonObject field = v.toObject();
                    QVariantMap r = row(QStringLiteral("s:text.") + field.value("id").toString(), field.value("name").toString(),
                                        field.value("kind") == QLatin1String("image") ? QStringLiteral("image") : QStringLiteral("text"));
                    r[QStringLiteral("text")] = field.value("value").toString();
                    rows.append(r);
                }
                if (!rows.isEmpty())
                    form.append(group(tr("Content"), rows, QStringLiteral("source-title")));
                rows.clear();
                QVariantList cameras;
                for (const QJsonValue &v : array_of(*item, "cameras"))
                    cameras.append(option(v[QLatin1String("id")].toString(), v[QLatin1String("name")].toString()));
                if (!cameras.isEmpty()) {
                    rows.append(pick(QStringLiteral("s:camera"), tr("Camera"), cameras,
                                     cameras.first().toMap().value(QStringLiteral("id")).toString()));
                    rows.append(flag(QStringLiteral("s:move"), tr("The camera moves"), true));
                }
                const QJsonArray places = array_of(*item, "places");
                for (const QJsonValue &v : places)
                    rows.append(pick(QStringLiteral("s:place.") + v[QLatin1String("id")].toString(),
                                     v[QLatin1String("name")].toString(), trackChoices));
                if (!rows.isEmpty())
                    form.append(group(cameras.isEmpty() ? tr("Pictures in the graphic") : tr("Virtual set"), rows,
                                      QStringLiteral("source-virtual-set")));
            } else if (kind == MediaKind::VirtualSet && item) {
                const auto &sets = render::builtin_sets();
                const auto set = std::find_if(sets.begin(), sets.end(), [&](const render::SetInfo &i) {
                    return i.id == item->settings.value(QStringLiteral("set")).toStdString();
                });
                if (set != sets.end()) {
                    QVariantList rows, cameras;
                    for (const auto &camera : set->cameras)
                        cameras.append(option(QString::fromStdString(camera.id), QString::fromStdString(camera.name)));
                    rows.append(pick(QStringLiteral("s:camera"), tr("Camera"), cameras,
                                     cameras.first().toMap().value(QStringLiteral("id")).toString()));
                    rows.append(pick(QStringLiteral("s:move"), tr("Movement"),
                                     {option(QString(), tr("Still")), option(QStringLiteral("once"), tr("Once")),
                                      option(QStringLiteral("loop"), tr("Again and again")),
                                      option(QStringLiteral("bounce"), tr("Back and forth"))}));
                    form.append(group(tr("Virtual set"), rows, QStringLiteral("source-virtual-set")));
                    rows.clear();
                    const QHash<QString, QString> names{
                        {QStringLiteral("right"), tr("Right")}, {QStringLiteral("up"), tr("Up")},
                        {QStringLiteral("forward"), tr("Forward")}, {QStringLiteral("pan"), tr("Pan")},
                        {QStringLiteral("tilt"), tr("Tilt")}, {QStringLiteral("zoom"), tr("Zoom")},
                        {QStringLiteral("blur"), tr("Depth blur")}, {QStringLiteral("focus"), tr("Focus")}};
                    for (const CameraField &field : kCameraFields)
                        rows.append(number(QStringLiteral("p:camera_") + QLatin1String(field.id),
                                           names.value(QLatin1String(field.id)), field.from, field.to, field.step, field.base));
                    form.append(group(tr("Camera"), rows, QStringLiteral("camera")));
                    for (const auto &place : set->places) {
                        const QString id = QString::fromStdString(place.id);
                        rows = {pick(QStringLiteral("s:place.") + id, tr("Picture"), trackChoices)};
                        const auto setting = [&](const char *name, const QString &label, double min, double max, double step, double value,
                                                 const QString &unit) {
                            QVariantMap r = number(QStringLiteral("s:") + id + QLatin1String(name), label, min, max, step, value, unit);
                            r[QStringLiteral("setting")] = true;
                            rows.append(r);
                        };
                        if (place.surface.empty()) {
                            setting("Size", tr("Size"), 10, 400, 1, 100, QStringLiteral("%"));
                            setting("X", tr("Left and right"), -3, 3, 0.01, 0, tr("m"));
                            setting("Y", tr("Up and down"), -2, 2, 0.01, 0, tr("m"));
                        }
                        setting("Brightness", tr("Brightness"), 20, 200, 1, 100, QStringLiteral("%"));
                        setting("Warmth", tr("Warmth"), -100, 100, 1, 0, {});
                        form.append(group(QString::fromStdString(place.name), rows,
                                          place.presenter ? QStringLiteral("user-circle") : QStringLiteral("source-display")));
                    }
                }
            } else if (kind == MediaKind::Text) {
                QVariantMap words = row(QStringLiteral("s:text"), tr("Text"), QStringLiteral("text"));
                form.append(group(tr("Content"), {words}, QStringLiteral("source-title")));
                const auto say = [&](const char *name) { return text_default(QLatin1String(name), false); };
                const auto setting = [&](const char *name, const QString &label, double min, double max, double step, const QString &unit = {}) {
                    QVariantMap r = number(QStringLiteral("s:") + QLatin1String(name), label, min, max, step, say(name).toDouble(), unit);
                    r[QStringLiteral("setting")] = true;
                    return r;
                };
                const auto color = [&](const char *name, const QString &label) {
                    QVariantMap r = row(QStringLiteral("s:") + QLatin1String(name), label, QStringLiteral("hex"));
                    r[QStringLiteral("text")] = say(name);
                    return r;
                };
                QVariantMap font = row(QStringLiteral("s:font"), tr("Font"), QStringLiteral("font"));
                font[QStringLiteral("text")] = say("font");
                form.append(group(tr("Letters"),
                                  {font, setting("size", tr("Size"), 8, 400, 1), color("color", tr("Colour")), flag(QStringLiteral("s:bold"), tr("Bold"), true),
                                   flag(QStringLiteral("s:italic"), tr("Italic")),
                                   pick(QStringLiteral("s:align"), tr("Alignment"),
                                        {option(QStringLiteral("left"), tr("Left")), option(QStringLiteral("center"), tr("Centre")),
                                         option(QStringLiteral("right"), tr("Right"))}, say("align")),
                                   setting("leading", tr("Line spacing"), 50, 250, 1, QStringLiteral("%")),
                                   setting("tracking", tr("Letter spacing"), -20, 100, 1)},
                                  QStringLiteral("source-title")));
                form.append(group(tr("Around the letters"),
                                  {setting("stroke", tr("Outline"), 0, 40, 0.5), color("stroke_color", tr("Outline colour")),
                                   setting("shadow", tr("Shadow"), 0, 100, 1, QStringLiteral("%")), flag(QStringLiteral("s:box"), tr("Background")),
                                   color("box_color", tr("Background colour")), setting("box_opacity", tr("Background opacity"), 0, 100, 1, QStringLiteral("%"))},
                                  QStringLiteral("source-color")));
            } else if (kind == MediaKind::Color && item) {
                QVariantMap r = row(QStringLiteral("s:color"), tr("Colour"), QStringLiteral("hex"));
                r[QStringLiteral("text")] = item->settings.value(QStringLiteral("color"), QStringLiteral("#000000"));
                form.append(group(tr("Colour"), {r}, QStringLiteral("palette")));
            } else if (kind == MediaKind::Multicam && item) {
                QVariantList cameras;
                for (int i = 0; i < item->angles.size(); ++i)
                    cameras.append(option(QString::number(i), item->angles[i].name));
                form.append(group(tr("Multicam"), {pick(QStringLiteral("c:angle"), tr("Camera"), cameras)}, QStringLiteral("multiview")));
            }

            if (kind != MediaKind::Adjustment) {
                const double w = s->width, h = s->height;
                QVariantList motion{number(QStringLiteral("p:x"), tr("Position X"), -w, w, 1, 0),
                                    number(QStringLiteral("p:y"), tr("Position Y"), -h, h, 1, 0),
                                    number(QStringLiteral("p:scale"), tr("Scale"), 0, 400, 0.1, 100, QStringLiteral("%"))};
                const bool uniform = clip->settings.value(QStringLiteral("uniform"), QStringLiteral("1")) == QLatin1String("1");
                if (!uniform)
                    motion.append(number(QStringLiteral("p:scale_x"), tr("Scale width"), 0, 400, 0.1, 100, QStringLiteral("%")));
                motion.append(flag(QStringLiteral("s:uniform"), tr("Uniform scale"), true));
                motion.append(number(QStringLiteral("p:rotation"), tr("Rotation"), -360, 360, 0.1, 0, QStringLiteral("°")));
                motion.append(number(QStringLiteral("p:anchor_x"), tr("Anchor X"), -w, w, 1, 0));
                motion.append(number(QStringLiteral("p:anchor_y"), tr("Anchor Y"), -h, h, 1, 0));
                motion.append(flag(QStringLiteral("s:flip_h"), tr("Flip horizontally")));
                motion.append(flag(QStringLiteral("s:flip_v"), tr("Flip vertically")));
                form.append(group(tr("Motion"), motion, QStringLiteral("fit")));
                form.append(group(tr("Crop"),
                                  {number(QStringLiteral("p:crop_left"), tr("Left"), 0, 100, 0.1, 0, QStringLiteral("%")),
                                   number(QStringLiteral("p:crop_right"), tr("Right"), 0, 100, 0.1, 0, QStringLiteral("%")),
                                   number(QStringLiteral("p:crop_top"), tr("Top"), 0, 100, 0.1, 0, QStringLiteral("%")),
                                   number(QStringLiteral("p:crop_bottom"), tr("Bottom"), 0, 100, 0.1, 0, QStringLiteral("%"))},
                                  QStringLiteral("scissors")));
            }
            QVariantList opacity{number(QStringLiteral("p:opacity"), tr("Opacity"), 0, 100, 0.1, 100, QStringLiteral("%"))};
            if (kind != MediaKind::Adjustment)
                opacity.append(pick(QStringLiteral("s:blend"), tr("Blend mode"), catalog::blend_modes(), QStringLiteral("normal")));
            form.append(group(tr("Opacity"), opacity, QStringLiteral("visible")));
        } else {
            QVariantList rows{number(QStringLiteral("p:volume"), tr("Volume"), -60, 15, 0.1, 0, QStringLiteral("dB")),
                              number(QStringLiteral("p:pan"), tr("Balance"), -100, 100, 1, 0)};
            if (kind == MediaKind::Multicam && item) {
                QVariantList cameras;
                for (int i = 0; i < item->angles.size(); ++i)
                    cameras.append(option(QString::number(i), item->angles[i].name));
                /* Said by the channels, when those of some camera are chosen. */
                ChannelMap map = channel_map(clip->settings.value(QStringLiteral("channels")));
                if (!map.set)
                    map = channel_map(item->settings.value(QStringLiteral("channels")));
                if (!names_cameras(map))
                    rows.append(pick(QStringLiteral("s:audio_angle"), tr("Sound from"), cameras, QString::number(clip->angle)));
            }
            /* The usual choices, and each channel there is; the rest in their
             * window. */
            const SoundChannels heard = item ? soundChannels(*item, clip) : SoundChannels{};
            if (heard.list.size() > 1) {
                const auto both = [](const QString &one) { return one + QLatin1Char(';') + one; };
                QVariantList ways{option(QString(), tr("As in the media"))};
                const bool pair = heard.list.size() == 2 && heard.cameras.size() < 2;
                if (pair || heard.tracks) {
                    const QString l = heard.tracks ? QStringLiteral("0.0") : heard.list[0].id, r = heard.tracks ? QStringLiteral("0.1") : heard.list[1].id;
                    ways.append(option(l + QLatin1Char(';') + r, tr("Left and right")));
                    ways.append(option(both(l), tr("Only the left channel")));
                    ways.append(option(both(r), tr("Only the right channel")));
                    ways.append(option(both(l + QLatin1Char('+') + r), tr("Both together (mono)")));
                    ways.append(option(r + QLatin1Char(';') + l, tr("Left and right swapped")));
                }
                if (heard.tracks) {
                    for (qsizetype i = 0; heard.streams > 1 && i + 1 < heard.list.size(); i += 2)
                        ways.append(option(heard.list[i].id + QLatin1Char(';') + heard.list[i + 1].id, tr("Only %1").arg(heard.list[i].group)));
                } else if (!heard.cameras.isEmpty() && !pair) {
                    QStringList ids, sides[2];
                    for (const SoundChannel &one : heard.list) {
                        ids << one.id;
                        for (int side = 0; side < 2; ++side)
                            if (one.sides & 1 << side)
                                sides[side] << one.id;
                    }
                    ways.append(option(sides[0].join(QLatin1Char('+')) + QLatin1Char(';') + sides[1].join(QLatin1Char('+')), tr("All the cameras together")));
                    ways.append(option(both(ids.join(QLatin1Char('+'))), tr("All of them together (mono)")));
                    for (const auto &[name, usual] : heard.cameras)
                        if (heard.cameras.size() > 1)
                            ways.append(option(channel_text(usual), tr("Only %1").arg(name)));
                    for (const SoundChannel &one : heard.list)
                        ways.append(option(both(one.id), tr("Only %1").arg(one.group + QStringLiteral(", ") + one.name)));
                } else if (!pair) {
                    QStringList ids, odd, even;
                    for (const SoundChannel &one : heard.list) {
                        (ids.size() % 2 ? even : odd) << one.id;
                        ids << one.id;
                    }
                    ways.append(option(odd.join(QLatin1Char('+')) + QLatin1Char(';') + even.join(QLatin1Char('+')), tr("All: odd on the left, even on the right")));
                    ways.append(option(both(ids.join(QLatin1Char('+'))), tr("All of them together (mono)")));
                    for (qsizetype i = 0; i < heard.list.size(); ++i)
                        ways.append(option(both(heard.list[i].id), tr("Only channel %1").arg(i + 1)));
                }
                const QString now = clip->settings.value(QStringLiteral("channels"));
                if (std::none_of(ways.begin(), ways.end(), [&](const QVariant &w) { return w.toMap().value(QStringLiteral("id")) == now; }))
                    ways.append(option(now, tr("My own choice")));
                rows.append(pick(QStringLiteral("s:channels"), tr("Channels"), ways));
            }
            form.append(group(tr("Sound"), rows, QStringLiteral("volume")));
        }

        for (const Effect &effect : clip->effects) {
            const QString id = effect.text.value(QStringLiteral("plugin"), effect.kind);
            QVariantMap known;
            for (const QVariantList *list : {&m_videoEffects, &m_audioEffects})
                for (const QVariant &entry : *list)
                    if (known.isEmpty() && entry.toMap().value(QStringLiteral("id")) == id)
                        known = entry.toMap();
            QVariantList rows;
            const QString prefix = QStringLiteral(":%1:").arg(effect.id);
            for (const QVariant &entry : known.value(QStringLiteral("params")).toList()) {
                QVariantMap param = entry.toMap();
                const QString type = param.value(QStringLiteral("type")).toString();
                const auto renamed = [&](const char *which) {
                    const QString name = param.value(QLatin1String(which)).toString();
                    if (!name.isEmpty())
                        param[QLatin1String(which)] = QLatin1Char(type == QLatin1String("file") ? 't' : 'e') + prefix + name;
                };
                renamed("key");
                renamed("keyHigh");
                if (const QString when = param.value(QStringLiteral("whenKey")).toString(); !when.isEmpty())
                    param[QStringLiteral("whenKey")] = QLatin1Char('e') + prefix + when;
                param[QStringLiteral("keyable")] = track->video && (type == QLatin1String("number") || type == QLatin1String("color") ||
                                                                    type == QLatin1String("range"));
                if (type == QLatin1String("track")) {
                    QVariantList tracks{QVariantMap{{QStringLiteral("id"), 0}, {QStringLiteral("label"), tr("Nothing")}}};
                    for (qsizetype i = s->tracks.size(); i-- > 0;)
                        if (const Track &t = s->tracks[i]; t.video && t.id != track->id)
                            tracks.append(QVariantMap{{QStringLiteral("id"), t.id}, {QStringLiteral("label"), t.name}});
                    param[QStringLiteral("options")] = tracks;
                }
                param[QStringLiteral("effect")] = effect.id;
                rows.append(param);
            }
            QVariantMap g = group(known.isEmpty() ? tr("%1 (missing)").arg(id) : known.value(QStringLiteral("label")).toString(),
                                  rows, QStringLiteral("filter"));
            g[QStringLiteral("effect")] = effect.id;
            g[QStringLiteral("kind")] = id;
            g[QStringLiteral("enabled")] = effect.enabled;
            g[QStringLiteral("shader")] = effect.kind == QLatin1String("custom_shader") ? effect.text.value(QStringLiteral("file")) : QString();
            form.append(g);
        }
    }
    if (form != m_form) {
        m_form = form;
        m_defaults.clear();
        for (const QVariant &g : std::as_const(m_form))
            for (const QVariant &r : g.toMap().value(QStringLiteral("rows")).toList()) {
                const QVariantMap map = r.toMap();
                m_defaults.insert(map.value(QStringLiteral("key")).toString(), map.value(QStringLiteral("value")).toDouble());
                if (map.contains(QStringLiteral("keyHigh")))
                    m_defaults.insert(map.value(QStringLiteral("keyHigh")).toString(), map.value(QStringLiteral("valueHigh")).toDouble());
            }
        updateValues();
        emit formChanged();
    } else {
        updateValues();
    }
    emit clipChanged();
}

void Editor::updateValues()
{
    QVariantMap values, keyed;
    const Track *track = nullptr;
    const Sequence *s = active();
    if (const Transition *x = chosenTransition(&track)) {
        values[QStringLiteral("x:kind")] = x->kind;
        values[QStringLiteral("x:length")] = s->rate.seconds(x->before + x->after);
        values[QStringLiteral("x:curve")] = x->curve;
        values[QStringLiteral("x:align")] = !x->left || !x->right ? QStringLiteral("fade") : !x->before ? QStringLiteral("1") : !x->after ? QStringLiteral("-1") : QStringLiteral("0");
        for (auto it = x->values.begin(); it != x->values.end(); ++it)
            values[QStringLiteral("x:") + it.key()] = it.value();
    } else if (const Clip *clip = shownClip(&track)) {
        const double time = clipTime(*clip), half = s->rate.seconds(1) * clip->speed / 2;
        const auto put = [&](const QString &key, const Param &param) {
            values[key] = param.at(time);
            if (param.animated())
                keyed[key] = std::any_of(param.keys.begin(), param.keys.end(),
                                         [&](const Key &k) { return std::abs(k.time - time) < half; }) ? 2 : 1;
        };
        for (auto it = clip->params.begin(); it != clip->params.end(); ++it)
            put(QStringLiteral("p:") + it.key(), it.value());
        for (auto it = clip->settings.begin(); it != clip->settings.end(); ++it)
            values[QStringLiteral("s:") + it.key()] = it.value();
        values[QStringLiteral("c:angle")] = QString::number(clip->angle);
        for (const Effect &effect : clip->effects) {
            const QString id = QString::number(effect.id);
            for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
                put(QStringLiteral("e:") + id + QLatin1Char(':') + it.key(), it.value());
            for (auto it = effect.text.begin(); it != effect.text.end(); ++it)
                if (it.key() != QLatin1String("state")) /* a plugin's: long, and for it only */
                    values[QStringLiteral("t:") + id + QLatin1Char(':') + it.key()] = it.value();
        }
    }
    if (values == m_values && keyed == m_keyed)
        return;
    m_values = values;
    m_keyed = keyed;
    emit valuesChanged();
}

/* ---- setting them ---- */

void Editor::setValue(const QString &key, const QVariant &value, bool live)
{
    const QString merge = QStringLiteral("value ") + key;
    if (key.startsWith(QLatin1String("x:"))) {
        const qint64 id = m_transition;
        change(tr("Transition"), [&](Project &project, Sequence &s) {
            for (Track &track : s.tracks)
                for (Transition &x : track.transitions) {
                    if (x.id != id)
                        continue;
                    const QString name = key.mid(2);
                    if (name == QLatin1String("kind")) {
                        x.kind = value.toString();
                        x.values.clear();
                    } else if (name == QLatin1String("curve")) {
                        x.curve = std::clamp(value.toDouble(), -100.0, 100.0);
                    } else if (name == QLatin1String("length") || name == QLatin1String("align")) {
                        qint64 length = x.before + x.after;
                        if (name == QLatin1String("align")) {
                            const bool shared = x.left && x.right, fades = value.toString() == QLatin1String("fade");
                            if (fades) {
                                if (shared)
                                    edit::part_transition(project, s, id);
                                return;
                            }
                            if (!shared && !edit::join_fade(s, id))
                                return;
                            if (!shared && value.toInt() == 0)
                                return; /* as long on each side as the fades were */
                        }
                        int align = !x.before ? 1 : !x.after ? -1 : 0;
                        if (name == QLatin1String("length"))
                            length = std::max<qint64>(1, s.rate.frames(value.toDouble()));
                        else
                            align = value.toInt();
                        const bool joined = name == QLatin1String("align");
                        const qint64 before = (!joined && !x.right) || align < 0 ? length : (!joined && !x.left) || align > 0 ? 0 : length / 2;
                        edit::resize_transition(s, id, before, length - before);
                        return;
                    } else {
                        x.values[name] = value.toDouble();
                    }
                }
        }, merge);
    } else {
        const Track *on = nullptr;
        const Clip *first = shownClip(&on);
        if (!first)
            return;
        const bool video = on->video, all = key.startsWith(QLatin1String("p:")) || key == QLatin1String("s:blend");
        const QString media = first->media;
        const qint64 chosen = first->id;
        const double fallback = defaultOf(key);
        change(tr("Change a value"), [&](Project &, Sequence &s) {
            for (Track &track : s.tracks) {
                if (track.video != video || track.locked)
                    continue;
                for (Clip &clip : track.clips) {
                    if (!m_selection.contains(clip.id) || (clip.id != chosen && !(all || (key.startsWith(QLatin1String("s:")) && clip.media == media))))
                        continue;
                    if (key.startsWith(QLatin1String("s:"))) {
                        clip.settings[key.mid(2)] = value.toString();
                    } else if (key == QLatin1String("c:angle")) {
                        clip.angle = value.toInt();
                    } else if (key == QLatin1String("c:name")) {
                        clip.name = value.toString();
                    } else if (key.startsWith(QLatin1String("t:"))) {
                        qint64 id = 0;
                        QString name;
                        if (effect_key(key, id, name))
                            for (Effect &effect : clip.effects)
                                if (effect.id == id)
                                    effect.text[name] = value.toString();
                    } else if (Param *param = paramAt(clip, key, fallback)) {
                        param->set(clipTime(clip), value.toDouble());
                    }
                }
            }
        }, merge);
    }
    if (!live)
        endMerge();
}

void Editor::setPair(const QString &key, double value, const QString &other, double otherValue, bool live)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    change(tr("Change a value"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        if (Param *param = paramAt(*clip, key, defaultOf(key)))
            param->set(clipTime(*clip), value);
        if (Param *param = paramAt(*clip, other, defaultOf(other)))
            param->set(clipTime(*clip), otherValue);
    }, QStringLiteral("value ") + key);
    if (!live)
        endMerge();
}

void Editor::resetValue(const QString &key)
{
    const Clip *first = shownClip();
    if (key.startsWith(QLatin1String("x:"))) {
        setValue(key, defaultOf(key));
        return;
    }
    if (!first)
        return;
    const qint64 id = first->id;
    change(tr("Reset a value"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        if (key.startsWith(QLatin1String("s:")))
            clip->settings.remove(key.mid(2));
        else if (key.startsWith(QLatin1String("p:")))
            clip->params.remove(key.mid(2));
        else if (Param *param = paramAt(*clip, key, defaultOf(key)))
            *param = Param(defaultOf(key));
    });
}

/* ---- keyframes ---- */

void Editor::animate(const QString &key, bool on)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    change(on ? tr("Start keyframes") : tr("Remove keyframes"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        Param *param = paramAt(*clip, key, defaultOf(key));
        if (!param)
            return;
        const double now = param->at(clipTime(*clip));
        param->keys.clear();
        param->value = now;
        if (on)
            param->addKey(clipTime(*clip), now);
    });
}

void Editor::toggleKey(const QString &key)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    change(tr("Keyframe"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        Param *param = paramAt(*clip, key, defaultOf(key));
        if (!param)
            return;
        const double time = clipTime(*clip), half = s.rate.seconds(1) * clip->speed / 2;
        for (const Key &k : std::as_const(param->keys))
            if (std::abs(k.time - time) < half) {
                const double value = param->at(time);
                param->removeKey(k.time);
                if (param->keys.isEmpty())
                    param->value = value;
                return;
            }
        param->addKey(time, param->at(time));
    });
}

void Editor::goKey(const QString &key, int direction)
{
    const Clip *clip = shownClip();
    const Param *param = clip ? find(*clip, key) : nullptr;
    if (!param)
        return;
    const Sequence *s = active();
    qint64 best = -1;
    for (const Key &k : param->keys) {
        const double along = (clip->reverse ? clip->in - k.time : k.time - clip->in) / clip->speed;
        const qint64 frame = clip->start + s->rate.frames(along);
        if (frame < clip->start || frame >= clip->end())
            continue;
        if (direction > 0 ? frame > m_position && (best < 0 || frame < best) : frame < m_position && frame > best)
            best = frame;
    }
    if (best >= 0)
        seek(best);
}

QVariantList Editor::keysOf(const QString &key) const
{
    QVariantList list;
    const Clip *clip = shownClip();
    const Param *param = clip ? find(*clip, key) : nullptr;
    if (!param)
        return list;
    const double length = active()->rate.seconds(clip->length) * clip->speed;
    for (const Key &k : param->keys)
        list.append(QVariantMap{{QStringLiteral("at"), length > 0 ? (clip->reverse ? clip->in - k.time : k.time - clip->in) / length : 0},
                                {QStringLiteral("value"), k.value},
                                {QStringLiteral("ease"), QLatin1String(kEases[int(k.ease)])}});
    return list;
}

namespace {
/* The key of a parameter nearest to a place along the clip. */
int nearest(const Clip &clip, const Param &param, const Rate &rate, double at)
{
    const double length = rate.seconds(clip.length) * clip.speed;
    const double time = clip.reverse ? clip.in - at * length : clip.in + at * length;
    int best = -1;
    for (int i = 0; i < param.keys.size(); ++i)
        if (best < 0 || std::abs(param.keys[i].time - time) < std::abs(param.keys[best].time - time))
            best = i;
    return best;
}
} // namespace

void Editor::moveKey(const QString &key, double from, double to, bool live)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    if (!m_dragging)
        beginDrag(tr("Move a keyframe"));
    drag([&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        Param *param = clip ? paramAt(*clip, key, defaultOf(key)) : nullptr;
        const int index = param ? nearest(*clip, *param, s.rate, from) : -1;
        if (index < 0)
            return;
        Key moved = param->keys.takeAt(index);
        const double length = s.rate.seconds(clip->length) * clip->speed, step = s.rate.seconds(1) * clip->speed;
        const double along = std::round(std::clamp(to, 0.0, 1.0) * length / step) * step;
        moved.time = clip->reverse ? clip->in - along : clip->in + along;
        param->keys.removeIf([&](const Key &k) { return std::abs(k.time - moved.time) < step / 2; });
        param->keys.append(moved);
        std::sort(param->keys.begin(), param->keys.end(), [](const Key &a, const Key &b) { return a.time < b.time; });
    });
    if (!live)
        endDrag(true);
}

void Editor::removeKey(const QString &key, double at)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    change(tr("Remove a keyframe"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        Param *param = paramAt(*clip, key, defaultOf(key));
        const int index = param ? nearest(*clip, *param, s.rate, at) : -1;
        if (index < 0)
            return;
        const double value = param->keys[index].value;
        param->keys.removeAt(index);
        if (param->keys.isEmpty())
            param->value = value;
    });
}

void Editor::setEase(const QString &key, double at, const QString &ease)
{
    const Clip *first = shownClip();
    if (!first)
        return;
    const qint64 id = first->id;
    change(tr("Keyframe"), [&](Project &, Sequence &s) {
        Clip *clip = s.clip(id);
        Param *param = paramAt(*clip, key, defaultOf(key));
        const int index = param ? nearest(*clip, *param, s.rate, at) : -1;
        for (int i = 0; index >= 0 && i < int(std::size(kEases)); ++i)
            if (ease == QLatin1String(kEases[i]))
                param->keys[index].ease = Ease(i);
    });
}

/* ---- effects ---- */

void Editor::addEffect(const QString &id, bool audio)
{
    QVariantMap known;
    for (const QVariant &entry : audio ? m_audioEffects : m_videoEffects)
        if (entry.toMap().value(QStringLiteral("id")) == id)
            known = entry.toMap();
    if (known.isEmpty())
        return;
    int count = 0;
    change(tr("Add %1").arg(known.value(QStringLiteral("label")).toString()), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks) {
            if (track.video == audio || track.locked)
                continue;
            for (Clip &clip : track.clips) {
                if (!m_selection.contains(clip.id))
                    continue;
                Effect effect;
                effect.id = project.newId();
                effect.kind = known.value(QStringLiteral("kind")).toString();
                const QVariantMap text = known.value(QStringLiteral("text")).toMap();
                for (auto it = text.begin(); it != text.end(); ++it)
                    effect.text[it.key()] = it.value().toString();
                /* As it starts: what a value left out means is the engine's. */
                for (const QVariant &p : known.value(QStringLiteral("params")).toList()) {
                    const QVariantMap param = p.toMap();
                    const QString type = param.value(QStringLiteral("type")).toString();
                    if (type == QLatin1String("heading") || type == QLatin1String("file") || type == QLatin1String("vsteditor"))
                        continue;
                    effect.params[param.value(QStringLiteral("key")).toString()] = Param(param.value(QStringLiteral("value")).toDouble());
                    if (param.contains(QStringLiteral("keyHigh")))
                        effect.params[param.value(QStringLiteral("keyHigh")).toString()] = Param(param.value(QStringLiteral("valueHigh")).toDouble());
                }
                clip.effects.append(effect);
                ++count;
            }
        }
    });
    if (count)
        showSide(audio);
    else
        complain(audio ? tr("Choose a clip with sound first.") : tr("Choose a video clip first."));
}

void Editor::removeEffect(qint64 effect)
{
    change(tr("Remove an effect"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (!std::as_const(clip).effects.isEmpty())
                    clip.effects.removeIf([&](const Effect &e) { return e.id == effect; });
    });
}

void Editor::toggleEffect(qint64 effect)
{
    change(tr("Effect on or off"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (!std::as_const(clip).effects.isEmpty())
                    for (Effect &e : clip.effects)
                        if (e.id == effect)
                            e.enabled = !e.enabled;
    });
}

void Editor::moveEffect(qint64 effect, int by)
{
    change(tr("Move an effect"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                for (int i = 0; i < std::as_const(clip).effects.size(); ++i)
                    if (std::as_const(clip).effects[i].id == effect) {
                        const int to = std::clamp(i + by, 0, int(clip.effects.size()) - 1);
                        clip.effects.move(i, to);
                        return;
                    }
    });
}

QString Editor::shaderError(const QString &file) const { return QString::fromStdString(VideoEffects::shaderError(file.toStdString())); }

/* ---- where it is in the picture ---- */

QVariantMap Editor::frameOf() const
{
    const Track *track = nullptr;
    const Clip *clip = primary(&track);
    const Sequence *s = active();
    if (!clip || !track->video || m_position < clip->start || m_position >= clip->end())
        return {};
    const MediaItem *item = m_project.item(clip->media);
    if (!item || item->kind == MediaKind::Adjustment)
        return {};
    double w = s->width, h = s->height;
    if ((item->kind == MediaKind::File || item->kind == MediaKind::Image) && item->width > 0 && item->height > 0) {
        const double fit = std::min(w / item->width, h / item->height);
        w = item->width * fit;
        h = item->height * fit;
    }
    const double time = clipTime(*clip);
    const double scaleY = clip->param(QStringLiteral("scale"), time) / 100;
    const double scaleX = clip->settings.value(QStringLiteral("uniform"), QStringLiteral("1")) == QLatin1String("0")
                              ? clip->param(QStringLiteral("scale_x"), time) / 100
                              : scaleY;
    const double angle = clip->param(QStringLiteral("rotation"), time), radians = angle * 3.14159265358979 / 180;
    const double fit = std::min(double(s->width) / std::max(1, item->width), double(s->height) / std::max(1, item->height));
    const double ax = -clip->param(QStringLiteral("anchor_x"), time) * scaleX * fit,
                 ay = -clip->param(QStringLiteral("anchor_y"), time) * scaleY * fit;
    return {{QStringLiteral("x"), s->width / 2.0 + clip->param(QStringLiteral("x"), time) + ax * std::cos(radians) - ay * std::sin(radians)},
            {QStringLiteral("y"), s->height / 2.0 + clip->param(QStringLiteral("y"), time) + ax * std::sin(radians) + ay * std::cos(radians)},
            {QStringLiteral("width"), w * std::abs(scaleX)},
            {QStringLiteral("height"), h * std::abs(scaleY)},
            {QStringLiteral("rotation"), angle}};
}

} // namespace flux::vision
