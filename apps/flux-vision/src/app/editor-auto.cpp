/* Several cameras, and edits the program makes by itself. */

#include "editor.h"

#include "flux-render/sets.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>

namespace flux::vision {

/* ---- the cameras under the playhead ---- */

void Editor::updateMulticam()
{
    QVariantMap now;
    const Sequence *s = active();
    const Clip *clip = nullptr;
    const MediaItem *item = nullptr;
    if (s)
        for (qsizetype i = s->tracks.size(); i-- > 0 && !clip;)
            if (const Track &track = s->tracks[i]; track.video && !track.hidden)
                if (const Clip *c = track.clipAt(m_position))
                    if (const MediaItem *of = m_project.item(c->media); of && of->kind == MediaKind::Multicam) {
                        clip = c;
                        item = of;
                    }
    /* In the timeline of a multicam clip: its own cameras, none of them shown. */
    const MediaItem *own = clip || !s ? nullptr : multicamOf(s->id);
    if (own)
        item = own;
    if (item) {
        QVariantList angles;
        for (const Angle &angle : item->angles)
            angles.append(angle.name);
        now = {{QStringLiteral("media"), item->id},
               {QStringLiteral("angle"), own ? -1 : clip->angle},
               {QStringLiteral("angles"), angles},
               {QStringLiteral("columns"), Renderer::gridColumns(int(angles.size()))}};
        if (m_multicamView) {
            const int columns = Renderer::gridColumns(int(angles.size())), rows = (int(angles.size()) + columns - 1) / columns;
            const int cell = columns > 2 ? 480 : 640;
            m_player->setSize(Player::Cameras, cell * columns, cell * 9 / 16 * std::max(1, rows));
            /* seconds of the media = (seconds of the sequence - offset) * rate */
            const double rate = own ? 1 : (clip->reverse ? -1 : 1) * clip->speed;
            m_player->setCamerasClock(own ? 0 : s->rate.seconds(clip->start) - clip->in / rate, rate);
            m_player->setCameras(item->id);
            if (!playing())
                m_player->seekCameras(own ? s->rate.seconds(m_position) : clip->mediaTime(double(m_position), s->rate));
        }
    }
    if (!item || !m_multicamView)
        m_player->setCameras({});
    if (now != m_multicamNow) {
        m_multicamNow = now;
        emit multicamChanged();
    }
}

QVariantMap Editor::multicam() const { return m_multicamNow; }

void Editor::setMulticamView(bool on)
{
    if (m_multicamView == on)
        return;
    m_multicamView = on;
    updateMulticam();
    emit multicamChanged();
}

/* While it plays, a cut there; standing, the camera of the clip there. */
void Editor::switchAngle(int angle, bool cut)
{
    const Sequence *s = active();
    if (const MediaItem *own = multicamOf(s->id); own && angle >= 0 && angle < own->angles.size()) {
        /* Its cameras are its tracks: what is there of this one. */
        const Track *track = s->track(own->angles[angle].video);
        if (const Clip *there = track ? track->clipAt(m_position) : nullptr)
            select({there->id});
        return;
    }
    qint64 id = 0, on = 0;
    for (qsizetype i = s->tracks.size(); i-- > 0 && !id;)
        if (const Track &track = s->tracks[i]; track.video && !track.hidden && !track.locked)
            if (const Clip *c = track.clipAt(m_position))
                if (const MediaItem *item = std::as_const(m_project).item(c->media);
                    item && item->kind == MediaKind::Multicam && angle >= 0 && angle < item->angles.size() && c->angle != angle) {
                    id = c->id;
                    on = track.id;
                }
    if (!id)
        return;
    const bool live = playing();
    const qint64 at = m_position;
    change(tr("Camera %1").arg(angle + 1), [&](Project &project, Sequence &q) {
        if (live || cut)
            edit::razor(project, q, at, {id});
        const Clip *there = std::as_const(q).track(on)->clipAt(at);
        if (Clip *clip = there ? q.clip(there->id) : nullptr)
            clip->angle = angle;
    }, live ? QStringLiteral("live cameras") : QString());
}

/* ---- lining up recordings ---- */

void Editor::makeMulticam(const QStringList &media, const QString &how, const QString &name, bool sequence)
{
    QList<MediaItem> items;
    for (const QString &id : media)
        if (const MediaItem *item = std::as_const(m_project).item(id); item && item->kind == MediaKind::File && (item->video || item->audio))
            items.append(*item);
    if (items.size() < 2) {
        complain(tr("Choose at least two recordings in the project."));
        return;
    }
    work(tr("Synchronising…"), [this, items, how, name, sequence, sounds = m_sounds](Task &task) -> Finish {
        std::vector<double> at(std::size_t(items.size()), 0);
        QStringList unsure;
        if (how == QLatin1String("audio")) {
            /* Against the longest, which has the best chance to overlap all. */
            int main = 0;
            for (int i = 1; i < items.size(); ++i)
                if (items[i].audio && (!items[main].audio || items[i].duration > items[main].duration))
                    main = i;
            const SoundPtr reference = sounds->wait(items[main].path);
            for (int i = 0; i < items.size() && !task.stop; ++i) {
                task.progress = double(i) / double(items.size());
                if (i == main)
                    continue;
                const SoundPtr sound = items[i].audio ? sounds->wait(items[i].path) : nullptr;
                const Alignment found = reference && sound ? align(*reference, *sound, &task.stop) : Alignment{};
                at[std::size_t(i)] = found.offset;
                if (found.confidence < kSure)
                    unsure << items[i].name;
            }
        } else if (how == QLatin1String("timecode")) {
            for (int i = 0; i < items.size(); ++i) {
                at[std::size_t(i)] = std::max(0.0, items[i].start);
                if (items[i].start < 0)
                    unsure << items[i].name;
            }
        } else if (how == QLatin1String("in")) {
            for (int i = 0; i < items.size(); ++i)
                at[std::size_t(i)] = -std::max(0.0, items[i].in);
        }
        const double first = *std::min_element(at.begin(), at.end());
        MediaItem multicam;
        multicam.kind = MediaKind::Multicam;
        multicam.name = name.trimmed().isEmpty() ? tr("Multicam") : name;
        multicam.id = new_uuid();
        for (int i = 0; i < items.size(); ++i) {
            const MediaItem &item = items[i];
            /* Sound alone is heard, not looked at: it goes last. */
            multicam.angles.append({item.id, QFileInfo(item.name).completeBaseName(), at[std::size_t(i)] - first});
            multicam.video = multicam.video || item.video;
            multicam.audio = multicam.audio || item.audio;
            if (item.video && item.width > multicam.width) {
                multicam.width = item.width;
                multicam.height = item.height;
                multicam.fps = item.fps;
            }
        }
        std::stable_sort(multicam.angles.begin(), multicam.angles.end(), [&](const Angle &a, const Angle &b) {
            const auto shows = [&](const Angle &angle) {
                return std::any_of(items.begin(), items.end(), [&](const MediaItem &i) { return i.id == angle.media && i.video; });
            };
            return shows(a) && !shows(b);
        });
        /* A recorder's sound is better than a camera's. */
        for (int i = 0; i < multicam.angles.size(); ++i)
            for (const MediaItem &item : items)
                if (item.id == multicam.angles[i].media && item.audio &&
                    (!multicam.settings.contains(QStringLiteral("audio")) || !item.video))
                    multicam.settings[QStringLiteral("audio")] = QString::number(i);
        return [this, multicam, unsure, sequence]() mutable {
            change(tr("Multicam clip"), [&](Project &project, Sequence &) { addItem(project, multicam); });
            emit showMedia(multicam.id);
            if (sequence)
                newSequenceFrom({multicam.id});
            if (!unsure.isEmpty())
                complain(tr("Not sure where these belong: %1. Check them, or synchronise by another way.").arg(unsure.join(QStringLiteral(", "))));
            else
                inform(tr("Synchronised."));
        };
    });
}

void Editor::syncSelected()
{
    struct One {
        qint64 clip;
        MediaItem item;
        double in;
        qint64 start;
    };
    QList<One> all;
    QSet<qint64> links;
    const Sequence *s = active();
    for (const Track &track : s->tracks)
        for (const Clip &clip : track.clips) {
            const MediaItem *item = m_selection.contains(clip.id) ? std::as_const(m_project).item(clip.media) : nullptr;
            if (!item || item->kind != MediaKind::File || !item->audio || (clip.link && links.contains(clip.link)))
                continue;
            links.insert(clip.link);
            all.append({clip.id, *item, clip.in, clip.start});
        }
    if (all.size() < 2) {
        complain(tr("Choose at least two clips with sound in the timeline."));
        return;
    }
    const Rate rate = s->rate;
    work(tr("Synchronising…"), [this, all, rate, sounds = m_sounds](Task &task) -> Finish {
        QHash<qint64, qint64> to;
        QStringList unsure;
        const SoundPtr reference = sounds->wait(all.first().item.path);
        const double zero = rate.seconds(all.first().start) - all.first().in; /* the first file's start, on the sequence */
        for (int i = 1; i < all.size() && reference && !task.stop; ++i) {
            task.progress = double(i) / double(all.size());
            const SoundPtr sound = sounds->wait(all[i].item.path);
            const Alignment found = sound ? align(*reference, *sound, &task.stop) : Alignment{};
            if (found.confidence < kSure)
                unsure << all[i].item.name;
            else
                to[all[i].clip] = rate.frames(zero + found.offset + all[i].in);
        }
        return [this, to, unsure] {
            change(tr("Synchronise"), [&](Project &project, Sequence &q) {
                qint64 least = 0;
                for (const qint64 at : to)
                    least = std::min(least, at);
                if (least < 0) {
                    /* Room at the start for what began earlier. */
                    edit::Ids tracks;
                    for (const Track &track : std::as_const(q.tracks))
                        tracks.insert(track.id);
                    edit::open_gap(project, q, 0, -least, tracks);
                }
                for (auto it = to.begin(); it != to.end(); ++it)
                    if (const Clip *clip = std::as_const(q).clip(it.key()))
                        edit::move(project, q, edit::linked(q, {it.key()}), it.value() - least - clip->start, 0, 0, false);
            });
            if (unsure.isEmpty())
                inform(tr("Synchronised."));
            else
                complain(tr("These did not match by their sound and were left where they are: %1").arg(unsure.join(QStringLiteral(", "))));
        };
    });
}

/* ---- the sound of a part of a sequence ---- */

std::vector<float> Editor::trackLevels(const Project &given, const QString &sequence, const edit::Ids &tracks, qint64 from,
                                       qint64 to, const std::shared_ptr<AudioCache> &sounds, const AudioMix::TitleSound &titles,
                                       std::vector<float> *samples, Task &task)
{
    Project project = given;
    Sequence *s = project.sequence(sequence);
    if (!s)
        return {};
    if (!tracks.isEmpty())
        for (Track &track : s->tracks) {
            track.solo = false;
            track.mute = !tracks.contains(track.id);
        }
    AudioMix mix(sounds, true);
    mix.setTitleSound(titles);
    const int step = int(std::lround(kLevelStep * kSampleRate));
    const std::int64_t first = std::llround(s->rate.seconds(from) * kSampleRate),
                       count = std::llround(s->rate.seconds(to - from) * kSampleRate);
    std::vector<float> levels, block(std::size_t(step) * 2);
    for (std::int64_t at = 0; at < count && !task.stop; at += step) {
        mix.mix(project, sequence, first + at, step, block.data(), true);
        double energy = 0;
        for (int i = 0; i < step; ++i) {
            const double v = 0.5 * (block[std::size_t(i) * 2] + block[std::size_t(i) * 2 + 1]);
            energy += v * v;
        }
        levels.push_back(float(std::max(-100.0, 10 * std::log10(energy / step + 1e-10))));
        if (samples)
            samples->insert(samples->end(), block.begin(), block.end());
    }
    return levels;
}

/* ---- cameras chosen by themselves ---- */

QVariantMap Editor::autoCamerasInfo() const
{
    const Sequence *s = active();
    const Track *track = nullptr;
    const Clip *clip = primary(&track);
    const auto works = [&](const Clip *c) {
        const MediaItem *item = c ? m_project.item(c->media) : nullptr;
        return item && (item->kind == MediaKind::Multicam || item->kind == MediaKind::VirtualSet ||
                        (item->kind == MediaKind::Title && item->settings.value(QStringLiteral("cameras")).size() > 2));
    };
    if (!clip || !track->video || !works(clip)) {
        clip = nullptr;
        for (qsizetype i = s->tracks.size(); i-- > 0 && !clip;)
            if (s->tracks[i].video && works(s->tracks[i].clipAt(m_position)))
                clip = s->tracks[i].clipAt(m_position);
    }
    if (!clip)
        return {{QStringLiteral("problem"),
                 tr("Choose a multicam clip, a virtual set or a graphic with cameras in the timeline, or put the playhead on one.")}};
    const MediaItem *item = m_project.item(clip->media);
    QVariantList cameras, mics;
    if (item->kind == MediaKind::Multicam) {
        for (int i = 0; i < item->angles.size(); ++i) {
            if (angle_has(m_project, *item, i, true))
                cameras.append(QVariantMap{{QStringLiteral("id"), QString::number(i)}, {QStringLiteral("label"), item->angles[i].name}});
            if (angle_has(m_project, *item, i, false))
                mics.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("angle:%1").arg(i)},
                                        {QStringLiteral("label"), tr("Sound of %1").arg(item->angles[i].name)}});
        }
    } else if (item->kind == MediaKind::VirtualSet) {
        for (const auto &set : render::builtin_sets())
            if (set.id == item->settings.value(QStringLiteral("set")).toStdString())
                for (const auto &camera : set.cameras)
                    cameras.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(camera.id)},
                                               {QStringLiteral("label"), QString::fromStdString(camera.name)}});
    } else {
        for (const QJsonValue &v : QJsonDocument::fromJson(item->settings.value(QStringLiteral("cameras")).toUtf8()).array())
            cameras.append(QVariantMap{{QStringLiteral("id"), v[QLatin1String("id")].toString()},
                                       {QStringLiteral("label"), v[QLatin1String("name")].toString()}});
    }
    for (const Track &t : s->tracks)
        if (!t.video && !t.clips.isEmpty())
            mics.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("track:%1").arg(t.id)},
                                    {QStringLiteral("label"), tr("Track %1").arg(t.name)}});
    return {{QStringLiteral("clip"), clip->id},
            {QStringLiteral("name"), item->name},
            {QStringLiteral("multicam"), item->kind == MediaKind::Multicam},
            {QStringLiteral("cameras"), cameras},
            {QStringLiteral("mics"), mics},
            {QStringLiteral("length"), s->rate.seconds(clip->length)}};
}

/* options: by ("speaker", "music", "pace"), shortest, longest, reaction,
 * beats, seed, music (a mic's id), speakers [{ mic, cameras: [ids] }], wide [ids]. */
void Editor::autoCameras(const QVariantMap &options)
{
    const QVariantMap info = autoCamerasInfo();
    if (info.contains(QStringLiteral("problem"))) {
        complain(info.value(QStringLiteral("problem")).toString());
        return;
    }
    const Sequence *s = active();
    const Clip clip = *s->clip(info.value(QStringLiteral("clip")).toLongLong());
    const MediaItem item = *std::as_const(m_project).item(clip.media);
    /* The plan's angles are places in this list. */
    QStringList cameras;
    for (const QVariant &c : info.value(QStringLiteral("cameras")).toList())
        cameras << c.toMap().value(QStringLiteral("id")).toString();
    const auto places = [&](const QVariant &ids) {
        std::vector<int> list;
        for (const QVariant &id : ids.toList())
            if (const int at = int(cameras.indexOf(id.toString())); at >= 0)
                list.push_back(at);
        return list;
    };
    CameraPlan plan;
    const QString by = options.value(QStringLiteral("by")).toString();
    plan.by = by == QLatin1String("music") ? CameraPlan::By::Music : by == QLatin1String("pace") ? CameraPlan::By::Pace : CameraPlan::By::Speaker;
    plan.shortest = options.value(QStringLiteral("shortest"), 2.5).toDouble();
    plan.longest = std::max(plan.shortest, options.value(QStringLiteral("longest"), 14).toDouble());
    plan.reaction = options.value(QStringLiteral("reaction"), 0.25).toDouble();
    plan.beatsEach = std::max(1, options.value(QStringLiteral("beats"), 4).toInt());
    plan.seed = options.value(QStringLiteral("seed"), 1).toUInt();
    plan.angles = int(cameras.size());
    plan.wide = places(options.value(QStringLiteral("wide")));
    QStringList mics;
    if (plan.by == CameraPlan::By::Speaker) {
        for (const QVariant &speaker : options.value(QStringLiteral("speakers")).toList()) {
            const QVariantMap map = speaker.toMap();
            const std::vector<int> shows = places(map.value(QStringLiteral("cameras")));
            const QString mic = map.value(QStringLiteral("mic")).toString();
            if (shows.empty() || mic.isEmpty())
                continue;
            plan.shows.push_back(shows);
            mics << mic;
        }
        if (plan.shows.empty()) {
            complain(tr("Say which camera shows each speaker, and which sound is theirs."));
            return;
        }
    }
    const QString music = options.value(QStringLiteral("music")).toString();
    if (plan.angles < 2) {
        complain(tr("There is only one camera."));
        return;
    }
    const double length = s->rate.seconds(clip.length);
    work(tr("Choosing cameras…"), [this, plan, mics, music, clip, item, length, cameras, project = m_project, id = s->id, sounds = m_sounds,
                                    titles = m_titleSound](Task &task) -> Finish {
        const auto listen = [&](const QString &mic, std::vector<float> *samples) -> std::vector<float> {
            if (mic.startsWith(QLatin1String("track:")))
                return trackLevels(project, id, {mic.mid(6).toLongLong()}, clip.start, clip.end(), sounds, titles, samples, task);
            if (mic.startsWith(QLatin1String("angle:"))) {
                const int of = mic.mid(6).toInt();
                if (!item.sequence.isEmpty()) {
                    /* As it is heard: that camera alone, all along. */
                    Project alone = project;
                    Track track;
                    track.id = 1;
                    track.video = false;
                    Clip heard = clip;
                    heard.effects.clear();
                    heard.params.clear();
                    heard.settings[QStringLiteral("audio_angle")] = QString::number(of);
                    track.clips = {heard};
                    alone.sequence(id)->tracks = {track};
                    return trackLevels(alone, id, {}, clip.start, clip.end(), sounds, titles, samples, task);
                }
                const Angle angle = item.angles.value(of);
                const MediaItem *file = project.item(angle.media);
                const SoundPtr sound = file ? sounds->wait(file->path) : nullptr;
                if (!sound)
                    return {};
                /* Cameras are cut on the clip's own clock; its speed is rarely
                 * not 1, and then the levels are stretched with it. */
                std::vector<float> all = levels(*sound, clip.in - angle.offset, length * clip.speed);
                if (clip.speed == 1)
                    return all;
                std::vector<float> fitted(std::size_t(std::ceil(length / kLevelStep)), -100.0f);
                for (std::size_t i = 0; i < fitted.size(); ++i)
                    if (const std::size_t at = std::size_t(double(i) * clip.speed); at < all.size())
                        fitted[i] = all[at];
                return fitted;
            }
            return trackLevels(project, id, {}, clip.start, clip.end(), sounds, titles, samples, task);
        };
        std::vector<std::vector<bool>> speakers;
        std::vector<float> level;
        Beats found;
        if (plan.by == CameraPlan::By::Speaker) {
            std::vector<std::vector<float>> heard;
            for (int i = 0; i < mics.size() && !task.stop; ++i) {
                heard.push_back(listen(mics[i], nullptr));
                task.progress = double(i + 1) / double(mics.size() + 1);
            }
            speakers = speaking(heard);
        } else if (plan.by == CameraPlan::By::Music) {
            const Angle angle = music.startsWith(QLatin1String("angle:")) ? item.angles.value(music.mid(6).toInt()) : Angle{};
            if (const MediaItem *file = angle.media.isEmpty() ? nullptr : project.item(angle.media)) {
                if (const SoundPtr sound = sounds->wait(file->path))
                    found = beats(*sound, clip.in - angle.offset, length, &task.stop);
            } else if (angle.audio) {
                const Rate rate = project.sequence(item.sequence)->rate;
                found = beatsOf(project, item.sequence, QStringLiteral("track:%1").arg(angle.audio), rate.frames(clip.in),
                                rate.frames(clip.in + length), sounds, task);
            } else {
                found = beatsOf(project, id, music, clip.start, clip.end(), sounds, task);
            }
        } else {
            level = listen(music, nullptr);
        }
        const std::vector<Pick> picks = task.stop ? std::vector<Pick>{} : plan_cameras(plan, length, speakers, level, found);
        return [this, picks, cameras, clip, noBeats = plan.by == CameraPlan::By::Music && found.times.empty()] {
            if (noBeats) {
                complain(tr("No beat was found in that sound."));
                return;
            }
            const MediaItem *now = std::as_const(m_project).item(clip.media);
            if (!now || !active()->clip(clip.id))
                return;
            edit::Ids made;
            change(tr("Automatic cameras"), [&](Project &project, Sequence &q) {
                if (now->kind == MediaKind::Multicam) {
                    std::vector<Pick> angles = picks;
                    for (Pick &pick : angles)
                        pick.angle = cameras.value(pick.angle).toInt();
                    made = apply_cameras(project, q, clip.id, angles);
                } else {
                    made = apply_cameras(project, q, clip.id, picks, cameras);
                }
            });
            select(made);
            inform(tr("%n cut(s). Undo brings the clip back as it was.", nullptr, std::max(0, int(picks.size()) - 1)));
        };
    });
}

Beats Editor::beatsOf(const Project &project, const QString &sequence, const QString &mic, qint64 from, qint64 to,
                      const std::shared_ptr<AudioCache> &sounds, Task &task)
{
    /* Of a track: the file of its longest clip there says where they are. */
    const Sequence *s = project.sequence(sequence);
    const Track *track = s ? s->track(mic.mid(6).toLongLong()) : nullptr;
    Beats all;
    if (!track)
        return all;
    for (const Clip &clip : track->clips) {
        const MediaItem *item = project.item(clip.media);
        if (clip.end() <= from || clip.start >= to || !item || item->kind != MediaKind::File || clip.reverse)
            continue;
        const SoundPtr sound = sounds->wait(item->path);
        if (!sound)
            continue;
        const Beats own = beats(*sound, clip.in, s->rate.seconds(clip.length) * clip.speed, &task.stop);
        const double at = s->rate.seconds(clip.start - from);
        for (std::size_t i = 0; i < own.times.size(); ++i)
            if (const double t = at + own.times[i] / clip.speed; t >= 0 && t < s->rate.seconds(to - from)) {
                all.times.push_back(t);
                all.strength.push_back(own.strength[i]);
            }
        if (own.tempo > 0)
            all.tempo = own.tempo * clip.speed;
    }
    return all;
}

void Editor::flatten()
{
    int count = 0;
    change(tr("Flatten multicam"), [&](Project &project, Sequence &s) { count = flatten_multicams(project, s, m_selection); });
    if (!count)
        complain(tr("There is no multicam clip here."));
}

/* ---- silence ---- */

/* options: least (seconds), margin (seconds), below (dB, 0: by itself), selected. */
void Editor::removeSilence(const QVariantMap &options)
{
    const Sequence *s = active();
    qint64 from = 0, to = s->length();
    edit::Ids tracks;
    if (options.value(QStringLiteral("selected")).toBool() && !m_selection.isEmpty()) {
        from = edit::kEndless;
        to = 0;
        for (const Track &track : s->tracks)
            for (const Clip &clip : track.clips)
                if (m_selection.contains(clip.id)) {
                    from = std::min(from, clip.start);
                    to = std::max(to, clip.end());
                    if (!track.video)
                        tracks.insert(track.id);
                }
    }
    if (to <= from)
        return;
    const double least = options.value(QStringLiteral("least"), 0.6).toDouble(), margin = options.value(QStringLiteral("margin"), 0.15).toDouble(),
                 below = options.value(QStringLiteral("below"), 0).toDouble();
    work(tr("Listening for silence…"), [this, from, to, tracks, least, margin, below, project = m_project, id = s->id, sounds = m_sounds,
                                         titles = m_titleSound](Task &task) -> Finish {
        std::vector<Span> spans = quiet(trackLevels(project, id, tracks, from, to, sounds, titles, nullptr, task), least, margin, below);
        const double at = project.sequence(id)->rate.seconds(from);
        for (Span &span : spans) {
            span.start += at;
            span.end += at;
        }
        return [this, spans, id] {
            if (active()->id != id)
                return;
            const qint64 was = active()->length();
            change(tr("Remove silence"), [&](Project &p, Sequence &q) { remove_quiet(p, q, spans); });
            inform(spans.empty() ? tr("There is no silence that long.")
                                 : tr("%n silent part(s) removed, %1 in all.", nullptr, int(spans.size())).arg(timecodeOf(was - active()->length())));
        };
    });
}

/* ---- a montage of clips to music ---- */

/* options: length (seconds; 0: the music's), fast (0..1), seed, own (keeps the
 * clips' sound, lowered), dissolves. */
void Editor::autoMontage(const QStringList &media, const QString &music, const QVariantMap &options)
{
    QList<MediaItem> items;
    for (const QString &id : media)
        if (const MediaItem *item = std::as_const(m_project).item(id);
            item && item->video && id != music && (item->kind == MediaKind::File || item->kind == MediaKind::Image))
            items.append(*item);
    const MediaItem *song = std::as_const(m_project).item(music);
    if (items.isEmpty()) {
        complain(tr("Choose the clips and photos for the montage in the project."));
        return;
    }
    work(tr("Making a montage…"), [this, items, song = song ? *song : MediaItem{}, options, sounds = m_sounds](Task &task) -> Finish {
        std::vector<Source> sources;
        for (int i = 0; i < items.size() && !task.stop; ++i) {
            Source source;
            source.media = items[i].id;
            source.duration = items[i].duration;
            source.still = items[i].still();
            if (!source.still)
                source.look = look(items[i].path, items[i].duration, &task.stop);
            sources.push_back(std::move(source));
            task.progress = 0.9 * double(i + 1) / double(items.size());
        }
        Beats found;
        double length = options.value(QStringLiteral("length")).toDouble();
        const double start = std::max(0.0, song.in);
        if (!song.id.isEmpty()) {
            const SoundPtr sound = sounds->wait(song.path);
            const double rest = (song.out > start ? song.out : song.duration) - start;
            length = length > 0 ? std::min(length, rest) : rest;
            if (sound)
                found = beats(*sound, start, length, &task.stop);
        }
        if (length <= 0)
            length = 60;
        const std::vector<MontageShot> shots =
            task.stop ? std::vector<MontageShot>{}
                      : plan_montage(sources, found, length, options.value(QStringLiteral("fast"), 0.5).toDouble(),
                                     options.value(QStringLiteral("seed"), 1).toUInt());
        return [this, shots, song, start, length, items, options] {
            const Sequence *like = active();
            const int width = like->width, height = like->height;
            const Rate rate = like->rate;
            const bool own = options.value(QStringLiteral("own")).toBool(), dissolves = options.value(QStringLiteral("dissolves")).toBool();
            change(tr("Automatic montage"), [&](Project &project, Sequence &) {
                Sequence s = edit::make_sequence(project, tr("Montage"), width, height, rate, 2, 2);
                QList<edit::Placed> placed;
                double at = 0;
                for (const MontageShot &shot : shots) {
                    const auto item = std::find_if(items.begin(), items.end(), [&](const MediaItem &i) { return i.id == shot.media; });
                    Clip clip;
                    clip.media = shot.media;
                    clip.start = rate.frames(at);
                    clip.length = std::max<qint64>(1, rate.frames(at + shot.length) - clip.start);
                    clip.in = shot.in;
                    clip.id = project.newId();
                    if (item != items.end() && item->width > 0 && item->height > 0) {
                        /* It fills the picture, whatever its shape. */
                        const double a = double(width) / item->width, b = double(height) / item->height;
                        const double fill = 100 * std::max(a, b) / std::min(a, b);
                        if (item->still()) {
                            /* A photo drifts closer, slowly. */
                            Param scale(fill);
                            scale.addKey(clip.in, fill, Ease::Linear);
                            scale.addKey(clip.in + shot.length, fill * 1.08, Ease::Linear);
                            clip.params[QStringLiteral("scale")] = scale;
                        } else if (fill > 100.5) {
                            clip.params[QStringLiteral("scale")] = Param(fill);
                        }
                    }
                    if (own && item != items.end() && item->audio) {
                        Clip sound = clip;
                        clip.link = sound.link = project.newId();
                        sound.id = project.newId();
                        sound.params.clear();
                        if (!song.id.isEmpty())
                            sound.params[QStringLiteral("volume")] = Param(-18);
                        placed.append({s.tracks[2].id, sound});
                    }
                    placed.append({s.tracks[0].id, clip});
                    at += shot.length;
                }
                if (!song.id.isEmpty()) {
                    Clip clip;
                    clip.id = project.newId();
                    clip.media = song.id;
                    clip.length = std::max<qint64>(1, rate.frames(std::min(length, at)));
                    clip.in = start;
                    placed.append({s.tracks[3].id, clip});
                }
                edit::place(project, s, placed, false);
                const qint64 end = s.length();
                if (dissolves) {
                    QList<qint64> cuts;
                    for (const Clip &clip : std::as_const(s.tracks)[0].clips)
                        if (clip.start > 0)
                            cuts.append(clip.start);
                    for (const qint64 cut : cuts)
                        edit::add_transition(project, s, s.tracks[0].id, cut, QStringLiteral("dissolve"), rate.frames(0.32), 0, 1);
                }
                edit::add_transition(project, s, s.tracks[0].id, end, QStringLiteral("dip"), rate.frames(1), -1, 2);
                edit::add_transition(project, s, s.tracks[3].id, end, QStringLiteral("constant_power"), rate.frames(2), -1, 2);
                const QString id = s.id;
                addSequence(project, std::move(s));
                project.current = id;
            });
            seek(0);
            inform(tr("%n shot(s) in a new sequence.", nullptr, int(shots.size())));
        };
    });
}

/* Markers on the beats of the chosen sound. */
void Editor::markBeats()
{
    const Sequence *s = active();
    const Clip *clip = nullptr;
    for (const Track &track : s->tracks)
        for (const Clip &c : track.clips)
            if (!track.video && m_selection.contains(c.id) && !clip)
                clip = &c;
    const MediaItem *item = clip ? std::as_const(m_project).item(clip->media) : nullptr;
    if (!item || item->kind != MediaKind::File) {
        complain(tr("Choose a clip with music in the timeline."));
        return;
    }
    work(tr("Finding the beats…"), [this, c = *clip, path = item->path, rate = s->rate, sounds = m_sounds](Task &task) -> Finish {
        const SoundPtr sound = sounds->wait(path);
        const Beats found = sound ? beats(*sound, c.in, rate.seconds(c.length) * c.speed, &task.stop) : Beats{};
        return [this, found, c, rate] {
            if (found.times.empty()) {
                complain(tr("No beat was found in that sound."));
                return;
            }
            change(tr("Mark the beats"), [&](Project &project, Sequence &q) {
                for (const double t : found.times) {
                    Marker marker;
                    marker.id = project.newId();
                    marker.frame = c.start + rate.frames(t / c.speed);
                    q.markers.append(marker);
                }
                std::sort(q.markers.begin(), q.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
            });
            inform(tr("%1 beats a minute.").arg(found.tempo, 0, 'f', 1));
        };
    });
}

} // namespace flux::vision
