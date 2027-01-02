#include "edit.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace flux::vision::edit {

namespace {

bool stays(const Track &track) { return track.locked; }

/* The part of a clip from a frame on; its keyframes are in media time and stay
 * right. */
void start_at(Clip &clip, const Rate &rate, qint64 frame)
{
    clip.in = clip.mediaTime(double(frame), rate);
    clip.length = clip.end() - frame;
    clip.start = frame;
}

int index_of(const Track &track, qint64 clip)
{
    for (int i = 0; i < track.clips.size(); ++i)
        if (track.clips[i].id == clip)
            return i;
    return -1;
}

void sort(Track &track)
{
    std::stable_sort(track.clips.begin(), track.clips.end(),
                     [](const Clip &a, const Clip &b) { return a.start < b.start; });
}

/* Cuts every clip of a track that runs over a frame. */
void cut(Project &project, const Sequence &sequence, Track &track, qint64 frame)
{
    const int index = track.indexAt(frame);
    if (index < 0 || track.clips[index].start == frame)
        return;
    /* A graphic goes on to the ending it had: the cut is not one. */
    if (const MediaItem *item = std::as_const(project).item(track.clips[index].media);
        item && item->kind == MediaKind::Title)
        track.clips[index].settings[QStringLiteral("until")] =
            QString::number(title_until(track.clips[index], sequence.rate), 'g', 12);
    Clip right = track.clips[index];
    start_at(right, sequence.rate, frame);
    right.id = project.newId();
    Clip &left = track.clips[index];
    left.length = frame - left.start;
    for (Transition &x : track.transitions)
        if (x.left == left.id && x.at >= right.end())
            x.left = right.id;
    track.clips.insert(index + 1, right);
}

/* Moves everything of a track from a frame on. */
void shift(Track &track, qint64 from, qint64 by)
{
    for (Clip &clip : track.clips)
        if (clip.start >= from)
            clip.start = std::max<qint64>(0, clip.start + by);
}

void shift_markers(Sequence &sequence, qint64 from, qint64 by)
{
    for (Marker &marker : sequence.markers)
        if (marker.frame >= from)
            marker.frame = std::max(by < 0 ? from + by : 0, marker.frame + by);
    for (Caption &caption : sequence.captions)
        if (caption.start >= from)
            caption.start = std::max<qint64>(0, caption.start + by);
}

/* The words of a time that is taken away. */
void take_captions(Sequence &sequence, qint64 from, qint64 to)
{
    for (Caption &caption : sequence.captions) {
        const qint64 end = caption.end();
        if (end <= from || caption.start >= to)
            continue;
        if (caption.start < from) {
            caption.length = end > to ? end - to + from - caption.start : from - caption.start;
        } else {
            caption.start = to;
            caption.length = std::max<qint64>(0, end - to);
        }
    }
    sequence.captions.removeIf([](const Caption &caption) { return caption.length < 1; });
}

} // namespace

Handles handles(const Project &project, const Sequence &sequence, const Clip &clip)
{
    const MediaItem *item = project.item(clip.media);
    const double duration = item ? project.durationOf(*item) : 0;
    if (duration <= 0)
        return {};
    const double step = sequence.rate.seconds(1) * std::max(0.0001, clip.speed);
    const double last = clip.in + (clip.reverse ? -1 : 1) * double(clip.length) * step;
    const double before = clip.reverse ? duration - clip.in : clip.in;
    const double after = clip.reverse ? last : duration - last;
    const auto frames = [&](double seconds) { return std::max<qint64>(0, qint64(std::floor(seconds / step + 1e-3))); };
    return {frames(before), frames(after)};
}

Ids linked(const Sequence &sequence, const Ids &clips)
{
    Ids links, all = clips;
    for (const Track &track : sequence.tracks)
        for (const Clip &clip : track.clips)
            if (clip.link && clips.contains(clip.id))
                links.insert(clip.link);
    if (!links.isEmpty())
        for (const Track &track : sequence.tracks)
            for (const Clip &clip : track.clips)
                if (links.contains(clip.link))
                    all.insert(clip.id);
    return all;
}

void settle(Sequence &sequence)
{
    for (Track &track : sequence.tracks) {
        sort(track);
        QList<Transition> kept;
        for (Transition x : std::as_const(track.transitions)) {
            const Clip *left = x.left ? track.find(x.left) : nullptr;
            const Clip *right = x.right ? track.find(x.right) : nullptr;
            if (left && right && left->end() != right->start) {
                /* The cut came apart: it stays with neither. */
                continue;
            }
            if (!left && !right)
                continue;
            /* One of the two is gone: what is left fades to or from nothing. */
            if (!left) {
                x.left = 0;
                x.after += x.before;
                x.before = 0;
            }
            if (!right) {
                x.right = 0;
                x.before += x.after;
                x.after = 0;
            }
            x.at = left ? left->end() : right->start;
            if (!x.left && !x.alone) {
                /* Something else begins where it was alone? Then it is a cut. */
                for (const Clip &clip : std::as_const(track.clips))
                    if (clip.end() == x.at)
                        x.left = clip.id;
            }
            if (left)
                x.before = std::min(x.before, left->length);
            if (right)
                x.after = std::min(x.after, right->length);
            if (x.before + x.after < 1)
                continue;
            kept.append(x);
        }
        std::stable_sort(kept.begin(), kept.end(), [](const Transition &a, const Transition &b) {
            return a.at != b.at ? a.at < b.at : !a.right && b.right;
        });
        /* One to a cut, or a fade out and a fade in, and none over the next. */
        QList<Transition> clean;
        for (const Transition &x : std::as_const(kept)) {
            if (!clean.isEmpty() && clean.last().at == x.at && !(!clean.last().right && !x.left))
                clean.last() = x;
            else
                clean.append(x);
        }
        for (int i = 1; i < clean.size(); ++i)
            if (clean[i].start() < clean[i - 1].end()) {
                const qint64 middle = (clean[i - 1].at + clean[i].at) / 2;
                clean[i - 1].after = std::min(clean[i - 1].after, middle - clean[i - 1].at);
                clean[i].before = std::min(clean[i].before, clean[i].at - middle);
            }
        track.transitions = clean;
    }
}

void clear(Project &project, Sequence &sequence, Track &track, qint64 from, qint64 to)
{
    if (stays(track) || to <= from)
        return;
    cut(project, sequence, track, from);
    cut(project, sequence, track, to);
    track.clips.removeIf([&](const Clip &clip) { return clip.start >= from && clip.end() <= to; });
}

void open_gap(Project &project, Sequence &sequence, qint64 at, qint64 length, const Ids &tracks)
{
    for (Track &track : sequence.tracks) {
        if (stays(track) || !(track.sync || tracks.contains(track.id)))
            continue;
        cut(project, sequence, track, at);
        shift(track, at, length);
    }
    shift_markers(sequence, at, length);
}

void extract(Project &project, Sequence &sequence, qint64 from, qint64 to)
{
    for (Track &track : sequence.tracks) {
        if (stays(track) || !track.sync)
            continue;
        clear(project, sequence, track, from, to);
        shift(track, to, from - to);
    }
    take_captions(sequence, from, to);
    shift_markers(sequence, to, from - to);
    settle(sequence);
}

bool close_gap(Project &project, Sequence &sequence, qint64 id, qint64 at)
{
    const Track *track = std::as_const(sequence).track(id);
    if (!track || stays(*track) || track->clipAt(at))
        return false;
    qint64 from = 0, to = -1;
    for (const Clip &clip : track->clips) {
        if (clip.end() <= at)
            from = clip.end();
        else if (to < 0)
            to = clip.start;
    }
    if (to < 0)
        return false;
    /* The others only as far as they are empty there: nothing is lost. */
    for (const Track &other : std::as_const(sequence.tracks)) {
        if (stays(other) || (!other.sync && other.id != id))
            continue;
        for (const Clip &clip : other.clips)
            if (clip.start < to && clip.end() > from)
                from = std::min(to, std::max(from, clip.end()));
    }
    if (from >= to)
        return false;
    for (Track &other : sequence.tracks)
        if (!stays(other) && (other.sync || other.id == id))
            shift(other, to, from - to);
    shift_markers(sequence, to, from - to);
    settle(sequence);
    Q_UNUSED(project);
    return true;
}

Ids place(Project &project, Sequence &sequence, QList<Placed> clips, bool insert)
{
    Ids made;
    clips.removeIf([&](const Placed &placed) {
        const Track *track = std::as_const(sequence).track(placed.track);
        return !track || stays(*track) || placed.clip.length < 1;
    });
    if (clips.isEmpty())
        return made;
    if (insert) {
        qint64 from = clips.first().clip.start, to = from;
        Ids tracks;
        for (const Placed &placed : clips) {
            from = std::min(from, placed.clip.start);
            to = std::max(to, placed.clip.end());
            tracks.insert(placed.track);
        }
        open_gap(project, sequence, from, to - from, tracks);
    }
    for (Placed &placed : clips) {
        Track *track = sequence.track(placed.track);
        clear(project, sequence, *track, placed.clip.start, placed.clip.end());
        if (!placed.clip.id || sequence.clip(placed.clip.id))
            placed.clip.id = project.newId();
        made.insert(placed.clip.id);
        track->clips.append(placed.clip);
        sort(*track);
    }
    settle(sequence);
    return made;
}

bool razors(const Track &track, qint64 frame, const Ids &clips)
{
    const int index = track.indexAt(frame);
    return !stays(track) && index >= 0 && clips.contains(track.clips.at(index).id) && track.clips.at(index).start != frame;
}

Ids razor(Project &project, Sequence &sequence, qint64 frame, const Ids &clips)
{
    Ids made;
    QMap<qint64, qint64> links;
    for (Track &track : sequence.tracks) {
        if (!razors(track, frame, clips))
            continue;
        const int index = track.indexAt(frame);
        cut(project, sequence, track, frame);
        Clip &right = track.clips[index + 1];
        if (right.link) {
            if (!links.contains(right.link))
                links.insert(right.link, project.newId());
            right.link = links.value(right.link);
        }
        made.insert(right.id);
    }
    settle(sequence);
    return made;
}

bool move(Project &project, Sequence &sequence, const Ids &clips, qint64 by, int videoRows, int audioRows, bool insert)
{
    const QList<int> video = sequence.rows(true), audio = sequence.rows(false);
    QList<Placed> moved;
    qint64 first = kEndless;
    int up = videoRows, down = audioRows;
    /* As far across the tracks as all of them can go. */
    for (int row = 0; row < sequence.tracks.size(); ++row) {
        const Track &track = std::as_const(sequence.tracks)[row];
        for (const Clip &clip : track.clips) {
            if (!clips.contains(clip.id) || stays(track))
                continue;
            first = std::min(first, clip.start);
            const QList<int> &rows = track.video ? video : audio;
            int &across = track.video ? up : down;
            const int at = int(rows.indexOf(row));
            across = std::clamp(across, -at, int(rows.size()) - 1 - at);
        }
    }
    if (first == kEndless)
        return false;
    by = std::max(by, -first);
    if (!by && !up && !down)
        return false;
    QList<QPair<qint64, Transition>> joins;
    for (int row = 0; row < sequence.tracks.size(); ++row) {
        Track &track = sequence.tracks[row];
        if (stays(track))
            continue;
        /* Of a track with nothing chosen on it, the row across may not exist. */
        if (std::none_of(track.clips.cbegin(), track.clips.cend(),
                         [&](const Clip &clip) { return clips.contains(clip.id); }))
            continue;
        const QList<int> &rows = track.video ? video : audio;
        const int to = rows[rows.indexOf(row) + (track.video ? up : down)];
        const qint64 target = std::as_const(sequence.tracks)[to].id;
        for (const Clip &clip : std::as_const(track.clips))
            if (clips.contains(clip.id)) {
                Placed placed{target, clip};
                placed.clip.start += by;
                moved.append(placed);
            }
        /* Transitions go with the clips on both their sides. */
        for (const Transition &x : std::as_const(track.transitions))
            if ((!x.left || clips.contains(x.left)) && (!x.right || clips.contains(x.right))) {
                Transition y = x;
                y.at += by;
                joins.append({target, y});
            }
        track.clips.removeIf([&](const Clip &clip) { return clips.contains(clip.id); });
        track.transitions.removeIf([&](const Transition &x) {
            return (!x.left || clips.contains(x.left)) && (!x.right || clips.contains(x.right));
        });
    }
    place(project, sequence, moved, insert);
    for (const auto &[track, x] : joins)
        if (Track *to = sequence.track(track))
            to->transitions.append(x);
    settle(sequence);
    return true;
}

void remove(Project &project, Sequence &sequence, const Ids &clips, bool ripple)
{
    QList<QPair<qint64, qint64>> gaps;
    for (Track &track : sequence.tracks) {
        if (stays(track))
            continue;
        for (const Clip &clip : std::as_const(track.clips))
            if (clips.contains(clip.id))
                gaps.append({clip.start, clip.end()});
        track.clips.removeIf([&](const Clip &clip) { return clips.contains(clip.id); });
    }
    if (ripple && !gaps.isEmpty()) {
        std::sort(gaps.begin(), gaps.end());
        QList<QPair<qint64, qint64>> joined;
        for (const auto &gap : std::as_const(gaps)) {
            if (!joined.isEmpty() && gap.first <= joined.last().second)
                joined.last().second = std::max(joined.last().second, gap.second);
            else
                joined.append(gap);
        }
        for (auto gap = joined.crbegin(); gap != joined.crend(); ++gap) {
            /* Only where nothing else would be lost. */
            bool empty = true;
            for (const Track &track : std::as_const(sequence.tracks))
                if (track.sync && !stays(track))
                    for (const Clip &clip : track.clips)
                        empty = empty && !(clip.start < gap->second && clip.end() > gap->first);
            if (empty)
                extract(project, sequence, gap->first, gap->second);
        }
    }
    settle(sequence);
}

qint64 trim(Project &project, Sequence &sequence, qint64 id, Edge edge, qint64 by, Trim mode, bool withLinked)
{
    const Track *on = nullptr;
    const Clip *main = std::as_const(sequence).clip(id, &on);
    if (!main || stays(*on) || !by)
        return 0;
    const qint64 at = edge == Edge::Start ? main->start : main->end();
    /* The linked clips whose edge is at the same frame go with it. */
    Ids ids{id};
    if (withLinked)
        for (const qint64 other : linked(sequence, {id})) {
            const Track *track = nullptr;
            const Clip *clip = std::as_const(sequence).clip(other, &track);
            if (clip && !stays(*track) && (edge == Edge::Start ? clip->start : clip->end()) == at)
                ids.insert(other);
        }
    /* How far all of them can go. */
    qint64 low = -kEndless, high = kEndless;
    for (const qint64 other : std::as_const(ids)) {
        const Track *track = nullptr;
        const Clip &clip = *std::as_const(sequence).clip(other, &track);
        const int index = index_of(*track, other);
        const Handles room = handles(project, sequence, clip);
        const Clip *before = index > 0 ? &track->clips[index - 1] : nullptr;
        const Clip *after = index + 1 < track->clips.size() ? &track->clips[index + 1] : nullptr;
        if (edge == Edge::Start) {
            high = std::min(high, clip.length - 1);
            low = std::max(low, -room.before);
            if (mode == Trim::Roll && before && before->end() == clip.start) {
                low = std::max(low, 1 - before->length);
                high = std::min(high, handles(project, sequence, *before).after);
            } else if (mode != Trim::Ripple) {
                low = std::max(low, (before ? before->end() : 0) - clip.start);
            }
        } else {
            low = std::max(low, 1 - clip.length);
            high = std::min(high, room.after);
            if (mode == Trim::Roll && after && after->start == clip.end()) {
                high = std::min(high, after->length - 1);
                low = std::max(low, -handles(project, sequence, *after).before);
            } else if (mode != Trim::Ripple && after) {
                high = std::min(high, after->start - clip.end());
            }
        }
    }
    by = std::clamp(by, low, std::max(low, high));
    if (!by)
        return 0;
    if (edge == Edge::End)
        for (const qint64 other : std::as_const(ids))
            if (Clip *clip = sequence.clip(other))
                clip->settings.remove(QStringLiteral("until"));
    if (mode == Trim::Ripple) {
        /* Everything after the edge follows; what is on other tracks across it
         * is not cut, so it holds the edit back only by staying. */
        const qint64 length = edge == Edge::Start ? -by : by;
        const qint64 from = edge == Edge::Start ? main->end() : main->end();
        for (Track &track : sequence.tracks) {
            if (stays(track))
                continue;
            const bool own = std::any_of(track.clips.cbegin(), track.clips.cend(),
                                         [&](const Clip &clip) { return ids.contains(clip.id); });
            if (!own && !track.sync)
                continue;
            for (Clip &clip : track.clips) {
                if (ids.contains(clip.id)) {
                    if (edge == Edge::Start) {
                        const qint64 start = clip.start;
                        start_at(clip, sequence.rate, clip.start + by);
                        clip.start = start;
                    } else {
                        clip.length += by;
                    }
                }
            }
            if (length < 0) {
                /* Closing up: no further than what is before allows. */
                qint64 end = 0, room = -length;
                for (const Clip &clip : std::as_const(track.clips)) {
                    if (clip.start >= from) {
                        if (!own)
                            room = std::min(room, clip.start - end);
                        break;
                    }
                    end = clip.end();
                }
                if (own || room >= -length)
                    shift(track, from, length);
            } else {
                shift(track, from, length);
            }
        }
        shift_markers(sequence, from, length);
        settle(sequence);
        return by;
    }
    for (Track &track : sequence.tracks)
        for (int i = 0; i < track.clips.size(); ++i) {
            if (!ids.contains(std::as_const(track.clips)[i].id))
                continue;
            Clip &clip = track.clips[i];
            if (edge == Edge::Start) {
                Clip *before = i > 0 ? &track.clips[i - 1] : nullptr;
                if (mode == Trim::Roll && before && before->end() == clip.start)
                    before->length += by;
                start_at(clip, sequence.rate, clip.start + by);
            } else {
                Clip *after = i + 1 < track.clips.size() ? &track.clips[i + 1] : nullptr;
                if (mode == Trim::Roll && after && after->start == clip.end())
                    start_at(*after, sequence.rate, after->start + by);
                clip.length += by;
            }
        }
    settle(sequence);
    return by;
}

qint64 slip(Project &project, Sequence &sequence, const Ids &clips, qint64 by)
{
    for (const Track &track : std::as_const(sequence.tracks))
        for (const Clip &clip : track.clips)
            if (clips.contains(clip.id) && !stays(track)) {
                const Handles room = handles(project, sequence, clip);
                by = std::clamp(by, -room.before, room.after);
            }
    if (!by)
        return 0;
    for (Track &track : sequence.tracks)
        for (Clip &clip : track.clips)
            if (clips.contains(clip.id) && !stays(track))
                clip.in = clip.mediaTime(double(clip.start + by), sequence.rate);
    return by;
}

qint64 slide(Project &project, Sequence &sequence, qint64 id, qint64 by)
{
    Ids ids = linked(sequence, {id});
    qint64 low = -kEndless, high = kEndless;
    for (const Track &track : std::as_const(sequence.tracks))
        for (int i = 0; i < track.clips.size(); ++i) {
            const Clip &clip = track.clips[i];
            if (!ids.contains(clip.id))
                continue;
            if (stays(track))
                return 0;
            const Clip *before = i > 0 ? &track.clips[i - 1] : nullptr;
            const Clip *after = i + 1 < track.clips.size() ? &track.clips[i + 1] : nullptr;
            if (before && before->end() == clip.start) {
                low = std::max(low, 1 - before->length);
                high = std::min(high, handles(project, sequence, *before).after);
            } else {
                low = std::max(low, (before ? before->end() : 0) - clip.start);
            }
            if (after && after->start == clip.end()) {
                high = std::min(high, after->length - 1);
                low = std::max(low, -handles(project, sequence, *after).before);
            } else if (after) {
                high = std::min(high, after->start - clip.end());
            }
        }
    by = std::clamp(by, low, std::max(low, high));
    if (!by)
        return 0;
    for (Track &track : sequence.tracks)
        for (int i = 0; i < track.clips.size(); ++i) {
            if (!ids.contains(std::as_const(track.clips)[i].id))
                continue;
            const qint64 start = std::as_const(track.clips)[i].start, end = std::as_const(track.clips)[i].end();
            if (i > 0 && std::as_const(track.clips)[i - 1].end() == start)
                track.clips[i - 1].length += by;
            if (i + 1 < track.clips.size() && std::as_const(track.clips)[i + 1].start == end)
                start_at(track.clips[i + 1], sequence.rate, end + by);
            track.clips[i].start += by;
        }
    settle(sequence);
    return by;
}

qint64 stretch(Project &project, Sequence &sequence, qint64 id, Edge edge, qint64 by, bool withLinked)
{
    Ids ids = withLinked ? linked(sequence, {id}) : Ids{id};
    qint64 low = -kEndless, high = kEndless;
    for (const Track &track : std::as_const(sequence.tracks))
        for (int i = 0; i < track.clips.size(); ++i) {
            const Clip &clip = track.clips[i];
            if (!ids.contains(clip.id))
                continue;
            if (stays(track))
                return 0;
            const Clip *before = i > 0 ? &track.clips[i - 1] : nullptr;
            const Clip *after = i + 1 < track.clips.size() ? &track.clips[i + 1] : nullptr;
            if (edge == Edge::Start) {
                low = std::max(low, (before ? before->end() : 0) - clip.start);
                high = std::min(high, clip.length - 1);
            } else {
                low = std::max(low, 1 - clip.length);
                if (after)
                    high = std::min(high, after->start - clip.end());
            }
        }
    by = std::clamp(by, low, std::max(low, high));
    if (!by)
        return 0;
    for (Track &track : sequence.tracks)
        for (Clip &clip : track.clips)
            if (ids.contains(clip.id)) {
                const qint64 length = clip.length + (edge == Edge::Start ? -by : by);
                clip.speed = std::clamp(clip.speed * double(clip.length) / double(length), 0.01, 100.0);
                clip.length = length;
                if (edge == Edge::Start)
                    clip.start += by;
            }
    settle(sequence);
    Q_UNUSED(project);
    return by;
}

void set_speed(Project &project, Sequence &sequence, const Ids &clips, double speed, bool reverse, bool ripple)
{
    speed = std::clamp(speed, 0.01, 100.0);
    for (Track &track : sequence.tracks) {
        if (stays(track))
            continue;
        for (int i = 0; i < track.clips.size(); ++i) {
            if (!clips.contains(std::as_const(track.clips)[i].id))
                continue;
            Clip &clip = track.clips[i];
            const double span = double(clip.length) * sequence.rate.seconds(1) * clip.speed;
            if (reverse != clip.reverse) {
                /* The same part of the media, from its other end. */
                clip.in += (clip.reverse ? -1 : 1) * span;
                clip.reverse = reverse;
            }
            const qint64 before = clip.length, end = clip.end();
            clip.speed = speed;
            clip.length = std::max<qint64>(1, sequence.rate.frames(span / speed));
            const qint64 room = i + 1 < track.clips.size() ? std::as_const(track.clips)[i + 1].start - clip.start : kEndless;
            if (ripple) {
                shift(track, end, clip.length - before);
            } else {
                clip.length = std::min(clip.length, room);
            }
        }
    }
    settle(sequence);
    Q_UNUSED(project);
}

qint64 add_transition(Project &project, Sequence &sequence, qint64 id, qint64 at, const QString &kind, qint64 length,
                      int align, qint64 reach)
{
    Track *track = sequence.track(id);
    if (!track || stays(*track) || length < 1)
        return 0;
    qint64 best = -1, distance = reach + 1;
    for (const Clip &clip : std::as_const(track->clips))
        for (const qint64 edge : {clip.start, clip.end()})
            if (std::abs(edge - at) < distance) {
                distance = std::abs(edge - at);
                best = edge;
            }
    if (best < 0)
        return 0;
    const Clip *left = nullptr, *right = nullptr;
    for (const Clip &clip : std::as_const(track->clips)) {
        if (clip.end() == best)
            left = &clip;
        if (clip.start == best)
            right = &clip;
    }
    Transition x;
    x.id = project.newId();
    x.kind = kind;
    x.at = best;
    x.left = left ? left->id : 0;
    x.right = right ? right->id : 0;
    if (left && right) {
        x.before = align < 0 ? length : align > 0 ? 0 : length / 2;
        x.after = length - x.before;
        /* No longer than the clips themselves. What the media does not have
         * past the cut holds its last picture. */
        x.before = std::min(x.before, left->length);
        x.after = std::min(x.after, right->length);
    } else if (left) {
        x.before = std::min(length, left->length);
    } else {
        x.after = std::min(length, right->length);
    }
    track->transitions.removeIf([&](const Transition &other) { return other.at == best; });
    track->transitions.append(x);
    settle(sequence);
    return x.id;
}

void resize_transition(Sequence &sequence, qint64 id, qint64 before, qint64 after)
{
    for (Track &track : sequence.tracks)
        for (Transition &x : track.transitions)
            if (x.id == id && !stays(track)) {
                x.before = x.left ? std::max<qint64>(0, before) : 0;
                x.after = x.right ? std::max<qint64>(0, after) : 0;
                if (x.before + x.after < 1)
                    (x.left ? x.before : x.after) = 1;
                settle(sequence);
                return;
            }
}

const Transition *fade_of(const Track &track, qint64 clip, Edge edge, bool *shared)
{
    for (const Transition &x : track.transitions) {
        if ((edge == Edge::Start ? x.right : x.left) != clip)
            continue;
        const bool both = x.left && x.right;
        if (shared)
            *shared = both;
        return both ? nullptr : &x;
    }
    if (shared)
        *shared = false;
    return nullptr;
}

qint64 set_fade(Project &project, Sequence &sequence, qint64 id, Edge edge, qint64 length, const QString &kind,
                std::optional<double> curve)
{
    for (Track &track : sequence.tracks) {
        const Clip *clip = std::as_const(track).find(id);
        if (!clip)
            continue;
        bool shared = false;
        const Transition *now = fade_of(track, id, edge, &shared);
        if (stays(track) || shared)
            return 0;
        /* As far as what the clip has at its other end. */
        qint64 room = clip->length;
        for (const Transition &x : std::as_const(track.transitions))
            if ((edge == Edge::Start ? x.left : x.right) == id)
                room -= edge == Edge::Start ? x.before : x.after;
        length = std::clamp<qint64>(length, 0, std::max<qint64>(0, room));
        Transition x = now ? *now : Transition{};
        if (!now) {
            x.id = project.newId();
            x.kind = kind;
        }
        x.alone = true;
        if (curve)
            x.curve = std::clamp(*curve, -100.0, 100.0);
        x.at = edge == Edge::Start ? clip->start : clip->end();
        (edge == Edge::Start ? x.right : x.left) = id;
        (edge == Edge::Start ? x.after : x.before) = length;
        track.transitions.removeIf([&](const Transition &other) { return other.id == x.id; });
        if (length)
            track.transitions.append(x);
        settle(sequence);
        return length;
    }
    return 0;
}

qint64 beside_fade(const Track &track, const Transition &fade)
{
    if (fade.left && fade.right)
        return 0;
    for (const Clip &clip : track.clips)
        if (fade.left ? clip.start == fade.at : clip.end() == fade.at)
            return clip.id;
    return 0;
}

bool join_fade(Sequence &sequence, qint64 id)
{
    for (Track &track : sequence.tracks)
        for (const Transition &x : std::as_const(track.transitions)) {
            if (x.id != id)
                continue;
            const qint64 other = beside_fade(track, x);
            if (stays(track) || !other)
                return false;
            Transition both = x;
            both.alone = false;
            if (x.left)
                both.curve = -x.curve; /* one that stays longer comes later to the next */
            (x.left ? both.right : both.left) = other;
            const Transition *there = fade_of(track, other, x.left ? Edge::Start : Edge::End);
            if (there)
                (x.left ? both.after : both.before) = x.left ? there->after : there->before;
            else {
                const qint64 length = std::max<qint64>(2, x.before + x.after);
                both.before = length / 2;
                both.after = length - both.before;
            }
            both.before = std::min(both.before, track.find(both.left)->length);
            both.after = std::min(both.after, track.find(both.right)->length);
            const qint64 gone = there ? there->id : 0;
            track.transitions.removeIf([&](const Transition &y) { return y.id == id || (gone && y.id == gone); });
            track.transitions.append(both);
            settle(sequence);
            return true;
        }
    return false;
}

bool part_transition(Project &project, Sequence &sequence, qint64 id)
{
    for (Track &track : sequence.tracks)
        for (Transition &x : track.transitions) {
            if (x.id != id)
                continue;
            if (stays(track) || !x.left || !x.right)
                return false;
            Transition in = x;
            x.alone = in.alone = true;
            if (x.before) {
                x.right = x.after = 0;
                x.curve = -x.curve;
                in.left = in.before = 0;
                in.id = project.newId();
                if (in.after)
                    track.transitions.append(in); /* x is another place in memory from here on */
            } else {
                x.left = 0;
            }
            settle(sequence);
            return true;
        }
    return false;
}

QList<qint64> snap_points(const Sequence &sequence, const Ids &leaveOut)
{
    QSet<qint64> points{0};
    for (const Track &track : sequence.tracks)
        for (const Clip &clip : track.clips)
            if (!leaveOut.contains(clip.id)) {
                points.insert(clip.start);
                points.insert(clip.end());
            }
    for (const Marker &marker : sequence.markers) {
        points.insert(marker.frame);
        if (marker.length)
            points.insert(marker.frame + marker.length);
    }
    if (sequence.in >= 0)
        points.insert(sequence.in);
    if (sequence.out >= 0)
        points.insert(sequence.out);
    QList<qint64> list(points.begin(), points.end());
    std::sort(list.begin(), list.end());
    return list;
}

void name_tracks(Sequence &sequence)
{
    int video = 0, audio = 0;
    for (Track &track : sequence.tracks) {
        const int n = track.video ? ++video : ++audio;
        /* One the user named keeps its name. */
        static const QRegularExpression usual(QStringLiteral("^([VA]\\d+)?$"));
        if (usual.match(track.name).hasMatch())
            track.name = QLatin1Char(track.video ? 'V' : 'A') + QString::number(n);
    }
}

qint64 free_row_after(Project &project, Sequence &sequence, qint64 track, qint64 start, qint64 end)
{
    bool after = false;
    for (const Track &row : std::as_const(sequence.tracks)) {
        if (after && !row.video && !row.locked &&
            std::none_of(row.clips.begin(), row.clips.end(), [&](const Clip &c) { return c.start < end && c.end() > start; }))
            return row.id;
        after = after || row.id == track;
    }
    return add_track(project, sequence, false);
}

qint64 add_track(Project &project, Sequence &sequence, bool video)
{
    Track track;
    track.id = project.newId();
    track.video = video;
    track.target = false;
    int at = int(sequence.tracks.size());
    if (video)
        for (at = 0; at < sequence.tracks.size() && std::as_const(sequence.tracks)[at].video;)
            ++at;
    sequence.tracks.insert(at, track);
    name_tracks(sequence);
    return track.id;
}

Sequence make_sequence(Project &project, const QString &name, int width, int height, Rate rate, int video, int audio)
{
    Sequence sequence;
    sequence.id = new_uuid();
    sequence.name = name;
    sequence.width = width;
    sequence.height = height;
    sequence.rate = rate;
    for (int i = 0; i < video + audio; ++i) {
        Track *track = sequence.track(add_track(project, sequence, i < video));
        track->target = i == 0 || i == video;
    }
    return sequence;
}

} // namespace flux::vision::edit
