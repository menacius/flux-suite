#include "montage.h"

#include "../media/frame-reader.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace flux::vision {

using edit::Ids;

namespace {

/* The same everywhere, unlike the library's distributions. */
class Chance {
public:
    explicit Chance(std::uint32_t seed) : m_engine(seed) {}
    double next() { return double(m_engine()) / 4294967296.0; }
    int below(int n) { return n > 0 ? std::min(n - 1, int(next() * n)) : 0; }

private:
    std::mt19937 m_engine;
};

} // namespace

std::vector<Pick> plan_cameras(const CameraPlan &plan, double length, const std::vector<std::vector<bool>> &speakers,
                               const std::vector<float> &level, const Beats &beats)
{
    std::vector<Pick> out;
    if (plan.angles <= 0 || length <= 0)
        return out;
    Chance chance(plan.seed);
    const double shortest = std::max(0.2, plan.shortest), longest = std::max(shortest * 1.5, plan.longest);
    std::vector<double> shown(std::size_t(plan.angles), -1e9); /* when each was last on */
    const auto cut = [&](double at, int angle) {
        if (!out.empty() && out.back().angle == angle)
            return;
        out.push_back({at, angle});
    };
    const auto is = [](const std::vector<int> &list, int angle) { return std::find(list.begin(), list.end(), angle) != list.end(); };
    /* Whether a camera stands, from just before a time to a little after. */
    const auto calm = [&](int angle, double at, double ahead = 1.0) {
        if (std::size_t(angle) >= plan.moving.size())
            return true;
        const std::vector<bool> &moving = plan.moving[std::size_t(angle)];
        for (std::size_t i = std::size_t(std::max(0.0, at - 0.25) / kLookStep); i < moving.size() && double(i) * kLookStep < at + ahead; ++i)
            if (moving[i])
                return false;
        return true;
    };
    /* How welcome it is for its size: another than what is on, those asked
     * for, and with strong music the close ones. */
    float mood = 0.7f;
    const auto size = [&](int angle, int now) {
        const bool close = is(plan.close, angle), wide = is(plan.wide, angle);
        if (!close && !wide)
            return 1.0;
        double value = plan.favour > 0 ? (close ? 2.5 : 0.3) : plan.favour < 0 ? (wide ? 2.5 : 0.3) : wide ? 0.8 : 1.0;
        if (!plan.favour && now >= 0 && is(close ? plan.close : plan.wide, now))
            value *= 0.5;
        if (mood > 0.85f || mood < 0.5f)
            value *= (mood > 0.85f) == close ? 1.5 : 0.7;
        return value;
    };
    /* Whether it is one there should be more of; of two cameras, the one
     * that is on can only give its place to the other, and it is how long
     * each stays that makes the difference. */
    const auto asked = [&](int angle) {
        const std::vector<int> &more = plan.favour > 0 ? plan.close : plan.wide, &less = plan.favour > 0 ? plan.wide : plan.close;
        return more.empty() ? !is(less, angle) : is(more, angle);
    };
    /* Of several, the one not seen for longest, with a little chance. */
    const auto pick = [&](const std::vector<int> &from, int now, double at, double ahead = 1.0) {
        int best = -1;
        double most = -1;
        for (const int angle : from) {
            if (angle < 0 || angle >= plan.angles || angle == now || !calm(angle, at, ahead))
                continue;
            const double value = std::min(120.0, at - shown[std::size_t(angle)]) * (0.6 + 0.8 * chance.next()) * size(angle, now) + 0.01;
            if (value > most) {
                most = value;
                best = angle;
            }
        }
        return best;
    };
    /* The first of them that stands, at a time or later; -1: none until then. */
    const auto find = [&](const std::vector<int> &from, int now, double &at, double until) {
        int to = pick(from, now, at);
        for (double t = at; to < 0 && !plan.moving.empty() && (t += kLookStep / 2) <= until;)
            if ((to = pick(from, now, t)) >= 0)
                at = t;
        return to;
    };
    std::vector<int> all;
    for (int i = 0; i < plan.angles; ++i)
        all.push_back(i);

    /* When a picture that came at a time has been on for long enough: a
     * quieter moment near there. */
    const auto enough = [&](double at, int angle) {
        const double part = !plan.favour || plan.onlyClose ? 0.25 + 0.6 * chance.next()
                            : asked(angle)                 ? 0.6 + 0.4 * chance.next()
                                                           : 0.15 * chance.next();
        const double next = at + shortest + (longest - shortest) * part;
        float lowest = 1e9f;
        double where = next;
        for (double t = std::max(at + shortest, next - 1.5); t < std::min(at + longest, next + 1.5); t += kLevelStep) {
            const std::size_t i = std::size_t(t / kLevelStep);
            if (i < level.size() && level[i] < lowest) {
                lowest = level[i];
                where = t;
            }
        }
        return where;
    };

    if (plan.by == CameraPlan::By::Still && plan.onlyClose && !plan.close.empty()) {
        std::vector<int> others;
        for (const int angle : all)
            if (!is(plan.close, angle))
                others.push_back(angle);
        const double last = length - shortest * 0.75;
        /* A close one that will stand for as long as a picture stays. */
        const auto standing = [&](int now, double at) { return pick(plan.close, now, at, shortest); };
        int now = standing(-1, 0);
        if (now < 0)
            now = pick(others, -1, 0);
        if (now < 0)
            now = std::clamp(plan.close.front(), 0, plan.angles - 1);
        cut(0, now);
        double since = 0, until = enough(0, now);
        for (double t = shortest; t <= last; t += kLookStep / 2) {
            if (t < since + shortest)
                continue;
            const bool close = is(plan.close, now);
            const std::size_t step = std::size_t(t / kLookStep);
            const bool moves = std::size_t(now) < plan.moving.size() && step < plan.moving[std::size_t(now)].size() &&
                               plan.moving[std::size_t(now)][step];
            int to = -1;
            if (!close || moves || t >= until)
                to = standing(now, t);
            if (to < 0 && moves)
                to = pick(others, now, t);
            if (to < 0)
                continue;
            shown[std::size_t(now)] = t;
            now = to;
            cut(t, now);
            since = t;
            until = enough(t, now);
        }
        return out;
    }

    if (plan.by != CameraPlan::By::Speaker) {
        double at = 0;
        int now = plan.wide.empty() ? 0 : std::clamp(plan.wide.front(), 0, plan.angles - 1);
        if (!calm(now, 0))
            if (const int other = pick(all, now, 0); other >= 0)
                now = other;
        cut(0, now);
        shown[std::size_t(now)] = 0;
        std::size_t beat = 0;
        while (true) {
            double next = 0;
            if (plan.by == CameraPlan::By::Music && !beats.times.empty()) {
                /* Fewer beats where the music is strong. */
                while (beat < beats.times.size() && beats.times[beat] < at + shortest)
                    ++beat;
                if (beat >= beats.times.size())
                    break;
                const float power = beat < beats.strength.size() ? beats.strength[beat] : 0.5f;
                int each = std::max(1, plan.beatsEach);
                if (power > 0.85f && each > 1 && chance.next() < 0.5)
                    each /= 2;
                else if (power < 0.5f)
                    each *= 2;
                if (plan.favour)
                    each = asked(now) ? each * 2 : std::max(1, each / 2);
                /* From the last cut, in whole groups. */
                const auto last = std::lower_bound(beats.times.begin(), beats.times.end(), at - 0.05);
                const auto after = [&](int count) { return std::max(beat, std::size_t(last - beats.times.begin()) + std::size_t(count)); };
                std::size_t to = after(each);
                /* Of what was asked for, three times what the other gets. */
                while (plan.favour && asked(now) && to < beats.times.size() && beats.times[to] - at < shortest * 3)
                    to = after(each *= 2);
                while (each > 1 && to < beats.times.size() && beats.times[to] - at > longest)
                    to = after(each /= 2);
                if (to >= beats.times.size())
                    break;
                next = beats.times[to];
                mood = power;
                /* A beat later, when every other camera moves. */
                while (to + 1 < beats.times.size() && std::none_of(all.begin(), all.end(), [&](int i) { return i != now && calm(i, next); }))
                    next = beats.times[++to];
            } else {
                next = enough(at, now);
                if (plan.by == CameraPlan::By::Still && std::size_t(now) < plan.moving.size()) {
                    const std::vector<bool> &moving = plan.moving[std::size_t(now)];
                    for (std::size_t i = std::size_t((at + shortest) / kLookStep); i < moving.size() && double(i) * kLookStep < next; ++i)
                        if (moving[i])
                            next = std::max(at + shortest, double(i) * kLookStep);
                }
            }
            if (next > length - shortest * 0.75)
                break;
            const int to = find(all, now, next, length - shortest * 0.75);
            if (to < 0)
                break;
            shown[std::size_t(now)] = next;
            now = to;
            cut(next, now);
            at = next;
        }
        return out;
    }

    /* Who has the floor, one value for every kLevelStep: -1 nobody, -2 more
     * than one. A few words over somebody do not take it. */
    const std::size_t count = std::size_t(std::ceil(length / kLevelStep));
    std::vector<int> floor(count, -1);
    for (std::size_t i = 0; i < count; ++i) {
        int talking = 0, who = -1;
        for (std::size_t s = 0; s < speakers.size(); ++s)
            if (i < speakers[s].size() && speakers[s][i]) {
                ++talking;
                who = int(s);
            }
        floor[i] = talking > 1 ? -2 : who;
    }
    struct Turn {
        double start, end;
        int who;
    };
    std::vector<Turn> turns;
    for (std::size_t i = 0; i < count;) {
        std::size_t end = i;
        while (end < count && floor[end] == floor[i])
            ++end;
        const Turn turn{double(i) * kLevelStep, double(end) * kLevelStep, floor[i]};
        i = end;
        const double lasts = turn.end - turn.start;
        const bool counts = turn.who >= 0 ? lasts >= 1.2 : turn.who == -2 ? lasts >= 2.0 : lasts >= 4.0;
        if (!counts || (!turns.empty() && turns.back().who == turn.who)) {
            if (!turns.empty())
                turns.back().end = turn.end;
            else if (counts)
                turns.push_back(turn);
            continue;
        }
        turns.push_back(turn);
    }
    if (turns.empty())
        turns.push_back({0, length, -1});
    turns.front().start = 0;
    const std::vector<int> &wide = plan.wide.empty() ? all : plan.wide;
    const auto angles_of = [&](int who) -> const std::vector<int> & {
        if (who < 0)
            return wide;
        return std::size_t(who) < plan.shows.size() && !plan.shows[std::size_t(who)].empty()
                   ? plan.shows[std::size_t(who)]
                   : wide;
    };
    const auto shows = [&](const std::vector<int> &list, int angle) {
        return std::find(list.begin(), list.end(), angle) != list.end();
    };
    int now = -1;
    double since = 0;
    const auto go = [&](double at, int angle) {
        if (angle < 0 || angle == now)
            return;
        if (now >= 0)
            shown[std::size_t(now)] = at;
        now = angle;
        since = at;
        cut(at, angle);
    };
    for (std::size_t t = 0; t < turns.size(); ++t) {
        const Turn &turn = turns[t];
        const std::vector<int> &mine = angles_of(turn.who);
        double at = t == 0 ? 0 : std::max(turn.start - plan.lead, 0.0);
        if (now < 0) {
            const int first = pick(mine, -1, 0);
            const int other = first >= 0 ? first : pick(all, -1, 0);
            go(0, other >= 0 ? other : mine.empty() ? 0 : std::clamp(mine.front(), 0, plan.angles - 1));
        } else if (!shows(mine, now)) {
            /* Not before the picture that is on has had its time. */
            at = std::max(at, since + shortest);
            if (at < turn.end - 0.5 && at < length - 0.5)
            {
                int to = find(mine, now, at, std::min(turn.end, length) - shortest);
                /* Theirs all move: everybody, rather than the one before. */
                if (to < 0 && !plan.moving.empty() && !shows(wide, now))
                    to = find(wide, now, at, std::min(turn.end, length) - shortest);
                go(at, to);
            }
        }
        /* A long one is broken up: the one who listens, everybody, or the
         * same from elsewhere; then back. */
        while (true) {
            double next = since + longest * (0.7 + 0.3 * chance.next());
            if (next + shortest > turn.end || next + shortest > length)
                break;
            std::vector<int> others;
            if (shows(mine, now)) {
                const bool away = chance.next() < std::clamp(plan.reaction * 2, 0.0, 1.0);
                for (const int angle : mine)
                    if (angle != now)
                        others.push_back(angle);
                if (away || others.empty()) {
                    others.insert(others.end(), plan.wide.begin(), plan.wide.end());
                    if (plan.reaction > 0)
                        for (std::size_t s = 0; s < plan.shows.size(); ++s)
                            if (int(s) != turn.who)
                                others.insert(others.end(), plan.shows[s].begin(), plan.shows[s].end());
                }
                const int to = find(others, now, next, std::min(turn.end, length) - shortest);
                if (to < 0)
                    break;
                go(next, to);
                if (!shows(mine, to)) {
                    /* Only a look. */
                    double back = next + shortest * (1.0 + 0.4 * chance.next());
                    if (back < turn.end - 0.5)
                    {
                        const int again = find(mine, now, back, std::min(turn.end, length) - 0.5);
                        go(back, again);
                    }
                }
            } else {
                const int to = find(mine, now, next, std::min(turn.end, length) - shortest);
                if (to < 0)
                    break;
                go(next, to);
            }
        }
    }
    return out;
}

Ids apply_cameras(Project &project, Sequence &sequence, qint64 clip, const std::vector<Pick> &picks,
                  const QStringList &cameras)
{
    Ids made;
    const Track *track = nullptr;
    const Clip *whole = std::as_const(sequence).clip(clip, &track);
    if (!whole || picks.empty() || track->locked)
        return made;
    const qint64 start = whole->start, end = whole->end(), row = track->id;
    /* The sound that goes with it stays whole. */
    const qint64 link = whole->link;
    const auto set = [&](qint64 frame, int angle) {
        const Track *on = std::as_const(sequence).track(row);
        const Clip *found = on ? on->clipAt(frame) : nullptr;
        Clip *c = found ? sequence.clip(found->id) : nullptr;
        if (!c)
            return;
        if (cameras.isEmpty())
            c->angle = angle;
        else
            c->settings[QStringLiteral("camera")] = cameras.value(angle);
        c->link = link;
        made.insert(c->id);
    };
    set(start, picks.front().angle);
    for (std::size_t i = 1; i < picks.size(); ++i) {
        const qint64 at = start + sequence.rate.frames(picks[i].start);
        if (at <= start || at >= end)
            continue;
        const Track *on = std::as_const(sequence).track(row);
        const Clip *under = on ? on->clipAt(at) : nullptr;
        if (!under)
            continue;
        if (under->start != at)
            edit::razor(project, sequence, at, {under->id});
        set(at, picks[i].angle);
    }
    return made;
}

int remove_quiet(Project &project, Sequence &sequence, const std::vector<Span> &quiet)
{
    int removed = 0;
    for (auto it = quiet.rbegin(); it != quiet.rend(); ++it) {
        const qint64 from = sequence.rate.frames(it->start), to = sequence.rate.frames(it->end);
        if (to - from < 2)
            continue;
        edit::extract(project, sequence, from, to);
        ++removed;
    }
    return removed;
}

std::vector<float> look(const QString &path, double duration, const std::atomic<bool> *stop)
{
    std::vector<float> out;
    if (duration <= 0)
        return out;
    FrameReader reader(path);
    constexpr int W = 96, H = 54;
    std::vector<float> last, now(W * H);
    double sharpest = 1e-6;
    std::vector<double> sharp, light, move;
    for (double t = 0; t < duration; t += kLookStep) {
        if (stop && *stop)
            return {};
        const FramePtr frame = reader.frame(t, true);
        if (!frame || frame->data.empty()) {
            sharp.push_back(0), light.push_back(0), move.push_back(0);
            continue;
        }
        const bool deep = frame->format == DXGI_FORMAT_P010 || frame->format == DXGI_FORMAT_R16G16B16A16_UNORM;
        const bool rgb = frame->format != DXGI_FORMAT_NV12 && frame->format != DXGI_FORMAT_P010;
        const std::size_t pixel = (rgb ? 4 : 1) * (deep ? 2 : 1), row = pixel * frame->width;
        const auto luma = [&](int x, int y) {
            const std::uint8_t *p = frame->data.data() + std::size_t(y) * row + std::size_t(x) * pixel;
            /* The green of RGB; the high byte of 16 bits. */
            return float(p[(rgb ? (deep ? 2 : 1) : 0) + (deep ? 1 : 0)]);
        };
        double edges = 0, sum = 0, change = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int px = std::clamp(int((x + 0.5) * frame->width / W), 1, int(frame->width) - 2);
                const int py = std::clamp(int((y + 0.5) * frame->height / H), 1, int(frame->height) - 2);
                const float v = luma(px, py);
                const float e = 4 * v - luma(px - 1, py) - luma(px + 1, py) - luma(px, py - 1) - luma(px, py + 1);
                now[std::size_t(y * W + x)] = v;
                edges += double(e) * e;
                sum += v;
            }
        if (!last.empty())
            for (std::size_t i = 0; i < now.size(); ++i)
                change += std::abs(now[i] - last[i]);
        last = now;
        sharp.push_back(std::log1p(edges / (W * H)));
        sharpest = std::max(sharpest, sharp.back());
        light.push_back(sum / (W * H));
        move.push_back(change / (W * H));
    }
    for (std::size_t i = 0; i < sharp.size(); ++i) {
        const double bright = std::clamp(1.0 - std::abs(light[i] - 118) / 118 * 0.9, 0.0, 1.0);
        /* Some movement is good, everything changing is a shake or a pan. */
        const double lively = move[i] < 12 ? 0.6 + move[i] / 30 : std::max(0.1, 1.0 - (move[i] - 12) / 40);
        out.push_back(float(0.5 * sharp[i] / sharpest + 0.25 * bright + 0.25 * lively));
    }
    return out;
}

std::vector<MontageShot> plan_montage(const std::vector<Source> &sources, const Beats &beats, double length, double fast,
                                std::uint32_t seed)
{
    std::vector<MontageShot> out;
    if (sources.empty() || length <= 0)
        return out;
    Chance chance(seed);
    /* Where the cuts are. */
    std::vector<double> cuts{0};
    const double usual = 5.0 - 4.0 * std::clamp(fast, 0.0, 1.0); /* seconds a picture stays */
    if (beats.times.size() > 4 && beats.tempo > 0) {
        const double beat = 60.0 / beats.tempo;
        int each = 1;
        while (each * beat * 1.45 < usual)
            each *= 2;
        std::size_t i = 0;
        while (i < beats.times.size() && beats.times[i] < 0.4 * usual)
            ++i;
        while (i < beats.times.size() && beats.times[i] < length - std::max(0.4, 0.4 * usual)) {
            cuts.push_back(beats.times[i]);
            const float power = i < beats.strength.size() ? beats.strength[i] : 0.5f;
            i += std::size_t(std::max(1, power > 0.88f && chance.next() < 0.4 ? each / 2 : power < 0.5f ? each * 2 : each));
        }
    } else {
        while (cuts.back() + usual * 1.5 < length)
            cuts.push_back(cuts.back() + usual * (0.75 + 0.5 * chance.next()));
    }
    cuts.push_back(length);

    /* Every source once around, in order, each time a part not shown yet. */
    std::vector<std::vector<Span>> used(sources.size());
    std::size_t next = 0;
    for (std::size_t c = 0; c + 1 < cuts.size(); ++c) {
        const double wanted = cuts[c + 1] - cuts[c];
        bool placed = false;
        for (std::size_t tried = 0; tried < sources.size() && !placed; ++tried) {
            const std::size_t at = (next + tried) % sources.size();
            const Source &source = sources[at];
            if (source.still) {
                out.push_back({source.media, 0, wanted});
                next = at + 1;
                placed = true;
                break;
            }
            /* Not from the very ends, where cameras are still being held. */
            const double edge = std::min(0.5, std::max(0.0, (source.duration - wanted) / 4));
            double best = -1, where = -1;
            for (double t = edge; t + wanted <= source.duration - edge + 1e-6; t += 0.25) {
                const bool taken = std::any_of(used[at].begin(), used[at].end(), [&](const Span &u) {
                    return t < u.end && t + wanted > u.start;
                });
                if (taken)
                    continue;
                double value = 0.5;
                if (!source.look.empty()) {
                    value = 0;
                    int n = 0;
                    for (double k = t; k < t + wanted; k += kLookStep, ++n)
                        value += source.look[std::min(source.look.size() - 1, std::size_t(k / kLookStep))];
                    value /= std::max(1, n);
                }
                value += 0.05 * chance.next();
                if (value > best) {
                    best = value;
                    where = t;
                }
            }
            if (where < 0)
                continue;
            used[at].push_back({where, where + wanted});
            out.push_back({source.media, where, wanted});
            next = at + 1;
            placed = true;
        }
        if (!placed) {
            /* All shown: from the beginning again; or none is long enough. */
            bool any = false;
            for (auto &u : used) {
                any = any || !u.empty();
                u.clear();
            }
            const auto longest = std::max_element(sources.begin(), sources.end(), [](const Source &a, const Source &b) {
                return a.duration < b.duration;
            });
            if (any && longest->duration >= wanted) {
                --c;
                continue;
            }
            if (longest->duration <= 0)
                break;
            out.push_back({longest->media, 0, std::min(wanted, longest->duration)});
        }
    }
    return out;
}

} // namespace flux::vision
