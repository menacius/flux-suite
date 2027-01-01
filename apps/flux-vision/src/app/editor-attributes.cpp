/* What a clip was given, for others to have too; which channels of a sound are
 * heard; and what the status bar says. */

#include "editor.h"

#include "core/media/probe.h"

#include <algorithm>
#include <cmath>

namespace flux::vision {

namespace {

/* The groups of a clip's values that can be pasted by themselves. */
bool is_motion(const QString &param)
{
    static const QStringList names{"x", "y", "scale", "scale_x", "rotation", "anchor_x", "anchor_y"};
    return names.contains(param);
}
QString group_of_param(const QString &name)
{
    if (is_motion(name))
        return QStringLiteral("motion");
    if (name.startsWith(QLatin1String("crop_")))
        return QStringLiteral("crop");
    if (name == QLatin1String("opacity") || name == QLatin1String("volume") || name == QLatin1String("pan"))
        return name;
    return QStringLiteral("settings"); /* a virtual set's camera */
}
/* Empty: not something that is pasted. */
QString group_of_setting(const QString &name)
{
    if (name == QLatin1String("uniform") || name == QLatin1String("flip_h") || name == QLatin1String("flip_v"))
        return QStringLiteral("motion");
    if (name == QLatin1String("blend"))
        return QStringLiteral("opacity");
    if (name == QLatin1String("keep_pitch"))
        return QStringLiteral("speed");
    if (name == QLatin1String("channels"))
        return name;
    if (name == QLatin1String("until"))
        return {};
    if (name == QLatin1String("text") || name.startsWith(QLatin1String("text.")))
        return QStringLiteral("content");
    return QStringLiteral("settings");
}
/* What a graphic or a camera says means something only to its own kind. */
bool same_kind(const MediaItem *a, const MediaItem *b, const QString &group)
{
    if (group != QLatin1String("settings") && group != QLatin1String("content"))
        return true;
    if (!a || !b || a->kind != b->kind)
        return false;
    return a->kind == MediaKind::Text || a->kind == MediaKind::Color || a->id == b->id ||
           (a->kind == MediaKind::VirtualSet && a->settings.value(QStringLiteral("set")) == b->settings.value(QStringLiteral("set")));
}

} // namespace

/* ---- attributes ---- */

QString Editor::effectName(const Effect &effect) const
{
    const QString id = effect.text.value(QStringLiteral("plugin"), effect.kind);
    for (const QVariantList *list : {&m_videoEffects, &m_audioEffects})
        for (const QVariant &entry : *list)
            if (const QVariantMap map = entry.toMap(); map.value(QStringLiteral("id")) == id)
                return map.value(QStringLiteral("label")).toString();
    return effect.kind;
}

void Editor::copyAttributes(qint64 effect)
{
    const Sequence *s = active();
    std::optional<Clip> looks[2];
    /* The one the panel is about first, and with it the other of its pair. */
    const Track *on = nullptr;
    if (const Clip *clip = shownClip(&on))
        looks[on->video ? 0 : 1] = *clip;
    for (const Track &track : s->tracks)
        for (const Clip &clip : track.clips)
            if (auto &look = looks[track.video ? 0 : 1]; !look && !effect && m_selection.contains(clip.id))
                look = clip;
    if (!looks[0] && !looks[1])
        return;
    if (effect)
        for (auto &look : looks)
            if (look)
                look->effects.removeIf([&](const Effect &e) { return e.id != effect; });
    m_looks[0] = std::move(looks[0]);
    m_looks[1] = std::move(looks[1]);
    m_lookEffect = effect != 0;
    m_lookKeys.clear();
    emit historyChanged();
    if (effect) {
        for (const auto &look : m_looks)
            if (look && !look->effects.isEmpty())
                inform(tr("Copied: %1").arg(effectName(look->effects.first())));
    } else {
        inform(tr("The clip's properties were copied."));
    }
}

QVariantMap Editor::attributes() const
{
    QVariantMap out;
    const Sequence *s = active();
    bool there[2] = {false, false};
    int count = 0;
    for (const Track &track : s->tracks)
        for (const Clip &clip : track.clips)
            if (m_selection.contains(clip.id)) {
                there[track.video ? 0 : 1] = true;
                ++count;
            }
    for (int side = 0; side < 2; ++side) {
        QVariantList rows;
        if (m_looks[side] && there[side]) {
            const Clip &from = *m_looks[side];
            const MediaItem *item = m_project.item(from.media);
            const auto row = [&](const QString &id, const QString &name, bool on) {
                rows.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("on"), on}});
            };
            if (!m_lookEffect) {
                /* What was changed is ticked. */
                QSet<QString> own;
                for (auto it = from.params.begin(); it != from.params.end(); ++it)
                    if (it->animated() || std::abs(it->value - clip_param_default(it.key())) > 1e-9)
                        own.insert(group_of_param(it.key()));
                for (auto it = from.settings.begin(); it != from.settings.end(); ++it)
                    own.insert(group_of_setting(it.key()));
                const auto put = [&](const char *id, const QString &name) {
                    row(QLatin1String(id), name, own.contains(QLatin1String(id)));
                };
                if (side == 0) {
                    if (!item || item->kind != MediaKind::Adjustment)
                        put("motion", tr("Position, size and rotation"));
                    put("crop", tr("Crop"));
                    put("opacity", tr("Opacity and blend mode"));
                    bool takes = false;
                    for (const Track &track : s->tracks)
                        for (const Clip &clip : track.clips)
                            takes = takes || (track.video && m_selection.contains(clip.id) && clip.id != from.id &&
                                              same_kind(item, m_project.item(clip.media), QStringLiteral("settings")));
                    if (takes && own.contains(QStringLiteral("settings")))
                        put("settings", item && item->kind == MediaKind::Text ? tr("The look of the letters") : tr("Settings of the graphic or set"));
                    if (takes && own.contains(QStringLiteral("content")))
                        row(QStringLiteral("content"), tr("The words themselves"), false);
                } else {
                    put("volume", tr("Volume"));
                    put("pan", tr("Balance"));
                    put("channels", tr("Audio channels"));
                }
                /* Once: a picture and its sound keep the same. */
                if (!out.contains(QStringLiteral("speed"))) {
                    row(QStringLiteral("speed"), tr("Speed"), false);
                    out[QStringLiteral("speed")] = true;
                }
            }
            for (const Effect &effect : from.effects)
                row(QStringLiteral("effect:%1").arg(effect.id), tr("Effect: %1").arg(effectName(effect)), true);
        }
        out[side ? QStringLiteral("audio") : QStringLiteral("video")] = rows;
    }
    out[QStringLiteral("count")] = count;
    for (const auto &look : m_looks)
        if (look && !out.contains(QStringLiteral("from"))) {
            const MediaItem *item = m_project.item(look->media);
            out[QStringLiteral("from")] = look->name.isEmpty() && item ? item->name : look->name;
        }
    return out;
}

void Editor::pasteAttributes(const QVariantMap &options)
{
    if (m_selection.isEmpty() || (!m_looks[0] && !m_looks[1]))
        return;
    const QStringList chosen[2] = {options.value(QStringLiteral("video")).toStringList(),
                                   options.value(QStringLiteral("audio")).toStringList()};
    const bool replace = options.value(QStringLiteral("replace")).toBool();
    /* The linked ones go along, or sound and picture would part. */
    const int pace = chosen[0].contains(QStringLiteral("speed")) ? 0 : chosen[1].contains(QStringLiteral("speed")) ? 1 : -1;
    const edit::Ids paced = pace < 0 ? edit::Ids() : together(m_selection);
    change(tr("Paste attributes"), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks) {
            const int side = track.video ? 0 : 1;
            if (track.locked || !m_looks[side] || (chosen[side].isEmpty() && pace < 0))
                continue;
            const Clip &from = *m_looks[side];
            const MediaItem *item = std::as_const(project).item(from.media);
            for (Clip &clip : track.clips) {
                if (!m_selection.contains(clip.id) || clip.id == from.id)
                    continue;
                const MediaItem *own = std::as_const(project).item(clip.media);
                const auto takes = [&](const QString &group) {
                    if (group == QLatin1String("speed"))
                        return pace >= 0;
                    return !group.isEmpty() && chosen[side].contains(group) && same_kind(item, own, group);
                };
                /* Keyframes go to the same distance from the clip's start. */
                const double by = clip.in - from.in;
                const auto moved = [&](Param param) {
                    for (Key &key : param.keys)
                        key.time += by;
                    return param;
                };
                /* As the other one is: what it does not say is as it came. */
                clip.params.removeIf([&](auto it) { return takes(group_of_param(it.key())); });
                for (auto it = from.params.begin(); it != from.params.end(); ++it)
                    if (takes(group_of_param(it.key())))
                        clip.params[it.key()] = moved(it.value());
                clip.settings.removeIf([&](auto it) { return takes(group_of_setting(it.key())); });
                for (auto it = from.settings.begin(); it != from.settings.end(); ++it)
                    if (takes(group_of_setting(it.key())))
                        clip.settings[it.key()] = it.value();
                const bool effects = std::any_of(chosen[side].begin(), chosen[side].end(), [](const QString &id) {
                    return id.startsWith(QLatin1String("effect:"));
                });
                if (replace && effects)
                    clip.effects.clear();
                for (Effect effect : from.effects) {
                    if (!chosen[side].contains(QStringLiteral("effect:%1").arg(effect.id)))
                        continue;
                    effect.id = project.newId();
                    for (Param &param : effect.params)
                        param = moved(param);
                    clip.effects.append(effect);
                }
            }
        }
        if (pace >= 0 && m_looks[pace])
            edit::set_speed(project, s, paced, m_looks[pace]->speed, m_looks[pace]->reverse, false);
    });
}

/* ---- a section of the panel by itself ---- */

static QString kind_of(const Effect &effect) { return effect.text.value(QStringLiteral("plugin"), effect.kind); }

QVariantMap Editor::sectionOf(int index) const { return m_form.value(index).toMap(); }

QStringList Editor::keysOf(const QVariantMap &section)
{
    QStringList keys;
    for (const QVariant &entry : section.value(QStringLiteral("rows")).toList()) {
        const QVariantMap row = entry.toMap();
        for (const char *name : {"key", "keyHigh"})
            if (const QString key = row.value(QLatin1String(name)).toString(); !key.isEmpty())
                keys.append(key);
    }
    if (keys.contains(QStringLiteral("s:uniform")) && !keys.contains(QStringLiteral("p:scale_x")))
        keys.append(QStringLiteral("p:scale_x")); /* not shown while they are one */
    return keys;
}

void Editor::copySection(int index)
{
    const QVariantMap section = sectionOf(index);
    if (const qint64 effect = section.value(QStringLiteral("effect")).toLongLong()) {
        copyAttributes(effect);
        return;
    }
    const Track *on = nullptr;
    const Clip *clip = shownClip(&on);
    const QStringList keys = keysOf(section);
    if (!clip || keys.isEmpty())
        return;
    m_looks[on->video ? 0 : 1] = *clip;
    m_looks[on->video ? 1 : 0].reset();
    m_lookEffect = false;
    m_lookKeys = keys;
    emit historyChanged();
    inform(tr("Copied: %1").arg(section.value(QStringLiteral("title")).toString()));
}

QVariantMap Editor::copied() const
{
    QVariantMap out;
    for (int side = 0; side < 2; ++side) {
        if (!m_looks[side])
            continue;
        QStringList kinds;
        for (const Effect &effect : m_looks[side]->effects)
            kinds.append(kind_of(effect));
        out[side ? QStringLiteral("audio") : QStringLiteral("video")] =
            QVariantMap{{QStringLiteral("keys"), m_lookKeys},
                        {QStringLiteral("effects"), m_lookKeys.isEmpty() ? kinds : QStringList()},
                        {QStringLiteral("whole"), m_lookKeys.isEmpty() && !m_lookEffect}};
    }
    out[QStringLiteral("section")] = !m_lookKeys.isEmpty() || m_lookEffect;
    return out;
}

void Editor::pasteSection(int index)
{
    const QVariantMap section = sectionOf(index);
    const Track *on = nullptr;
    const Clip *first = shownClip(&on);
    /* One section was copied: for whichever of the chosen clips it is. */
    const int side = index < 0 ? (m_looks[0] ? 0 : 1) : on && on->video ? 0 : 1;
    if (!first || !m_looks[side])
        return;
    const Clip from = *m_looks[side];
    const qint64 main = first->id, target = section.value(QStringLiteral("effect")).toLongLong();
    const Effect *given = nullptr;
    if (target || (index < 0 && m_lookEffect))
        for (const Effect &effect : from.effects)
            if (!given && (index < 0 || kind_of(effect) == section.value(QStringLiteral("kind")).toString()))
                given = &effect;
    QStringList keys = index < 0 ? m_lookKeys : keysOf(section);
    if (!m_lookKeys.isEmpty())
        keys = m_lookKeys;
    if (!given && (target || m_lookEffect || keys.isEmpty()))
        return;
    /* What means something on each of them, before anything is changed. */
    const MediaItem *item = m_project.item(from.media);
    const auto group = [](const QString &key) {
        return key.startsWith(QLatin1String("p:")) ? group_of_param(key.mid(2))
               : key.startsWith(QLatin1String("s:")) ? group_of_setting(key.mid(2)) : QStringLiteral("settings");
    };
    const auto fits = [&](const Clip &clip, const QString &key) {
        const QString of = group(key);
        return !of.isEmpty() && same_kind(item, m_project.item(clip.media), of);
    };
    bool any = false;
    for (const Track &track : active()->tracks)
        for (const Clip &clip : track.clips)
            any = any || (track.video == (side == 0) && !track.locked && m_selection.contains(clip.id) &&
                          (given || std::any_of(keys.begin(), keys.end(), [&](const QString &key) { return fits(clip, key); })));
    if (!any) {
        complain(tr("What was copied does not fit the chosen clips."));
        return;
    }
    change(tr("Paste attributes"), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks) {
            if (track.video != (side == 0) || track.locked)
                continue;
            for (Clip &clip : track.clips) {
                if (!m_selection.contains(clip.id))
                    continue;
                const double by = clip.in - from.in;
                const auto moved = [&](Param param) {
                    for (Key &key : param.keys)
                        key.time += by;
                    return param;
                };
                if (given) {
                    Effect *to = nullptr;
                    for (Effect &effect : clip.effects)
                        if (clip.id == main && target ? effect.id == target : !to && kind_of(effect) == kind_of(*given))
                            to = &effect;
                    Effect made = *given;
                    for (Param &param : made.params)
                        param = moved(param);
                    made.id = to ? to->id : project.newId();
                    if (to)
                        *to = made;
                    else
                        clip.effects.append(made);
                    continue;
                }
                for (const QString &key : std::as_const(keys)) {
                    if (!fits(clip, key))
                        continue;
                    const QString name = key.mid(2);
                    if (key.startsWith(QLatin1String("p:"))) {
                        if (from.params.contains(name))
                            clip.params[name] = moved(from.params.value(name));
                        else
                            clip.params.remove(name);
                    } else if (key.startsWith(QLatin1String("s:"))) {
                        if (from.settings.contains(name))
                            clip.settings[name] = from.settings.value(name);
                        else
                            clip.settings.remove(name);
                    } else if (key == QLatin1String("c:angle")) {
                        clip.angle = from.angle;
                    }
                }
            }
        }
    });
}

/* ---- audio channels ---- */

/* The chosen clips with sound; the panel's one first. */
QList<qint64> Editor::soundClips() const
{
    QList<qint64> list;
    const Track *on = nullptr;
    if (const Clip *clip = shownClip(&on); clip && !on->video)
        list << clip->id;
    for (const Track &track : active()->tracks)
        for (const Clip &clip : track.clips)
            if (!track.video && m_selection.contains(clip.id) && !list.contains(clip.id))
                list << clip.id;
    return list;
}

Editor::SoundChannels Editor::soundChannels(const MediaItem &item, const Clip *clip) const
{
    SoundChannels all;
    all.usual.set = true;
    if (item.kind == MediaKind::Sequence) {
        all.tracks = true;
        if (const Sequence *q = m_project.sequence(item.sequence))
            for (const Track &track : q->tracks) {
                if (track.video || track.clips.isEmpty())
                    continue;
                for (int side = 0; side < 2; ++side) {
                    const QString id = QStringLiteral("%1.%2").arg(track.id).arg(side);
                    all.list.append({id, side ? tr("Right") : tr("Left"), track.mute ? tr("%1 (muted)").arg(track.name) : track.name,
                                     all.streams, item.id, id, 1 << side});
                    all.usual.sides[side].append({int(track.id), side});
                }
                ++all.streams;
            }
        return all;
    }
    /* The channels of a file (null: a left and a right), and what is usually
     * heard of them. `first`: the number of its first stream here. */
    const auto add = [&all](const MediaItem *file, const QString &camera, int first, const ChannelMap &part) {
        const QList<SoundStream> streams = file ? known_streams(file->path) : QList<SoundStream>{{2, true, {}, {}, {"FL", "FR"}}};
        ChannelMap usual;
        usual.set = true;
        for (int i = 0; i < streams.size(); ++i) {
            const SoundStream &stream = streams[i];
            QString name = tr("Sound %1").arg(i + 1);
            QStringList more{stream.title, stream.language};
            more.removeAll(QString());
            if (!more.isEmpty())
                name += QStringLiteral(" (%1)").arg(more.join(QStringLiteral(", ")));
            if (!camera.isEmpty())
                name = streams.size() > 1 ? camera + QStringLiteral(", ") + name : camera;
            bool any = false;
            for (int c = 0; c < stream.channels; ++c) {
                if (part.set && !part.sides[0].contains({i, c}) && !part.sides[1].contains({i, c}))
                    continue;
                static const QHash<QString, const char *> known{
                    {QStringLiteral("FL"), QT_TR_NOOP("Left")},        {QStringLiteral("FR"), QT_TR_NOOP("Right")},
                    {QStringLiteral("FC"), QT_TR_NOOP("Centre")},      {QStringLiteral("LFE"), QT_TR_NOOP("Low frequencies")},
                    {QStringLiteral("BL"), QT_TR_NOOP("Back left")},   {QStringLiteral("BR"), QT_TR_NOOP("Back right")},
                    {QStringLiteral("SL"), QT_TR_NOOP("Side left")},   {QStringLiteral("SR"), QT_TR_NOOP("Side right")}};
                const char *place = stream.channels == 1 ? QT_TR_NOOP("Mono") : known.value(stream.names.value(c), nullptr);
                const int sides = stream.channels == 1 ? 3 : 1 << c % 2;
                all.list.append({QStringLiteral("%1.%2").arg(first + i).arg(c), place ? tr(place) : tr("Channel %1").arg(c + 1), name,
                                 all.streams, file ? file->id : QString(), QStringLiteral("%1.%2").arg(i).arg(c), sides});
                any = true;
                for (int side = 0; side < 2 && stream.main; ++side)
                    if (sides & 1 << side)
                        usual.sides[side].append({i, c});
            }
            all.streams += any;
        }
        if (part.set)
            usual = part;
        for (QList<ChannelRef> &side : usual.sides)
            for (ChannelRef &ref : side)
                ref.stream += first;
        return usual;
    };
    if (item.kind != MediaKind::Multicam) {
        all.usual = add(item.kind == MediaKind::File ? &item : nullptr, {}, 0, {});
        return all;
    }
    /* Every camera's, whichever is heard. */
    const QString key = QStringLiteral("channels");
    const int heard = clip ? angle_of(*clip, false) : item.settings.value(QStringLiteral("audio")).toInt();
    struct Camera {
        int angle;
        const MediaItem *file;
        ChannelMap own; /* chosen in the multicam's timeline, or for the file */
        bool apart;
    };
    QList<Camera> cameras;
    const Sequence *q = item.sequence.isEmpty() ? nullptr : m_project.sequence(item.sequence);
    for (int i = 0; i < item.angles.size(); ++i) {
        if (!angle_has(m_project, item, i, false))
            continue;
        Camera camera{i, nullptr, {}, false};
        if (item.sequence.isEmpty()) {
            camera.file = m_project.item(item.angles[i].media);
        } else if (const Track *track = q ? q->track(item.angles[i].audio) : nullptr) {
            for (const Clip &part : track->clips)
                if (const MediaItem *of = m_project.item(part.media); !camera.file && of && of->kind == MediaKind::File && of->audio) {
                    camera.file = of;
                    camera.own = channel_map(part.settings.value(key));
                    camera.apart = camera.own.set;
                }
        }
        if (camera.file && !camera.own.set)
            camera.own = channel_map(camera.file->settings.value(key));
        cameras.append(camera);
    }
    for (const Camera &camera : std::as_const(cameras)) {
        /* One file's channels on tracks of their own: each says its own. */
        const bool apart = camera.apart && std::count_if(cameras.begin(), cameras.end(), [&](const Camera &c) { return c.file == camera.file; }) > 1;
        const int first = (camera.angle + 1) * kCameraStreams;
        ChannelMap usual = add(camera.file, item.angles[camera.angle].name, first, apart ? camera.own : ChannelMap{});
        if (camera.own.set && !apart) {
            usual = camera.own;
            for (QList<ChannelRef> &side : usual.sides)
                for (ChannelRef &ref : side)
                    ref.stream += first;
        }
        all.cameras.append({item.angles[camera.angle].name, usual});
        if (camera.angle == heard)
            all.usual = usual;
    }
    return all;
}

/* The chosen clips that one choice of channels can be for: the tracks of a
 * sequence and the cameras of a multicam clip are its own. */
QList<qint64> Editor::channelClips() const
{
    QList<qint64> clips = soundClips();
    const Sequence *s = active();
    const Clip *first = clips.isEmpty() ? nullptr : s->clip(clips.first());
    const auto own = [&](const Clip &clip) {
        const MediaItem *item = m_project.item(clip.media);
        return item && (item->kind == MediaKind::Multicam || item->kind == MediaKind::Sequence);
    };
    if (first)
        clips.removeIf([&, media = first->media, apart = own(*first)](qint64 id) {
            const Clip *clip = s->clip(id);
            return clip && clip->media != media && (apart || own(*clip));
        });
    return clips;
}

QVariantMap Editor::audioChannels(const QString &media) const
{
    const Sequence *s = active();
    const QList<qint64> clips = media.isEmpty() ? channelClips() : QList<qint64>();
    const Clip *clip = clips.isEmpty() ? nullptr : s->clip(clips.first());
    const MediaItem *item = m_project.item(clip ? clip->media : media);
    if (!item || !item->audio)
        return {};
    const SoundChannels all = soundChannels(*item, clip);
    QVariantList channels;
    for (const SoundChannel &one : all.list)
        channels.append(QVariantMap{{QStringLiteral("id"), one.id}, {QStringLiteral("stream"), one.stream},
                                    {QStringLiteral("streamName"), one.group}, {QStringLiteral("name"), one.name},
                                    {QStringLiteral("media"), one.media}, {QStringLiteral("wave"), one.wave}, {QStringLiteral("sides"), one.sides}});
    const QString key = QStringLiteral("channels");
    /* Written for the camera that is heard, whichever it is: which it is here. */
    const auto full = [&](const QString &text) {
        ChannelMap map = channel_map(text);
        if (item->kind != MediaKind::Multicam || !map.set)
            return text;
        const int heard = clip ? angle_of(*clip, false) : item->settings.value(QStringLiteral("audio")).toInt();
        for (QList<ChannelRef> &side : map.sides)
            for (ChannelRef &ref : side)
                if (ref.stream < kCameraStreams)
                    ref.stream += (heard + 1) * kCameraStreams;
        return channel_text(map);
    };
    const QString now = full(clip ? clip->settings.value(key) : item->settings.value(key));
    return {{QStringLiteral("name"), clip && !clip->name.isEmpty() ? clip->name : item->name},
            {QStringLiteral("clip"), clip != nullptr},
            {QStringLiteral("count"), clip ? int(clips.size()) : 1},
            /* Whose channels can each have a clip, as it is put in a timeline. */
            {QStringLiteral("file"), item->kind != MediaKind::Title},
            {QStringLiteral("cameras"), int(all.cameras.size())},
            {QStringLiteral("streams"), all.streams},
            {QStringLiteral("tracks"), all.tracks},
            {QStringLiteral("channels"), channels},
            /* What is heard when nothing is chosen here. */
            {QStringLiteral("usual"), clip && channel_map(item->settings.value(key)).set ? full(item->settings.value(key)) : channel_text(all.usual)},
            {QStringLiteral("map"), now},
            {QStringLiteral("each"), !item->settings.value(QStringLiteral("channel_clips")).isEmpty()}};
}

void Editor::setAudioChannels(const QStringList &media, const QString &map, const QStringList &each)
{
    const QString key = QStringLiteral("channels"), apart = QStringLiteral("channel_clips");
    const auto put = [](QMap<QString, QString> &settings, const QString &name, const QString &value) {
        if (value.isEmpty())
            settings.remove(name);
        else
            settings[name] = value;
    };
    if (!media.isEmpty()) {
        change(tr("Audio channels"), [&](Project &project, Sequence &) {
            for (const QString &id : media)
                if (MediaItem *item = project.item(id); item && item->audio) {
                    put(item->settings, key, map);
                    put(item->settings, apart, item->kind != MediaKind::Title ? each.join(QLatin1Char(',')) : QString());
                }
        });
        return;
    }
    const QList<qint64> clips = channelClips();
    change(tr("Audio channels"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips) {
                if (track.video || track.locked || !clips.contains(clip.id))
                    continue;
                put(clip.settings, key, map);
            }
    });
}

/* A clip for every channel, each on a track of its own, under one another. */
void Editor::splitChannels()
{
    const QList<qint64> clips = soundClips();
    QHash<QString, QStringList> of;
    for (const qint64 id : clips)
        if (const Clip *clip = active()->clip(id); clip && !of.contains(clip->media)) {
            QStringList ids;
            if (const MediaItem *item = std::as_const(m_project).item(clip->media))
                for (const SoundChannel &one : soundChannels(*item, clip).list)
                    ids << one.id;
            of.insert(clip->media, ids);
        }
    if (std::none_of(of.begin(), of.end(), [](const QStringList &ids) { return ids.size() > 1; })) {
        complain(tr("The chosen clip has one channel only."));
        return;
    }
    edit::Ids made;
    change(tr("A clip for each channel"), [&](Project &project, Sequence &s) {
        for (const qint64 id : clips) {
            Track *on = nullptr;
            Clip *first = s.clip(id, &on);
            if (!first || on->locked)
                continue;
            const QStringList ids = of.value(first->media);
            if (ids.size() < 2)
                continue;
            if (!first->link)
                first->link = project.newId();
            first->settings[QStringLiteral("channels")] = ids[0] + QLatin1Char(';') + ids[0];
            const Clip like = *first;
            made.insert(id);
            QList<edit::Placed> placed;
            qint64 above = on->id;
            for (qsizetype i = 1; i < ids.size(); ++i) {
                above = edit::free_row_after(project, s, above, like.start, like.end());
                Clip clip = like;
                clip.id = project.newId();
                clip.settings[QStringLiteral("channels")] = ids[i] + QLatin1Char(';') + ids[i];
                for (Effect &effect : clip.effects)
                    effect.id = project.newId();
                placed.append({above, clip});
            }
            made += edit::place(project, s, placed, false);
        }
    });
    if (!made.isEmpty())
        select(made);
}

/* ---- the status bar ---- */

void Editor::watchActivity()
{
    if (++m_looks5 >= 5) {
        m_looks5 = 0;
        keepPlugins();
    }
    const AudioCache::Reading sound = m_sounds->reading();
    m_soundsAll = sound.left ? std::max(m_soundsAll, sound.left) : 0;
    /* One that is on the disk already is there at once: nothing to say. */
    m_soundsSeen = sound.left ? m_soundsSeen + 1 : 0;
    if (m_soundsSeen == 1)
        m_soundsSince.start();
    QVariantMap now;
    if (m_soundsSeen > 1) {
        QVariantList files;
        QStringList next;
        for (const auto &[name, progress] : sound.files)
            files.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("progress"), std::round(std::clamp(progress, 0.0, 1.0) * 100) / 100}});
        for (const QString &name : sound.next)
            next << name;
        now[QStringLiteral("sound")] = QVariantMap{
            {QStringLiteral("name"), sound.name},
            {QStringLiteral("files"), files},
            {QStringLiteral("next"), next},
            {QStringLiteral("waiting"), sound.left - int(sound.files.size())},
            {QStringLiteral("seconds"), m_soundsSince.elapsed() / 1000},
            {QStringLiteral("at"), m_soundsAll - sound.left + 1},
            {QStringLiteral("all"), m_soundsAll},
            {QStringLiteral("progress"),
             std::round(std::clamp((m_soundsAll - sound.left + sound.progress) / std::max(1, m_soundsAll), 0.0, 1.0) * 100) / 100}};
    }
    /* What was read of it since is drawn. */
    if (m_soundsSeen)
        emit drawn();
    const int pictures = m_player->waiting();
    m_picturesSeen = pictures ? m_picturesSeen + 1 : 0;
    if (m_picturesSeen > 2)
        now[QStringLiteral("pictures")] = pictures;
    if (m_motion->starting())
        now[QStringLiteral("graphics")] = true;
    now[QStringLiteral("ms")] = std::round(m_player->drawTime() * 10) / 10;
    now[QStringLiteral("dropped")] = m_player->dropped();
    if (now == m_activity)
        return;
    m_activity = now;
    emit activityChanged();
}

QString Editor::adapterName() const { return QString::fromStdString(m_player->context().adapterName()); }

} // namespace flux::vision
