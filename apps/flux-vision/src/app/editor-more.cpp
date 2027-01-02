/* More of what an editor does: going about the timeline, markers and steps,
 * sound by measure, shots found and framed by themselves, small copies of
 * files, and what other programs open. */

#include "editor.h"

#include "core/audio/loudness.h"
#include "core/media/look.h"
#include "core/media/proxy.h"
#include "core/model/exchange.h"
#include "workspace.h"

#include "app-settings.h"

#include <QRegularExpression>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>
#include <cmath>

namespace flux::vision {

/* ---- going about ---- */

void Editor::selectHere()
{
    edit::Ids clips;
    for (const Track &track : active()->tracks)
        if (const Clip *clip = track.clipAt(m_position); clip && !track.locked && track.target)
            clips.insert(clip->id);
    select(together(clips));
}

void Editor::selectStep(int direction)
{
    const Track *track = nullptr;
    const Clip *now = primary(&track);
    if (!now) {
        selectHere();
        return;
    }
    const qsizetype at = now - track->clips.constData() + direction;
    if (at < 0 || at >= track->clips.size())
        return;
    const Clip &next = track->clips[at];
    const qint64 start = next.start;
    select(together({next.id}));
    seek(start);
}

void Editor::selectLabel()
{
    const Clip *first = primary();
    if (!first)
        return;
    const auto label = [&](const Clip &clip) {
        const MediaItem *item = std::as_const(m_project).item(clip.media);
        return clip.label.isEmpty() && item ? item->label + QLatin1Char('/') + QLatin1String(media_kind_id(item->kind)) : clip.label;
    };
    const QString of = label(*first);
    edit::Ids all;
    for (const Track &track : active()->tracks)
        for (const Clip &clip : track.clips)
            if (!track.locked && label(clip) == of)
                all.insert(clip.id);
    select(all);
}

void Editor::findClips(const QString &name)
{
    edit::Ids all;
    qint64 first = edit::kEndless;
    for (const Track &track : active()->tracks)
        for (const Clip &clip : track.clips) {
            const MediaItem *item = std::as_const(m_project).item(clip.media);
            if (clip.name.contains(name, Qt::CaseInsensitive) || (item && item->name.contains(name, Qt::CaseInsensitive)) ||
                clip.settings.value(QStringLiteral("text")).contains(name, Qt::CaseInsensitive)) {
                all.insert(clip.id);
                first = std::min(first, clip.start);
            }
        }
    if (all.isEmpty()) {
        complain(tr("Nothing found."));
        return;
    }
    select(all);
    seek(first);
    inform(tr("%n clip(s) found.", nullptr, int(all.size())));
}

/* The gaps of the target tracks, from the first that is after or before. */
void Editor::goGap(int direction)
{
    qint64 best = -1;
    for (const Track &track : active()->tracks) {
        if (!track.target || track.locked)
            continue;
        qint64 end = 0;
        for (const Clip &clip : track.clips) {
            if (clip.start > end && (direction > 0 ? end > m_position && (best < 0 || end < best) : end < m_position && end > best))
                best = end;
            end = clip.end();
        }
    }
    if (best >= 0)
        seek(best);
}

void Editor::closeGap(qint64 track, qint64 frame)
{
    const qint64 at = frame < 0 ? m_position : frame;
    bool done = false;
    change(tr("Close the gap"), [&](Project &project, Sequence &s) {
        QList<qint64> tracks;
        for (const Track &t : std::as_const(s.tracks))
            if (track ? t.id == track : t.target && !t.locked)
                tracks.append(t.id);
        for (const qint64 id : std::as_const(tracks))
            done = done || edit::close_gap(project, s, id, at);
    });
    if (!done)
        complain(tr("There is no gap here that can close on all the tracks."));
}

/* Of the chosen clips' tracks, or the target ones. */
void Editor::closeGaps()
{
    change(tr("Close all gaps"), [&](Project &project, Sequence &s) {
        for (const Track &track : std::as_const(s.tracks)) {
            const qint64 id = track.id;
            if (track.locked || !track.target)
                continue;
            for (qsizetype i = 0; i < 100000; ++i) {
                const Track &now = *std::as_const(s).track(id);
                qint64 end = 0, gap = -1;
                qsizetype left = 0;
                for (const Clip &clip : now.clips) {
                    if (clip.start > end && left++ >= i) {
                        gap = end;
                        break;
                    }
                    end = clip.end();
                }
                if (gap < 0)
                    break;
                if (edit::close_gap(project, s, id, gap))
                    --i; /* one less: the next has its number */
            }
        }
    });
}

void Editor::moveRows(int up)
{
    if (m_selection.isEmpty())
        return;
    const edit::Ids clips = m_selection;
    change(tr("Move"), [&](Project &project, Sequence &s) {
        if (up > 0) { /* a track more when they are on the highest */
            const QList<int> rows = s.rows(true);
            if (!rows.isEmpty() && std::ranges::any_of(std::as_const(s.tracks)[rows.last()].clips, [&](const Clip &c) { return clips.contains(c.id); }))
                edit::add_track(project, s, true);
        }
        edit::move(project, s, clips, 0, up, -up, false);
    });
}

/* The cut nearest to the playhead comes to it. */
void Editor::extendEdit()
{
    const qint64 at = m_position;
    bool done = false;
    change(tr("Extend the edit to the playhead"), [&](Project &project, Sequence &s) {
        for (const Track &track : std::as_const(s.tracks)) {
            if (!track.target || track.locked)
                continue;
            const Clip *best = nullptr;
            bool start = false;
            qint64 away = edit::kEndless;
            for (const Clip &clip : track.clips) {
                if (!m_selection.isEmpty() && !m_selection.contains(clip.id))
                    continue;
                for (const bool edge : {true, false})
                    if (const qint64 d = std::abs((edge ? clip.start : clip.end()) - at); d < away) {
                        away = d;
                        best = &clip;
                        start = edge;
                    }
            }
            if (!best || !away)
                continue;
            const qint64 id = best->id, by = at - (start ? best->start : best->end());
            done = edit::trim(project, s, id, start ? edit::Edge::Start : edit::Edge::End, by, edit::Trim::Roll, false) != 0 || done;
        }
    });
    if (!done)
        complain(tr("No cut of the target tracks can come here."));
}

/* ---- the same picture elsewhere ---- */

void Editor::matchFrame()
{
    const Sequence *s = active();
    const Clip *clip = nullptr;
    for (qsizetype i = s->tracks.size(); i-- > 0 && !clip;)
        if (const Track &track = s->tracks[i]; track.video && !track.hidden && track.target)
            clip = track.clipAt(m_position);
    const MediaItem *item = clip ? std::as_const(m_project).item(clip->media) : nullptr;
    if (!item || (item->kind != MediaKind::File && item->kind != MediaKind::Multicam)) {
        complain(tr("There is no video clip under the playhead."));
        return;
    }
    const double at = clip->mediaTime(double(m_position), s->rate);
    openSource(item->id);
    seekSource(at);
}

void Editor::reverseMatch()
{
    qint64 best = -1;
    const Sequence *s = active();
    for (const Track &track : s->tracks)
        for (const Clip &clip : track.clips) {
            if (clip.media != m_source || clip.speed < 1e-4)
                continue;
            const double frames = (m_sourceTime - clip.in) / clip.speed * (clip.reverse ? -1 : 1) / s->rate.seconds(1);
            if (frames < -0.5 || frames >= double(clip.length))
                continue;
            const qint64 at = clip.start + std::max<qint64>(0, qint64(std::floor(frames + 1e-3)));
            if (best < 0 || std::abs(at - m_position) < std::abs(best - m_position))
                best = at;
        }
    if (best < 0)
        complain(tr("The source's picture is not in the sequence."));
    else
        seek(best);
}

/* ---- copies ---- */

void Editor::duplicateSequence(const QString &media)
{
    const MediaItem *item = std::as_const(m_project).item(media);
    const Sequence *from = item ? std::as_const(m_project).sequence(item->sequence) : active();
    if (!from)
        return;
    Sequence copy = *from;
    const QString bin = item ? item->bin : QString();
    copy.id = new_uuid();
    copy.name = tr("%1 copy").arg(copy.name);
    change(tr("Duplicate the sequence"), [&](Project &project, Sequence &) {
        freshIds(project, copy);
        addSequence(project, copy);
        project.media.last().bin = bin;
    });
    emit showMedia(m_project.media.last().id);
}

/* Ids are of one clip in the whole project; places of sets name tracks. */
void Editor::freshIds(Project &project, Sequence &s)
{
    QHash<qint64, qint64> ids;
    const auto fresh = [&](qint64 &id) {
        if (!id)
            return;
        if (!ids.contains(id))
            ids[id] = project.newId();
        id = ids[id];
    };
    for (Track &track : s.tracks)
        fresh(track.id);
    for (Track &track : s.tracks) {
        for (Effect &effect : track.effects)
            fresh(effect.id);
        for (Clip &clip : track.clips) {
            fresh(clip.id);
            fresh(clip.link);
            for (Effect &effect : clip.effects) {
                fresh(effect.id);
                for (const char *name : {"source", "track"})
                    if (const auto at = effect.params.find(QLatin1String(name)); at != effect.params.end())
                        if (const qint64 of = qint64(at->value); ids.contains(of))
                            at->value = double(ids[of]);
            }
            for (auto it = clip.settings.begin(); it != clip.settings.end(); ++it)
                if (it.value().startsWith(QLatin1String("track:")))
                    if (const qint64 of = it.value().mid(6).toLongLong(); ids.contains(of))
                        it.value() = QStringLiteral("track:%1").arg(ids[of]);
        }
        for (Transition &x : track.transitions) {
            fresh(x.id);
            fresh(x.left);
            fresh(x.right);
        }
    }
    for (Marker &marker : s.markers)
        fresh(marker.id);
    for (Caption &caption : s.captions)
        fresh(caption.id);
    for (Effect &effect : s.effects)
        fresh(effect.id);
}

/* The source's in to out, as an item of its own. */
void Editor::makeSubclip(const QString &name)
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item || item->kind != MediaKind::File) {
        complain(tr("Open a video or a sound in the source monitor, and mark an in and an out."));
        return;
    }
    MediaItem copy = *item;
    copy.id = new_uuid();
    copy.name = name.trimmed().isEmpty() ? item->name : name;
    if (copy.in < 0)
        copy.in = 0;
    if (copy.out < 0)
        copy.out = copy.duration;
    copy.settings[QStringLiteral("poster")] = QString::number(copy.in, 'f', 3);
    change(tr("Subclip"), [&](Project &project, Sequence &) { addItem(project, copy); });
    emit showMedia(copy.id);
}

/* what: "effects", "motion", "opacity", "sound", "all". */
void Editor::removeAttributes(const QString &what)
{
    const bool all = what == QLatin1String("all");
    change(tr("Remove attributes"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips) {
                if (!m_selection.contains(clip.id) || track.locked)
                    continue;
                if (all || what == QLatin1String("effects"))
                    clip.effects.clear();
                if (all || what == QLatin1String("motion")) {
                    for (const char *name : {"x", "y", "scale", "scale_x", "rotation", "anchor_x", "anchor_y", "crop_left", "crop_right",
                                             "crop_top", "crop_bottom"})
                        clip.params.remove(QLatin1String(name));
                    for (const char *name : {"uniform", "flip_h", "flip_v"})
                        clip.settings.remove(QLatin1String(name));
                }
                if (all || what == QLatin1String("opacity")) {
                    clip.params.remove(QStringLiteral("opacity"));
                    clip.settings.remove(QStringLiteral("blend"));
                }
                if (all || what == QLatin1String("sound")) {
                    clip.params.remove(QStringLiteral("volume"));
                    clip.params.remove(QStringLiteral("pan"));
                }
            }
    });
}

/* Two clips that go on from one another as if never cut are one again. */
void Editor::joinThrough()
{
    int joined = 0;
    change(tr("Join cuts that change nothing"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks) {
            if (track.locked)
                continue;
            for (qsizetype i = 0; i + 1 < track.clips.size();) {
                const Clip &a = std::as_const(track.clips)[i], &b = std::as_const(track.clips)[i + 1];
                Clip like = b;
                like.id = a.id;
                like.start = a.start;
                like.length = a.length;
                like.in = a.in;
                like.link = a.link;
                for (qsizetype k = 0; k < std::min(like.effects.size(), a.effects.size()); ++k)
                    like.effects[k].id = a.effects[k].id;
                const bool chosen = m_selection.isEmpty() || (m_selection.contains(a.id) && m_selection.contains(b.id));
                if (chosen && a.end() == b.start && like == a &&
                    std::abs(a.mediaTime(double(a.end()), s.rate) - b.in) < s.rate.seconds(1) * 0.5 * std::max(a.speed, 1e-5)) {
                    const qint64 gone = b.id, kept = a.id;
                    track.clips[i].length += b.length;
                    track.transitions.removeIf([&](const Transition &x) { return x.left == kept || x.right == gone; });
                    for (Transition &x : track.transitions)
                        if (x.left == gone)
                            x.left = kept;
                    track.clips.removeAt(i + 1);
                    ++joined;
                } else {
                    ++i;
                }
            }
        }
        edit::settle(s);
    });
    if (joined)
        inform(tr("%n cut(s) joined.", nullptr, joined));
    else
        complain(tr("There are no cuts that change nothing."));
}

QVariantMap Editor::transitionState() const
{
    const Track *track = nullptr;
    const Transition *x = chosenTransition(&track);
    if (!x)
        return {};
    const bool shared = x->left && x->right;
    return {{QStringLiteral("id"), x->id}, {QStringLiteral("shared"), shared}, {QStringLiteral("fade"), !shared},
            {QStringLiteral("beside"), !shared && edit::beside_fade(*track, *x) != 0}};
}

/* The usual transition on every cut between the chosen clips. */
void Editor::addTransitions()
{
    int made = 0;
    change(tr("Add transitions"), [&](Project &project, Sequence &s) {
        const qint64 length = std::max<qint64>(2, s.rate.frames(1));
        for (const Track &track : QList<Track>(s.tracks)) {
            if (track.locked)
                continue;
            for (qsizetype i = 1; i < track.clips.size(); ++i) {
                const Clip &a = track.clips[i - 1], &b = track.clips[i];
                if (a.end() == b.start && m_selection.contains(a.id) && m_selection.contains(b.id))
                    made += edit::add_transition(project, s, track.id, b.start,
                                                 track.video ? QStringLiteral("dissolve") : QStringLiteral("constant_power"),
                                                 std::min({length, a.length, b.length}), 0, 1) != 0;
            }
        }
    });
    if (!made)
        complain(tr("Choose clips that touch one another."));
}

/* ---- steps and markers ---- */

QStringList Editor::history() const
{
    QStringList list{tr("Opened")};
    for (const State &state : m_undo)
        list << state.name;
    for (qsizetype i = m_redo.size(); i-- > 0;)
        list << m_redo[i].name;
    return list;
}

void Editor::goHistory(int index)
{
    while (index < m_undo.size() && !m_undo.isEmpty() && !m_dragging)
        undo();
    while (index > m_undo.size() && !m_redo.isEmpty() && !m_dragging)
        redo();
}

/* "00:00 Name" lines, as YouTube reads chapters. */
void Editor::copyChapters()
{
    QStringList lines;
    const Sequence *s = active();
    for (const Marker &marker : s->markers) {
        if (marker.name.isEmpty())
            continue;
        const qint64 at = qint64(s->rate.seconds(marker.frame));
        const QString rest = QStringLiteral("%1:%2").arg(at / 60 % 60, 2, 10, QLatin1Char('0')).arg(at % 60, 2, 10, QLatin1Char('0'));
        lines << (at >= 3600 ? QStringLiteral("%1:").arg(at / 3600) + rest : rest) + QLatin1Char(' ') + marker.name;
    }
    if (lines.isEmpty()) {
        complain(tr("Give the markers names first."));
        return;
    }
    QGuiApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    inform(tr("%n chapter(s) copied.", nullptr, int(lines.size())));
}

void Editor::exportMarkers(const QUrl &url)
{
    const Sequence *s = active();
    const auto cell = [](QString text) { return QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"'); };
    QString out = QStringLiteral("\ufeffTime,Name,Comment,Color\r\n");
    for (const Marker &marker : s->markers)
        out += QStringLiteral("%1,%2,%3,%4\r\n").arg(timecode(marker.frame, s->rate), cell(marker.name), cell(marker.comment), marker.color);
    writeText(url, out.toUtf8());
}

/* ---- sound by measure ---- */

/* how: "add" (dB), "peak" (to so many dBFS), "loudness" (to so many LUFS). */
void Editor::setGain(const QString &how, double value)
{
    struct One {
        qint64 id;
        Clip clip;
    };
    QList<One> all;
    for (const Track &track : active()->tracks)
        for (const Clip &clip : track.clips)
            if (!track.video && !track.locked && m_selection.contains(clip.id))
                all.append({clip.id, clip});
    if (all.isEmpty()) {
        complain(tr("Choose clips with sound in the timeline."));
        return;
    }
    const auto apply = [this](const QHash<qint64, double> &gains) {
        change(tr("Gain"), [&](Project &, Sequence &s) {
            for (auto it = gains.begin(); it != gains.end(); ++it)
                if (Clip *clip = s.clip(it.key())) {
                    Param volume = clip->paramOf(QStringLiteral("volume"));
                    volume.value = std::clamp(volume.value + it.value(), -60.0, 15.0);
                    for (Key &key : volume.keys)
                        key.value = std::clamp(key.value + it.value(), -60.0, 15.0);
                    clip->params[QStringLiteral("volume")] = volume;
                }
        });
    };
    if (how == QLatin1String("add")) {
        QHash<qint64, double> gains;
        for (const One &one : std::as_const(all))
            gains[one.id] = value;
        apply(gains);
        return;
    }
    work(tr("Measuring the sound…"), [this, all, how, value, apply, project = m_project, id = active()->id, sounds = m_sounds,
                                       titles = m_titleSound](Task &task) -> Finish {
        QHash<qint64, double> gains;
        for (qsizetype i = 0; i < all.size() && !task.stop; ++i) {
            const MediaItem *of = project.item(all[i].clip.media);
            task.step(i + 1, all.size(), !all[i].clip.name.isEmpty() ? all[i].clip.name : of ? of->name : QString());
            Project alone = project;
            Track track;
            track.id = 1;
            track.video = false;
            track.clips = {all[i].clip};
            Sequence *s = alone.sequence(id);
            s->tracks = {track};
            s->effects.clear();
            s->volume = 0;
            std::vector<float> samples;
            trackLevels(alone, id, {}, all[i].clip.start, all[i].clip.end(), sounds, titles, &samples, task);
            const double now = how == QLatin1String("peak") ? peak_of(samples.data(), samples.size() / 2)
                                                            : loudness_of(samples.data(), samples.size() / 2);
            if (now > -70)
                gains[all[i].id] = value - now;
            task.progress = double(i + 1) / double(all.size());
        }
        return [this, gains, apply] {
            if (gains.isEmpty())
                complain(tr("There is only silence there."));
            else
                apply(gains);
        };
    });
}

/* The chosen clips go lower while the other tracks speak.
 * options: by (dB), threshold (dB), fade (s), hold (s). */
void Editor::duck(const QVariantMap &options)
{
    const Sequence *s = active();
    edit::Ids music, mine, others;
    qint64 from = edit::kEndless, to = 0;
    for (const Track &track : s->tracks) {
        if (track.video)
            continue;
        bool here = false;
        for (const Clip &clip : track.clips)
            if (m_selection.contains(clip.id) && !track.locked) {
                music.insert(clip.id);
                from = std::min(from, clip.start);
                to = std::max(to, clip.end());
                here = true;
            }
        if (here)
            mine.insert(track.id);
        else if (!track.mute && !track.clips.isEmpty())
            others.insert(track.id);
    }
    if (music.isEmpty() || others.isEmpty()) {
        complain(tr("Choose the music in the timeline; what it makes room for has to be on other tracks."));
        return;
    }
    const double by = -std::abs(options.value(QStringLiteral("by"), 12).toDouble()), threshold = options.value(QStringLiteral("threshold"), -38).toDouble();
    const double fade = std::clamp(options.value(QStringLiteral("fade"), 0.4).toDouble(), 0.02, 5.0), hold = std::max(0.05, options.value(QStringLiteral("hold"), 0.8).toDouble());
    work(tr("Listening for speech…"), [this, music, others, from, to, by, threshold, fade, hold, project = m_project, id = s->id,
                                        sounds = m_sounds, titles = m_titleSound](Task &task) -> Finish {
        const std::vector<float> levels = trackLevels(project, id, others, from, to, sounds, titles, nullptr, task);
        /* Spans of speech, in seconds from `from`. */
        QList<QPair<double, double>> spans;
        for (std::size_t i = 0; i < levels.size(); ++i) {
            if (levels[i] < threshold)
                continue;
            const double at = double(i) * kLevelStep;
            if (!spans.isEmpty() && at - spans.last().second < hold)
                spans.last().second = at + kLevelStep;
            else
                spans.append({at, at + kLevelStep});
        }
        spans.removeIf([](const auto &span) { return span.second - span.first < 0.12; });
        return [this, spans, music, from, by, fade] {
            if (spans.isEmpty()) {
                complain(tr("Nobody speaks on the other tracks there."));
                return;
            }
            change(tr("Lower the music under speech"), [&](Project &, Sequence &q) {
                const double zero = q.rate.seconds(from);
                for (const qint64 one : music) {
                    Clip *clip = q.clip(one);
                    if (!clip)
                        continue;
                    const double base = clip->param(QStringLiteral("volume"), clip->in), low = std::max(-60.0, base + by);
                    const double start = q.rate.seconds(clip->start), end = q.rate.seconds(clip->end());
                    const auto media = [&](double at) { return clip->in + (clip->reverse ? -1 : 1) * (at - start) * clip->speed; };
                    QList<Key> keys;
                    const auto key = [&](double at, double value) {
                        if (at > start && at < end)
                            keys.append({media(at), value, Ease::Smooth});
                    };
                    const auto level = [&](double at) {
                        for (const auto &span : spans)
                            if (at >= zero + span.first - fade / 2 && at < zero + span.second + fade / 2)
                                return low;
                        return base;
                    };
                    keys.append({media(start), level(start), Ease::Smooth});
                    for (const auto &span : spans) {
                        key(zero + span.first - fade, base);
                        key(zero + span.first, low);
                        key(zero + span.second, low);
                        key(zero + span.second + fade, base);
                    }
                    std::stable_sort(keys.begin(), keys.end(), [](const Key &a, const Key &b) { return a.time < b.time; });
                    Param volume(base);
                    volume.keys = keys;
                    clip->params[QStringLiteral("volume")] = volume;
                }
            });
            inform(tr("Lower in %n place(s).", nullptr, int(spans.size())));
        };
    });
}

/* ---- a voice over ---- */

void Editor::record()
{
    if (m_recorder.running()) {
        const bool rolling = playing();
        const double seconds = m_recorder.stop();
        if (rolling)
            stop();
        emit recordingChanged();
        if (seconds < 0.1) {
            QFile::remove(m_recording);
            complain(tr("Nothing was recorded. Check the microphone, and that Windows lets programs use it."));
            return;
        }
        const qint64 at = m_recordAt + active()->rate.frames(m_recorder.late());
        const QString sequence = active()->id;
        importWith({QUrl::fromLocalFile(m_recording)}, {}, [this, at, sequence, seconds](const QStringList &media) {
            if (active()->id != sequence)
                return;
            /* On the first track with room for it, else one more. */
            const qint64 end = at + active()->rate.frames(seconds);
            edit::Ids made;
            change(tr("Voice over"), [&](Project &project, Sequence &s) {
                qint64 track = 0;
                for (const int row : s.rows(false))
                    if (const Track &t = std::as_const(s.tracks)[row]; !track && !t.locked &&
                        std::ranges::none_of(t.clips, [&](const Clip &c) { return c.start < end && c.end() > at; }))
                        track = t.id;
                if (!track)
                    track = edit::add_track(project, s, false);
                if (const MediaItem *item = std::as_const(project).item(media.value(0))) {
                    const MediaItem copy = *item;
                    made = edit::place(project, s, placedFor(project, s, copy, track, at, 0, -1, false, true), false);
                }
            });
            select(made);
        });
        return;
    }
    const QString folder = m_path.isEmpty() ? Workspace::dataRootPath() + QStringLiteral("/recordings")
                                            : QFileInfo(m_path).absolutePath() + QLatin1Char('/') + tr("Recordings");
    QDir().mkpath(folder);
    m_recording = folder + QLatin1Char('/') + tr("Voice") + QDateTime::currentDateTime().toString(QStringLiteral(" yyyy-MM-dd HH-mm-ss")) + QStringLiteral(".wav");
    m_recordAt = m_position;
    m_recorder.start(AppSettings::instance()->value(QStringLiteral("recordDevice")).toString(), m_recording);
    if (!playing() && m_position < active()->length())
        togglePlay();
    emit recordingChanged();
}

/* ---- shots ---- */

/* what: "cut" or "markers". */
void Editor::findShots(const QString &what, double sensitivity)
{
    const Track *track = nullptr;
    const Clip *clip = primary(&track);
    const MediaItem *item = clip ? std::as_const(m_project).item(clip->media) : nullptr;
    if (!item || !track->video || item->kind != MediaKind::File || !item->video || clip->speed < 1e-3) {
        complain(tr("Choose a video clip in the timeline."));
        return;
    }
    const Clip of = *clip;
    const QString path = item->path, sequence = active()->id;
    const double fps = item->fps, last = of.mediaTime(double(of.end()), active()->rate);
    work(tr("Looking for cuts…"), [this, of, path, sequence, fps, last, what, sensitivity](Task &task) -> Finish {
        const std::vector<double> cuts = find_cuts(path, std::min(of.in, last), std::max(of.in, last), fps, sensitivity,
                                                   {[&](double at) { task.progress = at; }, &task.stop});
        return [this, of, cuts, sequence, what] {
            if (active()->id != sequence || !active()->clip(of.id))
                return;
            if (cuts.empty()) {
                inform(tr("It is one shot all along."));
                return;
            }
            change(tr("Cut at the shots"), [&](Project &project, Sequence &s) {
                edit::Ids clips = edit::linked(s, {of.id});
                std::vector<qint64> frames;
                for (const double at : cuts)
                    frames.push_back(of.start + std::llround((of.reverse ? of.in - at : at - of.in) / of.speed / s.rate.seconds(1)));
                std::sort(frames.begin(), frames.end());
                for (const qint64 frame : frames) {
                    if (frame <= of.start || frame >= of.end())
                        continue;
                    if (what == QLatin1String("markers")) {
                        Marker marker;
                        marker.id = project.newId();
                        marker.frame = frame;
                        s.markers.append(marker);
                    } else {
                        clips = edit::razor(project, s, frame, clips);
                    }
                }
                std::sort(s.markers.begin(), s.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
            });
            inform(tr("%n cut(s) found.", nullptr, int(cuts.size())));
        };
    });
}

/* A copy of the sequence in another shape, each video moved so that what goes
 * on stays in it. */
void Editor::reframe(int width, int height, bool follow)
{
    const Sequence from = *active();
    work(tr("Framing…"), [this, from, width, height, follow, project = m_project](Task &task) -> Finish {
        QHash<qint64, std::vector<Interest>> seen;
        QList<const Clip *> clips;
        for (const Track &track : from.tracks)
            for (const Clip &clip : track.clips)
                if (const MediaItem *item = project.item(clip.media); track.video && item && item->kind == MediaKind::File && item->video && follow)
                    clips.append(&clip);
        for (qsizetype i = 0; i < clips.size() && !task.stop; ++i) {
            const Clip &clip = *clips[i];
            task.step(i + 1, clips.size(), project.item(clip.media)->name);
            const double last = clip.mediaTime(double(clip.end()), from.rate);
            seen[clip.id] = find_interest(project.item(clip.media)->path, std::min(clip.in, last), std::max(clip.in, last) + 0.01,
                                          {[&](double at) { task.progress = (double(i) + at) / double(clips.size()); }, &task.stop});
        }
        return [this, from, width, height, seen] {
            Sequence made = from;
            made.id = new_uuid();
            made.width = width;
            made.height = height;
            made.name = QStringLiteral("%1 %2×%3").arg(from.name).arg(width).arg(height);
            for (Track &track : made.tracks) {
                if (!track.video)
                    continue;
                for (Clip &clip : track.clips) {
                    const MediaItem *item = std::as_const(m_project).item(clip.media);
                    if (!item || item->kind == MediaKind::Adjustment || item->kind == MediaKind::Title || item->kind == MediaKind::Text ||
                        item->kind == MediaKind::Color)
                        continue;
                    /* A picture in the picture stays one, at the same part of
                     * the frame. */
                    if (clip.param(QStringLiteral("scale"), clip.in) < 99 || std::abs(clip.param(QStringLiteral("x"), clip.in)) > from.width * 0.02 ||
                        std::abs(clip.param(QStringLiteral("y"), clip.in)) > from.height * 0.02) {
                        for (const auto &[name, by] : {std::pair{"x", double(width) / from.width}, std::pair{"y", double(height) / from.height}})
                            if (const auto at = clip.params.find(QLatin1String(name)); at != clip.params.end()) {
                                at->value *= by;
                                for (Key &key : at->keys)
                                    key.value *= by;
                            }
                        continue;
                    }
                    double w = item->width, h = item->height;
                    if (w <= 0 || h <= 0) {
                        w = from.width;
                        h = from.height;
                    }
                    const double a = width / w, b = height / h, scale = std::max(a, b) / std::min(a, b) * 100;
                    for (const char *name : {"x", "y", "scale_x", "anchor_x", "anchor_y", "rotation"})
                        clip.params.remove(QLatin1String(name));
                    clip.params[QStringLiteral("scale")] = Param(scale);
                    const std::vector<Interest> &path = seen.value(clip.id);
                    if (path.empty())
                        continue;
                    const double shownW = w * std::max(a, b), shownH = h * std::max(a, b);
                    const double roomX = std::max(0.0, (shownW - width) / 2), roomY = std::max(0.0, (shownH - height) / 2);
                    Param x, y;
                    double heldX = 1e9, heldY = 1e9;
                    for (std::size_t i = 0; i < path.size(); i += 2) {
                        const double atX = std::clamp((0.5 - path[i].x) * shownW, -roomX, roomX), atY = std::clamp((0.5 - path[i].y) * shownH, -roomY, roomY);
                        /* Still while little changes: a frame that always drifts tires. */
                        if (i && std::abs(atX - heldX) < width * 0.06 && std::abs(atY - heldY) < height * 0.06 && i + 2 < path.size())
                            continue;
                        if (i && !x.keys.isEmpty() && path[i].time - x.keys.last().time > 1.1) {
                            x.keys.append({path[i].time - 1, heldX, Ease::Smooth});
                            y.keys.append({path[i].time - 1, heldY, Ease::Smooth});
                        }
                        heldX = atX;
                        heldY = atY;
                        x.keys.append({path[i].time, atX, Ease::Smooth});
                        y.keys.append({path[i].time, atY, Ease::Smooth});
                    }
                    if (x.keys.size() == 1) {
                        x = Param(x.keys.first().value);
                        y = Param(y.keys.first().value);
                    }
                    if (roomX > 0)
                        clip.params[QStringLiteral("x")] = x;
                    if (roomY > 0)
                        clip.params[QStringLiteral("y")] = y;
                }
            }
            change(tr("Another shape"), [&](Project &project, Sequence &) {
                freshIds(project, made);
                addSequence(project, made);
            });
            openSequence(made.id);
        };
    });
}

/* ---- small copies ---- */

/* In the folder that was chosen, or beside the usual one. */
QString Editor::proxyFolder() const
{
    const QString own = m_cacheFolder + QStringLiteral("/proxies");
    return QFileInfo(m_cacheFolder).fileName() == QLatin1String("media-cache")
               ? QFileInfo(m_cacheFolder).absolutePath() + QStringLiteral("/proxies")
               : own;
}

void Editor::makeProxies(const QStringList &media)
{
    QList<MediaItem> items;
    for (const QString &id : media)
        if (const MediaItem *item = std::as_const(m_project).item(id); item && item->kind == MediaKind::File && item->video && item->duration > 0)
            items.append(*item);
    if (items.isEmpty()) {
        complain(tr("Choose videos in the project."));
        return;
    }
    const QString folder = proxyFolder();
    QDir().mkpath(folder);
    work(tr("Making proxies…"), [this, items, folder](Task &task) -> Finish {
        QHash<QString, QString> made;
        QStringList problems;
        for (qsizetype i = 0; i < items.size() && !task.stop; ++i) {
            task.step(i + 1, items.size(), items[i].name);
            const QFileInfo file(items[i].path);
            const QByteArray of = (file.absoluteFilePath() + QString::number(file.size()) + file.lastModified().toString(Qt::ISODate)).toUtf8();
            const QString to = folder + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(of, QCryptographicHash::Sha1).toHex().left(24)) + QStringLiteral(".mov");
            QString error;
            if (QFileInfo::exists(to)) {
                made[items[i].id] = to;
            } else if (make_proxy(items[i].path, to + QStringLiteral(".part"), 540, items[i].fps, items[i].duration,
                                  {[&](double at) { task.progress = (double(i) + at) / double(items.size()); }, &task.stop}, &error)) {
                QFile::rename(to + QStringLiteral(".part"), to);
                made[items[i].id] = to;
            } else if (!task.stop) {
                problems << items[i].name + QStringLiteral(": ") + error;
            }
        }
        return [this, made, problems] {
            if (!made.isEmpty()) {
                change(tr("Proxies"), [&](Project &project, Sequence &) {
                    for (auto it = made.begin(); it != made.end(); ++it)
                        if (MediaItem *item = project.item(it.key()))
                            item->settings[QStringLiteral("proxy")] = it.value();
                });
                setProxies(true);
                inform(tr("%n proxy(ies) ready. The export uses the files themselves.", nullptr, int(made.size())));
            }
            if (!problems.isEmpty())
                complain(problems.join(QLatin1Char('\n')));
        };
    });
}

/* Their files too; the videos stay as they are. */
void Editor::removeProxies(const QStringList &media)
{
    change(tr("Delete the proxies"), [&](Project &project, Sequence &) {
        for (const QString &id : media)
            if (MediaItem *item = project.item(id)) {
                const QString file = item->settings.take(QStringLiteral("proxy"));
                /* By the name given them: the folder may be another by now. */
                static const QRegularExpression ours(QStringLiteral("/proxies/[0-9a-f]{24}\\.mov$"));
                if (ours.match(QDir::fromNativeSeparators(file)).hasMatch())
                    m_deadProxies.insert(file);
            }
    });
    /* A monitor may have one open yet. */
    QTimer::singleShot(3000, this, [this] { m_deadProxies.removeIf([](const QString &file) { return QFile::remove(file) || !QFileInfo::exists(file); }); });
}

void Editor::setProxies(bool on)
{
    if (m_proxies == on)
        return;
    m_proxies = on;
    m_player->setProxies(on);
    emit previewQualityChanged();
}

/* ---- a frame to compare with ---- */

void Editor::keepReference()
{
    const Sequence *s = active();
    Shot shot;
    shot.project = m_project;
    shot.id = s->id;
    shot.frame = m_position;
    const double scale = std::min(1.0, 1080.0 / std::min(s->width, s->height));
    shot.width = std::max(16, int(s->width * scale));
    shot.height = std::max(16, int(s->height * scale));
    m_player->still(shot, [self = QPointer<Editor>(this)](QImage image) {
        QMetaObject::invokeMethod(qApp, [self, image] {
            if (self) {
                self->m_reference = image;
                emit self->referenceChanged();
            }
        }, Qt::QueuedConnection);
    }, true);
}

/* ---- for other programs ---- */

void Editor::exportExchange(const QUrl &url)
{
    const Sequence &s = *active();
    if (url.path().endsWith(QLatin1String(".edl"), Qt::CaseInsensitive)) {
        qint64 track = 0;
        for (const int row : s.rows(true))
            if (!track && !s.tracks[row].clips.isEmpty())
                track = s.tracks[row].id;
        writeText(url, write_edl(m_project, s, track).toUtf8());
        return;
    }
    int skipped = 0;
    const QByteArray xml = write_xml(m_project, s, &skipped);
    if (writeText(url, xml) && skipped)
        complain(tr("%n clip(s) were left out: graphics, sets, colours and nested sequences are not in that format.", nullptr, skipped));
}

/* The project and every file it uses, in a folder of its own. */
void Editor::collect(const QUrl &url)
{
    const QString folder = url.toLocalFile();
    if (folder.isEmpty())
        return;
    const QString name = QFileInfo(projectName()).completeBaseName();
    const QString root = folder + QLatin1Char('/') + (name.isEmpty() ? tr("Project") : name);
    if (QFileInfo::exists(root)) {
        complain(tr("There is already something at %1.").arg(QDir::toNativeSeparators(root)));
        return;
    }
    work(tr("Collecting the files…"), [this, root, name, project = m_project](Task &task) -> Finish {
        Project copy = project;
        QHash<QString, QString> done;
        QStringList missing;
        QDir().mkpath(root + QStringLiteral("/Media"));
        for (qsizetype i = 0; i < copy.media.size() && !task.stop; ++i) {
            MediaItem &item = copy.media[i];
            item.settings.remove(QStringLiteral("proxy"));
            if (item.path.isEmpty())
                continue;
            if (!done.contains(item.path)) {
                const QFileInfo file(item.path);
                task.step(i + 1, copy.media.size(), file.fileName());
                QString to = root + QStringLiteral("/Media/") + file.fileName();
                for (int n = 2; QFileInfo::exists(to); ++n)
                    to = root + QStringLiteral("/Media/%1 (%2).%3").arg(file.completeBaseName()).arg(n).arg(file.suffix());
                if (!QFile::copy(item.path, to)) {
                    missing << file.fileName();
                    continue;
                }
                done[item.path] = to;
            }
            item.path = done.value(item.path, item.path);
            task.progress = double(i + 1) / double(copy.media.size());
        }
        QString error;
        const QString file = root + QLatin1Char('/') + (name.isEmpty() ? tr("Project") : name) + QLatin1Char('.') + QLatin1String(kProjectSuffix);
        const bool ok = !task.stop && save_project(file, copy, &error);
        return [this, ok, error, missing, root] {
            if (!ok)
                complain(tr("The project could not be saved: %1").arg(error));
            else if (!missing.isEmpty())
                complain(tr("These files could not be copied: %1").arg(missing.join(QStringLiteral(", "))));
            else
                inform(tr("Everything is in %1").arg(QDir::toNativeSeparators(root)));
        };
    });
}

} // namespace flux::vision
