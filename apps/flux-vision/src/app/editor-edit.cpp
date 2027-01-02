/* Cutting: what the timeline's commands and keys do. */

#include "editor.h"

#include <QFileInfo>

#include <algorithm>
#include <cmath>

namespace flux::vision {

void Editor::setTool(const QString &tool)
{
    if (m_tool == tool)
        return;
    m_tool = tool;
    emit toolChanged();
}

/* ---- putting media on the tracks ---- */

/* The track asked for if it is of that kind, else the one a source goes to. */
qint64 Editor::trackFor(Project &project, Sequence &sequence, bool video, qint64 wanted) const
{
    if (const Track *track = std::as_const(sequence).track(wanted); track && track->video == video)
        return wanted;
    const QList<int> rows = sequence.rows(video);
    for (const int row : rows)
        if (const Track &track = std::as_const(sequence.tracks)[row]; track.target && !track.locked)
            return track.id;
    for (const int row : rows)
        if (const Track &track = std::as_const(sequence.tracks)[row]; !track.locked)
            return track.id;
    return edit::add_track(project, sequence, video);
}

QList<edit::Placed> Editor::placedFor(Project &project, Sequence &sequence, const MediaItem &item, qint64 track,
                                      qint64 frame, double from, double to, bool video, bool audio) const
{
    QList<edit::Placed> list;
    double length = to - from;
    if (length <= 0) {
        const double whole = project.durationOf(item);
        const double own = item.settings.value(QStringLiteral("length")).toDouble();
        length = whole > 0 ? whole - from : own > 0 ? own : 5;
    }
    Clip clip;
    clip.media = item.id;
    clip.start = frame;
    clip.length = std::max<qint64>(1, sequence.rate.frames(length));
    clip.in = from;
    const bool both = video && audio;
    const qint64 link = both ? project.newId() : 0;
    /* On the row across from the one it was dropped on. */
    const Track *on = std::as_const(sequence).track(track);
    qint64 across = 0;
    if (on && both) {
        const QList<int> mine = sequence.rows(on->video), other = sequence.rows(!on->video);
        for (int i = 0; i < mine.size(); ++i)
            if (std::as_const(sequence.tracks)[mine[i]].id == track && i < other.size())
                across = std::as_const(sequence.tracks)[other[i]].id;
    }
    if (video) {
        Clip v = clip;
        v.id = project.newId();
        v.link = link;
        list.append({trackFor(project, sequence, true, on && on->video ? track : across), v});
    }
    if (audio) {
        Clip a = clip;
        a.id = project.newId();
        a.link = link;
        if (item.kind == MediaKind::Multicam)
            a.settings[QStringLiteral("audio_angle")] = item.settings.value(QStringLiteral("audio"), QStringLiteral("0"));
        qint64 row = trackFor(project, sequence, false, on && !on->video ? track : across);
        /* Each channel by itself, when that was asked of the media. */
        const QStringList each = item.settings.value(QStringLiteral("channel_clips")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (each.size() > 1 && !a.link)
            a.link = project.newId();
        if (!each.isEmpty())
            a.settings[QStringLiteral("channels")] = each[0] + QLatin1Char(';') + each[0];
        list.append({row, a});
        for (qsizetype i = 1; i < each.size(); ++i) {
            row = edit::free_row_after(project, sequence, row, a.start, a.end());
            a.id = project.newId();
            a.settings[QStringLiteral("channels")] = each[i] + QLatin1Char(';') + each[i];
            list.append({row, a});
        }
    }
    return list;
}

QList<edit::Placed> Editor::gather(Project &project, Sequence &s, const QList<MediaItem> &items, qint64 track, qint64 frame,
                                   bool insert, QStringList *refused) const
{
    QList<edit::Placed> all;
    qint64 at = std::max<qint64>(0, frame);
    if (!items.isEmpty() && !track && !insert && items.first().kind == MediaKind::Title) {
        /* A graphic goes over what is there, not in its place: on the
         * lowest row with nothing on or above it while it lasts. */
        const double own = items.first().settings.value(QStringLiteral("length")).toDouble();
        const qint64 end = at + std::max<qint64>(1, s.rate.frames(own > 0 ? own : 5));
        for (const int row : s.rows(true)) {
            const Track &there = std::as_const(s.tracks)[row];
            const bool busy = there.locked || std::any_of(there.clips.begin(), there.clips.end(), [&](const Clip &c) {
                return c.start < end && c.end() > at;
            });
            if (busy)
                track = 0;
            else if (!track)
                track = there.id;
        }
        if (!track)
            track = edit::add_track(project, s, true);
    }
    for (const MediaItem &item : items) {
        if (!item.sequence.isEmpty() && (item.sequence == s.id || project.nests(s.id, item.sequence))) {
            if (refused)
                *refused << item.name;
            continue;
        }
        const auto placed = placedFor(project, s, item, track, at, std::max(0.0, item.in), item.out, item.video, item.audio);
        if (!placed.isEmpty())
            at = placed.first().clip.end();
        all += placed;
    }
    return all;
}

static QList<MediaItem> items_of(const Project &project, const QStringList &media)
{
    QList<MediaItem> items;
    for (const QString &id : media)
        if (const MediaItem *item = project.item(id))
            items.append(*item);
    return items;
}

QList<Editor::Falling> Editor::falling(const QStringList &media, const QList<MediaItem> &files, qint64 track, qint64 frame,
                                       bool insert) const
{
    /* Done to a copy, as it would be. */
    Project project = m_project;
    Sequence s = *active();
    const QList<edit::Placed> placed = gather(project, s, items_of(m_project, media) + files, track, frame, insert);
    QList<Falling> list;
    for (const edit::Placed &one : placed)
        if (const Track *on = std::as_const(s).track(one.track))
            list.append({on->id, one.clip.start, one.clip.end(), on->video, on->name});
    return list;
}

void Editor::putMedia(const QStringList &media, qint64 track, qint64 frame, bool insert)
{
    QStringList refused;
    edit::Ids made;
    change(tr("Add to the timeline"), [&](Project &project, Sequence &s) {
        made = edit::place(project, s, gather(project, s, items_of(project, media), track, frame, insert, &refused), insert);
    });
    if (!refused.isEmpty())
        complain(tr("%1 would be inside itself.").arg(refused.first()));
    if (!made.isEmpty())
        select(made);
}

void Editor::putSource(bool insert)
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item)
        return;
    const Sequence *s = active();
    /* With an in and out in the sequence, it goes between them. */
    const qint64 at = s->in >= 0 ? s->in : m_position;
    const qint64 room = s->in >= 0 && s->out > s->in ? s->out - s->in : 0;
    edit::Ids made;
    qint64 end = at;
    change(insert ? tr("Insert") : tr("Overwrite"), [&](Project &project, Sequence &q) {
        const MediaItem copy = *std::as_const(project).item(m_source);
        bool v = false, a = false;
        for (const Track &track : std::as_const(q.tracks))
            (track.video ? v : a) = (track.video ? v : a) || (track.target && !track.locked);
        QList<edit::Placed> placed = placedFor(project, q, copy, 0, at, std::max(0.0, copy.in), copy.out,
                                               copy.video && (v || !copy.audio), copy.audio && (a || !copy.video));
        for (edit::Placed &p : placed) {
            if (room)
                p.clip.length = std::min(p.clip.length, room);
            end = p.clip.end();
        }
        made = edit::place(project, q, placed, insert);
    });
    if (!made.isEmpty()) {
        select(made);
        seek(end);
    }
}

/* ---- cutting ---- */

void Editor::razorHere(bool everywhere)
{
    const Sequence *s = active();
    edit::Ids clips;
    for (const Track &track : s->tracks)
        if (const Clip *clip = track.clipAt(m_position); clip && !track.locked)
            if (everywhere || (m_selection.isEmpty() ? track.target : m_selection.contains(clip->id)))
                clips.insert(clip->id);
    if (clips.isEmpty() && !everywhere) {
        for (const Track &track : s->tracks)
            if (const Clip *clip = track.clipAt(m_position); clip && track.target)
                clips.insert(clip->id);
    }
    clips = together(clips);
    change(tr("Cut"), [&](Project &project, Sequence &q) { edit::razor(project, q, m_position, clips); });
}

void Editor::removeSelected(bool ripple)
{
    if (m_transition) {
        const qint64 id = m_transition;
        change(tr("Remove a transition"), [&](Project &, Sequence &s) {
            for (Track &track : s.tracks)
                track.transitions.removeIf([&](const Transition &x) { return x.id == id; });
        });
        return;
    }
    if (m_selection.isEmpty())
        return;
    const edit::Ids clips = m_selection;
    change(ripple ? tr("Ripple delete") : tr("Delete"),
           [&](Project &project, Sequence &s) { edit::remove(project, s, clips, ripple); });
}

void Editor::lift(bool extract)
{
    const Sequence *now = active();
    if (now->in < 0 && now->out < 0) {
        complain(tr("Mark an in and an out first (I and O)."));
        return;
    }
    const qint64 from = std::max<qint64>(0, now->in), to = now->out > from ? now->out : now->length();
    change(extract ? tr("Extract") : tr("Lift"), [&](Project &project, Sequence &s) {
        if (extract) {
            edit::extract(project, s, from, to);
            s.in = s.out = -1;
        } else {
            for (Track &track : s.tracks)
                if (track.target && !track.locked)
                    edit::clear(project, s, track, from, to);
            edit::settle(s);
        }
    });
    if (extract)
        seek(from);
}

void Editor::trimHere(bool start, bool ripple)
{
    const Sequence *now = active();
    edit::Ids clips;
    for (const Track &track : now->tracks)
        if (const Clip *clip = track.clipAt(m_position); clip && track.target && !track.locked)
            clips.insert(clip->id);
    if (clips.isEmpty())
        return;
    const qint64 at = m_position;
    qint64 went = 0;
    change(start ? tr("Trim the start to the playhead") : tr("Trim the end to the playhead"), [&](Project &project, Sequence &s) {
        /* One of each linked group does it for the others. */
        edit::Ids done;
        for (const qint64 id : std::as_const(clips)) {
            if (done.contains(id))
                continue;
            const Clip *clip = std::as_const(s).clip(id);
            if (!clip)
                continue;
            const qint64 by = start ? at - clip->start : at - clip->end();
            done += m_linking ? edit::linked(s, {id}) : edit::Ids{id};
            const qint64 moved = edit::trim(project, s, id, start ? edit::Edge::Start : edit::Edge::End, by,
                                            ripple ? edit::Trim::Ripple : edit::Trim::Normal, m_linking);
            went = std::max(went, std::abs(moved));
            if (ripple)
                break;
        }
    });
    if (start && ripple && went)
        seek(at - went);
}

void Editor::nudge(int frames)
{
    if (m_selection.isEmpty())
        return;
    const edit::Ids clips = m_selection;
    change(tr("Move"), [&](Project &project, Sequence &s) { edit::move(project, s, clips, frames, 0, 0, false); },
           QStringLiteral("nudge"));
}

void Editor::selectAll(const QString &what)
{
    edit::Ids all;
    if (what != QLatin1String("none"))
        for (const Track &track : active()->tracks)
            for (const Clip &clip : track.clips)
                if (!track.locked && (what != QLatin1String("forward") || clip.end() > m_position) &&
                    (what != QLatin1String("back") || clip.start < m_position))
                    all.insert(clip.id);
    select(all);
}

/* ---- copying ---- */

void Editor::copy(bool cut)
{
    const Sequence *s = active();
    if (m_selection.isEmpty())
        return;
    m_clipboard.clear();
    qint64 first = edit::kEndless;
    int rows[2] = {1000, 1000};
    for (int kind = 0; kind < 2; ++kind) {
        const QList<int> of = s->rows(kind == 0);
        for (int i = 0; i < of.size(); ++i)
            for (const Clip &clip : s->tracks[of[i]].clips)
                if (m_selection.contains(clip.id)) {
                    m_clipboard.append({{s->tracks[of[i]].id, clip}, kind == 0, i, clip.start});
                    first = std::min(first, clip.start);
                    rows[kind] = std::min(rows[kind], i);
                }
    }
    for (Copied &c : m_clipboard) {
        c.at -= first;
        c.row -= rows[c.video ? 0 : 1];
    }
    /* Its properties too, for other clips to have. */
    m_looks[0].reset();
    m_looks[1].reset();
    m_lookEffect = false;
    m_lookKeys.clear();
    for (const Copied &c : std::as_const(m_clipboard))
        if (auto &look = m_looks[c.video ? 0 : 1]; !look)
            look = c.placed.clip;
    if (cut)
        removeSelected(false);
    emit historyChanged();
}

void Editor::paste(bool insert)
{
    if (m_clipboard.isEmpty())
        return;
    edit::Ids made;
    qint64 end = m_position;
    change(tr("Paste"), [&](Project &project, Sequence &s) {
        QList<edit::Placed> placed;
        QHash<qint64, qint64> links;
        for (const Copied &c : std::as_const(m_clipboard)) {
            if (!std::as_const(project).item(c.placed.clip.media))
                continue;
            const qint64 base = trackFor(project, s, c.video, 0);
            QList<int> rows = s.rows(c.video);
            int at = 0;
            for (int i = 0; i < rows.size(); ++i)
                if (std::as_const(s.tracks)[rows[i]].id == base)
                    at = i;
            while (at + c.row >= rows.size()) {
                edit::add_track(project, s, c.video);
                rows = s.rows(c.video);
            }
            edit::Placed p = c.placed;
            p.track = std::as_const(s.tracks)[rows[at + c.row]].id;
            p.clip.id = project.newId();
            p.clip.start = m_position + c.at;
            for (Effect &effect : p.clip.effects)
                effect.id = project.newId();
            if (p.clip.link) {
                if (!links.contains(p.clip.link))
                    links[p.clip.link] = project.newId();
                p.clip.link = links[p.clip.link];
            }
            end = std::max(end, p.clip.end());
            placed.append(p);
        }
        made = edit::place(project, s, placed, insert);
    });
    if (!made.isEmpty()) {
        select(made);
        seek(end);
    }
}

/* ---- the chosen clips ---- */

void Editor::link(bool on)
{
    change(on ? tr("Link") : tr("Unlink"), [&](Project &project, Sequence &s) {
        const qint64 link = on ? project.newId() : 0;
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (m_selection.contains(clip.id))
                    clip.link = link;
    });
    if (!on)
        if (const Clip *clip = primary())
            select({clip->id});
}

void Editor::toggleEnabled()
{
    const Clip *first = primary();
    if (!first)
        return;
    const bool on = !first->enabled;
    change(on ? tr("Enable") : tr("Disable"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (m_selection.contains(clip.id))
                    clip.enabled = on;
    });
}

void Editor::labelSelected(const QString &label)
{
    change(tr("Label"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (m_selection.contains(clip.id))
                    clip.label = label;
    });
}

void Editor::nest(const QString &name)
{
    if (m_selection.isEmpty())
        return;
    edit::Ids made;
    change(tr("Nest"), [&](Project &project, Sequence &s) {
        qint64 from = edit::kEndless, to = 0;
        qint64 video = 0, audio = 0;
        QList<Track> tracks;
        for (const Track &track : std::as_const(s.tracks)) {
            Track copy = track;
            copy.id = track.id; /* places of sets name tracks by id: they stay right */
            copy.clips.removeIf([&](const Clip &clip) { return !m_selection.contains(clip.id); });
            copy.transitions.removeIf([&](const Transition &x) {
                return (x.left && !m_selection.contains(x.left)) || (x.right && !m_selection.contains(x.right));
            });
            for (const Clip &clip : std::as_const(copy.clips)) {
                from = std::min(from, clip.start);
                to = std::max(to, clip.end());
            }
            if (!copy.clips.isEmpty())
                (track.video ? video : audio) = (track.video ? video : audio) ? (track.video ? video : audio) : track.id;
            tracks.append(copy);
        }
        if (to <= from)
            return;
        Sequence inner;
        inner.id = new_uuid();
        inner.name = name.trimmed().isEmpty() ? tr("Nested sequence") : name;
        inner.width = s.width;
        inner.height = s.height;
        inner.rate = s.rate;
        for (Track &track : tracks) {
            for (Clip &clip : track.clips)
                clip.start -= from;
            for (Transition &x : track.transitions)
                x.at -= from;
        }
        inner.tracks = tracks;
        edit::settle(inner);
        for (Track &track : s.tracks)
            track.clips.removeIf([&](const Clip &clip) { return m_selection.contains(clip.id); });
        edit::settle(s);
        const QString outer = s.id;
        addSequence(project, inner); /* s is another place in memory from here on */
        const MediaItem item = project.media.last();
        Sequence &q = *project.sequence(outer);
        QList<edit::Placed> placed;
        Clip clip;
        clip.media = item.id;
        clip.start = from;
        clip.length = to - from;
        clip.link = video && audio ? project.newId() : 0;
        if (video) {
            clip.id = project.newId();
            placed.append({video, clip});
        }
        if (audio) {
            clip.id = project.newId();
            placed.append({audio, clip});
        }
        made = edit::place(project, q, placed, false);
    });
    select(made);
}

void Editor::setSpeed(double percent, bool reverse, bool keepPitch, bool ripple)
{
    if (m_selection.isEmpty())
        return;
    const edit::Ids clips = together(m_selection);
    change(tr("Speed"), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (clips.contains(clip.id) && !track.video) {
                    if (keepPitch)
                        clip.settings.remove(QStringLiteral("keep_pitch"));
                    else
                        clip.settings[QStringLiteral("keep_pitch")] = QStringLiteral("0");
                }
        edit::set_speed(project, s, clips, std::clamp(percent, 1.0, 10000.0) / 100, reverse, ripple);
    });
}

void Editor::replaceWithSource()
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item || m_selection.isEmpty()) {
        complain(tr("Open what is to come in the source monitor, and choose the clip it replaces."));
        return;
    }
    change(tr("Replace"), [&](Project &, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips)
                if (m_selection.contains(clip.id) && (track.video ? item->video : item->audio)) {
                    clip.media = item->id;
                    clip.name.clear();
                    clip.in = std::max(0.0, item->in);
                    clip.speed = 1;
                    clip.reverse = false;
                }
    });
}

/* From the playhead on, two seconds of the picture under it. */
void Editor::freezeHere()
{
    const Track *track = nullptr;
    const Clip *clip = nullptr;
    const Sequence *now = active();
    for (qsizetype i = now->tracks.size(); i-- > 0 && !clip;)
        if (const Track &t = now->tracks[i]; t.video && !t.locked && (t.target || (primary() && t.find(primary()->id))))
            if (const Clip *c = t.clipAt(m_position)) {
                clip = c;
                track = &t;
            }
    const MediaItem *item = clip ? std::as_const(m_project).item(clip->media) : nullptr;
    if (!item || item->kind != MediaKind::File) {
        complain(tr("There is no video clip under the playhead."));
        return;
    }
    const double at = clip->mediaTime(double(m_position), now->rate);
    const qint64 on = track->id;
    const Clip from = *clip;
    change(tr("Freeze"), [&](Project &project, Sequence &s) {
        Clip still = from;
        still.id = project.newId();
        still.link = 0;
        still.start = m_position;
        still.length = s.rate.frames(2);
        /* So slow that it stands. */
        still.in = at;
        still.speed = 1e-6;
        still.reverse = false;
        edit::place(project, s, {{on, still}}, true);
    });
}

void Editor::addTransition(const QString &wanted, bool audio)
{
    /* Without a name: the usual one. */
    const QString kind = !wanted.isEmpty() ? wanted : audio ? QStringLiteral("constant_power") : QStringLiteral("dissolve");
    const Sequence *now = active();
    const qint64 length = std::max<qint64>(2, now->rate.frames(1));
    qint64 made = 0;
    change(tr("Add a transition"), [&](Project &project, Sequence &s) {
        QList<QPair<qint64, qint64>> cuts;
        for (const Track &track : std::as_const(s.tracks)) {
            if (track.video == audio || track.locked)
                continue;
            if (!m_selection.isEmpty()) {
                for (const Clip &clip : track.clips)
                    if (m_selection.contains(clip.id))
                        cuts.append({track.id, std::abs(clip.end() - m_position) < std::abs(clip.start - m_position) ? clip.end() : clip.start});
            } else if (track.target) {
                qint64 best = -1;
                for (const Clip &clip : track.clips)
                    for (const qint64 edge : {clip.start, clip.end()})
                        if (best < 0 || std::abs(edge - m_position) < std::abs(best - m_position))
                            best = edge;
                if (best >= 0)
                    cuts.append({track.id, best});
            }
        }
        for (const auto &[track, at] : std::as_const(cuts))
            if (const qint64 id = edit::add_transition(project, s, track, at, kind, length, 0, 1))
                made = id;
    });
    if (made)
        selectTransition(made);
    else
        complain(tr("There is no cut here on the target tracks."));
}

void Editor::fitToFrame(bool fill)
{
    change(fill ? tr("Fill the frame") : tr("Fit in the frame"), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks)
            for (Clip &clip : track.clips) {
                if (!track.video || !m_selection.contains(clip.id))
                    continue;
                const MediaItem *item = std::as_const(project).item(clip.media);
                double scale = 100;
                if (fill && item && item->width > 0 && item->height > 0) {
                    const double a = double(s.width) / item->width, b = double(s.height) / item->height;
                    scale = 100 * std::max(a, b) / std::min(a, b);
                }
                for (const char *name : {"x", "y", "scale_x", "anchor_x", "anchor_y"})
                    clip.params.remove(QLatin1String(name));
                clip.params[QStringLiteral("scale")] = Param(scale);
            }
    });
}

void Editor::showInProject()
{
    if (const Clip *clip = primary())
        emit showMedia(clip->media);
}

} // namespace flux::vision
