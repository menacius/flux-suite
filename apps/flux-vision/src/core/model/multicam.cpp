#include "multicam.h"

#include <QFileInfo>

#include <algorithm>
#include <cmath>

namespace flux::vision {

namespace {

const QString kAudioAngle = QStringLiteral("audio_angle"), kChannels = QStringLiteral("channels");
constexpr int kGone = 100000;

/* "V1", "A2": a name the user did not give. */
bool usual_name(const QString &name)
{
    if (name.size() < 2)
        return name.isEmpty();
    return (name[0] == QLatin1Char('V') || name[0] == QLatin1Char('A')) &&
           std::all_of(name.begin() + 1, name.end(), [](QChar c) { return c.isDigit(); });
}

QString name_of(const Project &project, const Track &track, const QString &was)
{
    if (!usual_name(track.name))
        return track.name;
    if (!was.isEmpty() || track.clips.isEmpty())
        return was.isEmpty() ? track.name : was;
    const Clip &clip = track.clips.first();
    const MediaItem *item = project.item(clip.media);
    return !clip.name.isEmpty() ? clip.name : item ? QFileInfo(item->name).completeBaseName() : track.name;
}

bool linked_tracks(const Track &a, const Track &b)
{
    return std::any_of(a.clips.begin(), a.clips.end(), [&](const Clip &x) {
        return x.link && std::any_of(b.clips.begin(), b.clips.end(), [&](const Clip &y) { return y.link == x.link; });
    });
}

/* The cameras a sequence's tracks make: by picture from the bottom up, then
 * the sounds that have none. */
QList<Angle> angles_of(const Project &project, const MediaItem &item, const Sequence &q)
{
    const auto was = [&](qint64 Angle::*of, qint64 id) -> const Angle * {
        const auto found = std::find_if(item.angles.begin(), item.angles.end(), [&](const Angle &a) { return a.*of == id; });
        return found == item.angles.end() ? nullptr : &*found;
    };
    QList<Angle> list;
    QSet<qint64> heard;
    for (const Track &track : q.tracks) {
        if (!track.video)
            continue;
        const Angle *old = was(&Angle::video, track.id);
        if (!old && track.clips.isEmpty())
            continue;
        Angle angle;
        angle.video = track.id;
        angle.audio = old && q.track(old->audio) ? old->audio : 0;
        angle.name = name_of(project, track, old ? old->name : QString());
        if (angle.audio)
            heard.insert(angle.audio);
        list.append(angle);
    }
    for (Angle &angle : list)
        for (const Track &track : q.tracks)
            if (!angle.audio && !track.video && !heard.contains(track.id) && !was(&Angle::audio, track.id) &&
                linked_tracks(*q.track(angle.video), track)) {
                angle.audio = track.id;
                heard.insert(track.id);
            }
    for (const Track &track : q.tracks) {
        if (track.video || heard.contains(track.id))
            continue;
        const Angle *old = was(&Angle::audio, track.id);
        if (!old && track.clips.isEmpty())
            continue;
        Angle angle;
        angle.audio = track.id;
        angle.name = name_of(project, track, old ? old->name : QString());
        list.append(angle);
    }
    return list;
}

/* Channels of cameras that have another number now: `id` is "2000.1". */
QString renumbered(const QString &id, const QList<int> &to)
{
    const int stream = id.section(QLatin1Char('.'), 0, 0).toInt(), was = stream / kCameraStreams - 1;
    if (was < 0 || was >= to.size())
        return id;
    /* Gone: no such camera, and nothing is heard of it. */
    const int now = to[was] < 0 ? kGone : to[was];
    return QStringLiteral("%1.%2").arg((now + 1) * kCameraStreams + stream % kCameraStreams).arg(id.section(QLatin1Char('.'), 1));
}
void renumber_channels(QMap<QString, QString> &settings, const QList<int> &to)
{
    if (const ChannelMap map = channel_map(settings.value(kChannels)); names_cameras(map)) {
        ChannelMap now;
        now.set = true;
        for (int side = 0; side < 2; ++side)
            for (const ChannelRef &ref : map.sides[side])
                now.sides[side] += channel_map(renumbered(QStringLiteral("%1.%2").arg(ref.stream).arg(ref.channel), to) + QLatin1Char(';')).sides[0];
        settings[kChannels] = channel_text(now);
    }
    if (const QString each = settings.value(QStringLiteral("channel_clips")); !each.isEmpty()) {
        QStringList ids = each.split(QLatin1Char(','));
        for (QString &id : ids)
            id = renumbered(id, to);
        settings[QStringLiteral("channel_clips")] = ids.join(QLatin1Char(','));
    }
}

/* Keyframes are at seconds of the media: `at` + `by` times what they were. */
void retime(Param &param, double at, double by)
{
    for (Key &key : param.keys)
        key.time = at + by * key.time;
    if (by < 0)
        std::reverse(param.keys.begin(), param.keys.end());
}
void retime(Clip &clip, double at, double by)
{
    for (Param &param : clip.params)
        retime(param, at, by);
    for (Effect &effect : clip.effects)
        for (Param &param : effect.params)
            retime(param, at, by);
}

/* What was done to the shot, over what was done to the camera. */
void put_over(Clip &clip, const Clip &shot)
{
    for (auto it = shot.params.begin(); it != shot.params.end(); ++it) {
        const auto under = clip.params.constFind(it.key());
        if (under == clip.params.constEnd() || under->animated() || it->animated()) {
            clip.params[it.key()] = *it;
            continue;
        }
        const QString &name = it.key();
        const bool part = name == QLatin1String("scale") || name == QLatin1String("scale_x") || name == QLatin1String("opacity");
        clip.params[name] = Param(part ? under->value * it->value / 100.0 : under->value + it->value);
    }
    clip.effects += shot.effects;
    for (auto it = shot.settings.begin(); it != shot.settings.end(); ++it)
        if (it.key() != kAudioAngle)
            clip.settings[it.key()] = it.value();
    clip.enabled = clip.enabled && shot.enabled;
    clip.label = shot.label;
    if (!shot.name.isEmpty())
        clip.name = shot.name;
}

} // namespace

QString open_multicam(Project &project, const QString &media)
{
    const MediaItem *found = std::as_const(project).item(media);
    if (!found || found->kind != MediaKind::Multicam)
        return {};
    if (std::as_const(project).sequence(found->sequence))
        return found->sequence;
    MediaItem item = *found;
    const Sequence *now = std::as_const(project).active();
    Sequence q;
    q.id = new_uuid();
    q.name = item.name;
    q.width = (item.width > 0 ? item.width : now ? now->width : 1920) & ~1;
    q.height = (item.height > 0 ? item.height : now ? now->height : 1080) & ~1;
    q.rate = item.fps > 0 ? Rate::of(item.fps) : now ? now->rate : Rate{25, 1};
    QList<Track> video, audio;
    for (Angle &angle : item.angles) {
        const MediaItem *file = std::as_const(project).item(angle.media);
        if (!file)
            continue;
        /* On the first frame that is all there; what is left of the offset
         * goes to where in the file it starts, so sound stays in step. */
        Clip clip;
        clip.media = file->id;
        clip.start = std::max<qint64>(0, qint64(std::ceil(angle.offset / q.rate.seconds(1) - 1e-6)));
        clip.in = std::max(0.0, q.rate.seconds(clip.start) - angle.offset);
        clip.length = std::max<qint64>(1, q.rate.framesFloor(file->duration - clip.in + 1e-6));
        clip.link = file->video && file->audio ? project.newId() : 0;
        const auto track = [&](bool shows) {
            Track t;
            t.id = project.newId();
            t.name = angle.name;
            t.video = shows;
            t.target = (shows ? video : audio).isEmpty();
            clip.id = project.newId();
            t.clips.append(clip);
            (shows ? video : audio).append(t);
            return t.id;
        };
        angle.video = file->video ? track(true) : 0;
        angle.audio = file->audio ? track(false) : 0;
    }
    q.tracks = video + audio;
    if (video.isEmpty())
        edit::add_track(project, q, true);
    item.sequence = q.id;
    item.width = q.width;
    item.height = q.height;
    item.fps = q.rate.fps();
    for (Angle &angle : item.angles) {
        angle.media.clear();
        angle.offset = 0;
    }
    project.sequences.append(q);
    *project.item(media) = item;
    update_multicams(project);
    return q.id;
}

void update_multicams(Project &project)
{
    for (qsizetype i = 0; i < project.media.size(); ++i) {
        const MediaItem &item = std::as_const(project.media)[i];
        const Sequence *q = item.kind == MediaKind::Multicam ? std::as_const(project).sequence(item.sequence) : nullptr;
        if (!q)
            continue;
        MediaItem now = item;
        now.angles = angles_of(project, item, *q);
        now.name = q->name;
        now.width = q->width;
        now.height = q->height;
        now.fps = q->rate.fps();
        now.video = std::any_of(now.angles.begin(), now.angles.end(), [](const Angle &a) { return a.video; });
        now.audio = std::any_of(now.angles.begin(), now.angles.end(), [](const Angle &a) { return a.audio; });
        /* Of a camera whose picture is gone, the sound may still be there. */
        QList<int> to, sounds;
        bool moved = false;
        for (int n = 0; n < item.angles.size(); ++n) {
            const Angle &old = item.angles[n];
            int at = -1;
            for (int k = 0; k < now.angles.size() && at < 0; ++k)
                if (old.video ? now.angles[k].video == old.video : old.audio && now.angles[k].audio == old.audio)
                    at = k;
            int heard = at;
            for (int k = 0; k < now.angles.size() && old.audio; ++k)
                if (now.angles[k].audio == old.audio)
                    heard = k;
            to << at;
            sounds << heard;
            moved = moved || at != n || heard != n;
        }
        const auto place = [&](int angle) { return std::max(0, to.value(angle, angle)); };
        const auto sound_of = [&](int angle) { return std::max(0, sounds.value(angle, angle)); };
        if (const QString sound = now.settings.value(QStringLiteral("audio")); moved && !sound.isEmpty())
            now.settings[QStringLiteral("audio")] = QString::number(sound_of(sound.toInt()));
        if (moved)
            renumber_channels(now.settings, sounds);
        const QString id = item.id;
        if (!(now == item))
            project.media[i] = now;
        if (!moved)
            continue;
        for (Sequence &s : project.sequences)
            for (Track &track : s.tracks)
                for (Clip &clip : track.clips) {
                    if (clip.media != id)
                        continue;
                    if (clip.settings.contains(kAudioAngle))
                        clip.settings[kAudioAngle] = QString::number(sound_of(clip.settings[kAudioAngle].toInt()));
                    clip.angle = place(clip.angle);
                    renumber_channels(clip.settings, sounds);
                }
    }
}

bool names_cameras(const ChannelMap &map)
{
    return std::any_of(std::begin(map.sides), std::end(map.sides), [](const QList<ChannelRef> &side) {
        return std::any_of(side.begin(), side.end(), [](const ChannelRef &ref) { return ref.stream >= kCameraStreams; });
    });
}

QMap<int, ChannelMap> channels_by_camera(const ChannelMap &map, int heard)
{
    QMap<int, ChannelMap> by;
    for (int side = 0; side < 2; ++side)
        for (const ChannelRef &ref : map.sides[side]) {
            ChannelMap &of = by[ref.stream >= kCameraStreams ? ref.stream / kCameraStreams - 1 : heard];
            of.set = true;
            if (const ChannelRef own{ref.stream % kCameraStreams, ref.channel}; !of.sides[side].contains(own))
                of.sides[side].append(own);
        }
    return by;
}

int angle_of(const Clip &clip, bool video)
{
    return video ? clip.angle : clip.settings.value(kAudioAngle, QString::number(clip.angle)).toInt();
}

bool angle_has(const Project &project, const MediaItem &multicam, int angle, bool video)
{
    if (angle < 0 || angle >= multicam.angles.size())
        return false;
    const Angle &of = multicam.angles[angle];
    if (!multicam.sequence.isEmpty())
        return video ? of.video : of.audio;
    const MediaItem *file = project.item(of.media);
    return file && (video ? file->video : file->audio);
}

AngleAt angle_at(const Project &project, const MediaItem &multicam, int angle, double seconds, bool video)
{
    if (!angle_has(project, multicam, angle, video))
        return {};
    const Angle &of = multicam.angles[angle];
    if (multicam.sequence.isEmpty())
        return {project.item(of.media), seconds - of.offset, 1, true};
    const Sequence *q = project.sequence(multicam.sequence);
    const Track *track = q ? q->track(video ? of.video : of.audio) : nullptr;
    if (!track)
        return {};
    const double frame = seconds / q->rate.seconds(1);
    const qint64 at = qint64(std::floor(frame + 1e-6));
    const Clip *clip = track->clipAt(at);
    if (!clip || !clip->enabled)
        return {};
    const bool passing = std::any_of(track->transitions.begin(), track->transitions.end(),
                                     [&](const Transition &x) { return at >= x.start() && at < x.end(); });
    const MediaItem *media = project.item(clip->media);
    return {media, clip->mediaTime(frame, q->rate), clip->speed,
            media && media->kind == MediaKind::File && !passing && clip->params.isEmpty() && clip->effects.isEmpty() &&
                clip->settings.isEmpty()};
}

int flatten_multicams(Project &project, Sequence &sequence, const edit::Ids &only)
{
    int count = 0;
    /* Sound of several cameras: first a shot for each, under one another. */
    edit::Ids chosen = only;
    QList<std::pair<qint64, Clip>> several;
    for (Track &track : sequence.tracks)
        for (Clip &shot : track.clips) {
            const MediaItem *item = track.video ? nullptr : std::as_const(project).item(shot.media);
            if (!item || item->kind != MediaKind::Multicam || (!only.isEmpty() && !only.contains(shot.id)))
                continue;
            ChannelMap map = channel_map(shot.settings.value(kChannels));
            if (!map.set)
                map = channel_map(item->settings.value(kChannels));
            if (!names_cameras(map))
                continue;
            const Clip like = shot;
            bool first = true;
            const QMap<int, ChannelMap> by = channels_by_camera(map, angle_of(shot, false));
            for (auto it = by.begin(); it != by.end(); ++it) {
                if (!angle_has(project, *item, it.key(), false))
                    continue;
                Clip one = like;
                one.settings[kAudioAngle] = QString::number(it.key());
                one.settings[kChannels] = channel_text(*it);
                if (first) {
                    shot = one;
                } else {
                    one.id = project.newId();
                    for (Effect &effect : one.effects)
                        effect.id = project.newId();
                    several.append({track.id, one});
                }
                first = false;
            }
        }
    for (const auto &[under, clip] : several) {
        const qint64 row = edit::free_row_after(project, sequence, under, clip.start, clip.end());
        edit::place(project, sequence, {{row, clip}}, false);
        if (!chosen.isEmpty())
            chosen.insert(clip.id);
    }
    /* Picture and sound that were linked in the camera's timeline stay so. */
    QMap<std::pair<qint64, qint64>, qint64> links;
    for (Track &track : sequence.tracks) {
        QList<Clip> clips;
        QList<Transition> added;
        for (const Clip &shot : std::as_const(track.clips)) {
            const MediaItem *item = std::as_const(project).item(shot.media);
            const int angle = angle_of(shot, track.video);
            if (!item || item->kind != MediaKind::Multicam || (!chosen.isEmpty() && !chosen.contains(shot.id)) ||
                !angle_has(project, *item, angle, track.video)) {
                clips.append(shot);
                continue;
            }
            ++count;
            const Angle of = item->angles[angle];
            if (item->sequence.isEmpty()) {
                Clip clip = shot;
                clip.in -= of.offset;
                clip.media = of.media;
                clip.settings.remove(kAudioAngle);
                clip.angle = 0;
                retime(clip, -of.offset, 1);
                clips.append(clip);
                continue;
            }
            const Sequence q = *std::as_const(project).sequence(item->sequence);
            const Track *camera = q.track(track.video ? of.video : of.audio);
            const double step = sequence.rate.seconds(1) * std::max(1e-6, shot.speed) * (shot.reverse ? -1 : 1);
            const auto frame_of = [&](qint64 inner) {
                return shot.start + qint64(std::llround((q.rate.seconds(inner) - shot.in) / step));
            };
            QMap<qint64, qint64> pieces;
            QList<Clip> made;
            for (const Clip &inside : camera->clips) {
                qint64 from = frame_of(inside.start), to = frame_of(inside.end());
                if (shot.reverse)
                    std::swap(from, to);
                from = std::max(from, shot.start);
                to = std::min(to, shot.end());
                if (from >= to)
                    continue;
                /* Seconds of the file at a second of the multicam clip. */
                const double by = (inside.reverse ? -1 : 1) * inside.speed;
                const double at = inside.in - by * q.rate.seconds(inside.start);
                Clip over = shot;
                retime(over, at, by);
                Clip clip = inside;
                clip.id = project.newId();
                clip.start = from;
                clip.length = to - from;
                clip.in = std::max(0.0, at + by * shot.mediaTime(double(from), sequence.rate));
                clip.speed = inside.speed * shot.speed;
                clip.reverse = inside.reverse != shot.reverse;
                clip.angle = inside.angle;
                put_over(clip, over);
                for (Effect &effect : clip.effects)
                    effect.id = project.newId();
                if (inside.link && shot.link) {
                    qint64 &link = links[{shot.link, inside.link}];
                    if (!link)
                        link = project.newId();
                    clip.link = link;
                } else {
                    clip.link = 0;
                }
                pieces[inside.id] = clip.id;
                made.append(clip);
            }
            std::sort(made.begin(), made.end(), [](const Clip &a, const Clip &b) { return a.start < b.start; });
            if (!shot.reverse)
                for (const Transition &x : camera->transitions) {
                    if ((x.left && !pieces.contains(x.left)) || (x.right && !pieces.contains(x.right)))
                        continue;
                    Transition own = x;
                    own.id = project.newId();
                    own.left = pieces.value(x.left);
                    own.right = pieces.value(x.right);
                    own.at = frame_of(x.at);
                    own.before = own.at - frame_of(x.start());
                    own.after = frame_of(x.end()) - own.at;
                    added.append(own);
                }
            /* A transition to or from the shot is one to its first or last. */
            for (Transition &x : track.transitions) {
                if (x.left == shot.id)
                    x.left = made.isEmpty() ? 0 : made.last().id;
                if (x.right == shot.id)
                    x.right = made.isEmpty() ? 0 : made.first().id;
            }
            clips += made;
        }
        if (!(clips == track.clips)) {
            track.clips = clips;
            track.transitions += added;
        }
    }
    if (count)
        edit::settle(sequence);
    return count;
}

} // namespace flux::vision
