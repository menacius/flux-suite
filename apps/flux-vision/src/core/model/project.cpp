#include "project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <functional>

namespace flux::vision {

namespace {

constexpr int kFormat = 1;

QString s(const char *text) { return QString::fromLatin1(text); }

} // namespace

/* ---- rates and time ---- */

qint64 Rate::frames(double seconds) const { return qint64(std::llround(seconds * num / std::max(1, den))); }

qint64 Rate::framesFloor(double seconds) const
{
    /* A time that came from a frame is that frame, whatever the rounding. */
    return qint64(std::floor(seconds * num / std::max(1, den) + 1e-6));
}

Rate Rate::of(double fps)
{
    if (!(fps > 0) || !std::isfinite(fps))
        return {};
    const double whole = std::round(fps);
    if (std::abs(fps - whole) < 0.002)
        return {int(whole), 1};
    if (std::abs(fps - whole * 1000.0 / 1001.0) < 0.004)
        return {int(whole) * 1000, 1001};
    return {int(std::lround(fps * 1000.0)), 1000};
}

namespace {

/* Drop frame: 29.97 and 59.94 count without some numbers, to keep up with the
 * clock. */
int dropped(const Rate &rate)
{
    if (rate.den != 1001)
        return 0;
    const int nominal = int(std::lround(rate.fps()));
    return nominal == 30 ? 2 : nominal == 60 ? 4 : 0;
}

} // namespace

QString timecode(qint64 frame, const Rate &rate)
{
    const bool negative = frame < 0;
    qint64 f = std::abs(frame);
    const qint64 nominal = std::max<qint64>(1, std::lround(rate.fps()));
    const int drop = dropped(rate);
    if (drop) {
        const qint64 perMinute = nominal * 60 - drop, perTen = nominal * 600 - 9 * drop;
        const qint64 tens = f / perTen, rest = f % perTen;
        f += 9 * drop * tens;
        if (rest >= nominal * 60)
            f += drop * (1 + (rest - nominal * 60) / perMinute);
    }
    const auto two = [](qint64 n) { return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')); };
    return (negative ? s("-") : QString()) + two(f / (nominal * 3600)) + QLatin1Char(':') +
           two(f / (nominal * 60) % 60) + QLatin1Char(':') + two(f / nominal % 60) +
           QLatin1Char(drop ? ';' : ':') + two(f % nominal);
}

qint64 parse_timecode(const QString &typed, const Rate &rate, qint64 now)
{
    QString text = typed.trimmed();
    if (text.isEmpty())
        return -1;
    int sign = 0;
    if (text.startsWith(QLatin1Char('+')) || text.startsWith(QLatin1Char('-'))) {
        sign = text.startsWith(QLatin1Char('+')) ? 1 : -1;
        text = text.mid(1);
    }
    for (QChar &c : text)
        if (c == QLatin1Char(';') || c == QLatin1Char('.') || c == QLatin1Char(','))
            c = QLatin1Char(':');
    QStringList parts;
    if (text.contains(QLatin1Char(':'))) {
        parts = text.split(QLatin1Char(':'));
    } else {
        /* Digits, two by two from the right. "+30" is thirty frames. */
        if (sign && text.size() <= 3) {
            bool ok = false;
            const qint64 frames = text.toLongLong(&ok);
            return ok ? std::max<qint64>(0, now + sign * frames) : -1;
        }
        for (; text.size() > 2; text.chop(2))
            parts.prepend(text.right(2));
        parts.prepend(text);
    }
    if (parts.size() > 4)
        return -1;
    while (parts.size() < 4)
        parts.prepend(s("0"));
    qint64 n[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        n[i] = parts[i].isEmpty() ? 0 : parts[i].toLongLong(&ok);
        if ((!ok && !parts[i].isEmpty()) || n[i] < 0)
            return -1;
    }
    const qint64 nominal = std::max<qint64>(1, std::lround(rate.fps()));
    qint64 frame = ((n[0] * 60 + n[1]) * 60 + n[2]) * nominal + n[3];
    if (const int drop = dropped(rate)) {
        const qint64 minutes = n[0] * 60 + n[1];
        frame -= drop * (minutes - minutes / 10);
    }
    return std::max<qint64>(0, sign ? now + sign * frame : frame);
}

/* ---- keyframes ---- */

double Param::at(double time) const
{
    if (keys.isEmpty())
        return value;
    if (time <= keys.first().time)
        return keys.first().value;
    if (time >= keys.last().time)
        return keys.last().value;
    const auto next = std::upper_bound(keys.begin(), keys.end(), time,
                                       [](double t, const Key &key) { return t < key.time; });
    const Key &b = *next, &a = *(next - 1);
    if (a.ease == Ease::Hold || b.time <= a.time)
        return a.value;
    double t = (time - a.time) / (b.time - a.time);
    if (a.ease == Ease::Smooth)
        t = t * t * (3.0 - 2.0 * t);
    else if (a.ease == Ease::Start)
        t = t * t;
    else if (a.ease == Ease::End)
        t = t * (2.0 - t);
    return a.value + (b.value - a.value) * t;
}

void Param::addKey(double time, double v, Ease ease)
{
    for (Key &key : keys)
        if (std::abs(key.time - time) < 1e-4) {
            key.value = v;
            return;
        }
    const auto at = std::upper_bound(keys.begin(), keys.end(), time,
                                     [](double t, const Key &key) { return t < key.time; });
    keys.insert(at, Key{time, v, ease});
}

void Param::set(double time, double v)
{
    if (animated())
        addKey(time, v);
    else
        value = v;
}

bool Param::removeKey(double time)
{
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - time) < 1e-4) {
            const double last = keys[i].value;
            keys.removeAt(i);
            if (keys.isEmpty())
                value = last;
            return true;
        }
    return false;
}

ChannelMap channel_map(const QString &text)
{
    ChannelMap map;
    const QStringList sides = text.split(QLatin1Char(';'));
    if (sides.size() != 2)
        return map;
    map.set = true;
    for (int side = 0; side < 2; ++side)
        for (const QString &one : sides[side].split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            const QStringList parts = one.split(QLatin1Char('.'));
            bool a = false, b = false;
            const ChannelRef ref{parts.value(0).toInt(&a), parts.value(1).toInt(&b)};
            if (a && b && ref.stream >= 0 && ref.channel >= 0 && !map.sides[side].contains(ref))
                map.sides[side].append(ref);
        }
    return map;
}

QString channel_text(const ChannelMap &map)
{
    if (!map.set)
        return {};
    QStringList sides;
    for (const QList<ChannelRef> &side : map.sides) {
        QStringList list;
        for (const ChannelRef &ref : side)
            list << QStringLiteral("%1.%2").arg(ref.stream).arg(ref.channel);
        sides << list.join(QLatin1Char('+'));
    }
    return sides.join(QLatin1Char(';'));
}

double clip_param_default(const QString &name)
{
    return name == QLatin1String("scale") || name == QLatin1String("scale_x") || name == QLatin1String("opacity")
               ? 100.0
               : 0.0;
}

Param Clip::paramOf(const QString &name) const { return params.value(name, Param(clip_param_default(name))); }

double Clip::param(const QString &name, double time) const
{
    const auto found = params.constFind(name);
    return found == params.constEnd() ? clip_param_default(name) : found->at(time);
}

/* ---- media kinds ---- */

namespace {
constexpr const char *kMediaKinds[] = {"file",     "image",    "color", "bars",       "adjustment",
                                       "sequence", "multicam", "title", "virtual_set", "text"};
}

const char *media_kind_id(MediaKind kind) { return kMediaKinds[int(kind)]; }

MediaKind media_kind_from_id(const QString &id)
{
    for (int i = 0; i < int(std::size(kMediaKinds)); ++i)
        if (id == QLatin1String(kMediaKinds[i]))
            return MediaKind(i);
    return MediaKind::File;
}

/* ---- finding things ---- */

int Track::indexAt(qint64 frame) const
{
    const auto next = std::upper_bound(clips.begin(), clips.end(), frame,
                                       [](qint64 f, const Clip &clip) { return f < clip.start; });
    if (next == clips.begin())
        return -1;
    const int index = int(next - clips.begin()) - 1;
    return clips[index].end() > frame ? index : -1;
}

const Clip *Track::clipAt(qint64 frame) const
{
    const int index = indexAt(frame);
    return index < 0 ? nullptr : &clips[index];
}

const Clip *Track::find(qint64 clip) const
{
    for (const Clip &c : clips)
        if (c.id == clip)
            return &c;
    return nullptr;
}

Clip *Track::find(qint64 clip)
{
    for (int i = 0; i < clips.size(); ++i)
        if (std::as_const(clips)[i].id == clip)
            return &clips[i];
    return nullptr;
}

qint64 Sequence::length() const
{
    qint64 end = 0;
    for (const Track &track : tracks)
        end = std::max(end, track.end());
    return end;
}

double Transition::through(double t) const
{
    t = std::clamp(t, 0.0, 1.0);
    if (curve == 0)
        return t;
    const double power = std::exp2(-std::clamp(curve, -100.0, 100.0) / 50);
    return right ? std::pow(t, power) : 1 - std::pow(1 - t, power);
}

const Track *Sequence::track(qint64 id) const
{
    for (const Track &t : tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

Track *Sequence::track(qint64 id)
{
    for (int i = 0; i < tracks.size(); ++i)
        if (std::as_const(tracks)[i].id == id)
            return &tracks[i];
    return nullptr;
}

const Clip *Sequence::clip(qint64 id, const Track **on) const
{
    for (const Track &t : tracks)
        if (const Clip *found = t.find(id)) {
            if (on)
                *on = &t;
            return found;
        }
    return nullptr;
}

Clip *Sequence::clip(qint64 id, Track **on)
{
    for (int i = 0; i < tracks.size(); ++i) {
        if (!std::as_const(tracks)[i].find(id))
            continue;
        if (on)
            *on = &tracks[i];
        return tracks[i].find(id);
    }
    return nullptr;
}

QList<int> Sequence::rows(bool video) const
{
    QList<int> list;
    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i].video == video)
            list << i;
    return list;
}

const MediaItem *Project::item(const QString &id) const
{
    for (const MediaItem &m : media)
        if (m.id == id)
            return &m;
    return nullptr;
}

MediaItem *Project::item(const QString &id)
{
    for (int i = 0; i < media.size(); ++i)
        if (std::as_const(media)[i].id == id)
            return &media[i];
    return nullptr;
}

const Sequence *Project::sequence(const QString &id) const
{
    for (const Sequence &q : sequences)
        if (q.id == id)
            return &q;
    return nullptr;
}

Sequence *Project::sequence(const QString &id)
{
    for (int i = 0; i < sequences.size(); ++i)
        if (std::as_const(sequences)[i].id == id)
            return &sequences[i];
    return nullptr;
}

const Caption *Sequence::captionAt(qint64 frame) const
{
    for (const Caption &caption : captions)
        if (frame >= caption.start && frame < caption.end())
            return &caption;
    return nullptr;
}

bool Project::nests(const QString &outer, const QString &inner) const
{
    QSet<QString> seen;
    const std::function<bool(const QString &)> contains = [&](const QString &id) -> bool {
        if (id == outer)
            return true;
        if (seen.contains(id))
            return false;
        seen.insert(id);
        const Sequence *q = sequence(id);
        if (!q)
            return false;
        for (const Track &track : q->tracks)
            for (const Clip &clip : track.clips)
                if (const MediaItem *m = item(clip.media); m && !m->sequence.isEmpty() && contains(m->sequence))
                    return true;
        return false;
    };
    return contains(inner);
}

double Project::durationOf(const MediaItem &m) const
{
    if (!m.sequence.isEmpty()) {
        const Sequence *q = sequence(m.sequence);
        return q ? q->rate.seconds(q->length()) : 0;
    }
    if (m.kind == MediaKind::Multicam) {
        double end = 0;
        for (const Angle &angle : m.angles)
            if (const MediaItem *file = item(angle.media))
                end = std::max(end, angle.offset + file->duration);
        return end;
    }
    return m.duration;
}

/* ---- the file ---- */

namespace {

QJsonObject to_json(const Param &p)
{
    QJsonObject o{{s("v"), p.value}};
    if (!p.keys.isEmpty()) {
        QJsonArray keys;
        for (const Key &key : p.keys)
            keys.append(QJsonArray{key.time, key.value, int(key.ease)});
        o.insert(s("k"), keys);
    }
    return o;
}

Param param_of(const QJsonValue &value)
{
    Param p;
    const QJsonObject o = value.toObject();
    p.value = o.value(s("v")).toDouble();
    for (const QJsonValue &k : o.value(s("k")).toArray()) {
        const QJsonArray a = k.toArray();
        p.keys.append(Key{a.at(0).toDouble(), a.at(1).toDouble(), Ease(std::clamp(a.at(2).toInt(), 0, 4))});
    }
    std::stable_sort(p.keys.begin(), p.keys.end(), [](const Key &a, const Key &b) { return a.time < b.time; });
    return p;
}

QJsonObject to_json(const QMap<QString, Param> &map)
{
    QJsonObject o;
    for (auto it = map.begin(); it != map.end(); ++it)
        o.insert(it.key(), to_json(it.value()));
    return o;
}

QMap<QString, Param> params_of(const QJsonValue &value)
{
    QMap<QString, Param> map;
    const QJsonObject o = value.toObject();
    for (auto it = o.begin(); it != o.end(); ++it)
        map.insert(it.key(), param_of(it.value()));
    return map;
}

QJsonObject to_json(const QMap<QString, QString> &map)
{
    QJsonObject o;
    for (auto it = map.begin(); it != map.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QMap<QString, QString> texts_of(const QJsonValue &value)
{
    QMap<QString, QString> map;
    const QJsonObject o = value.toObject();
    for (auto it = o.begin(); it != o.end(); ++it)
        map.insert(it.key(), it.value().toString());
    return map;
}

QJsonArray to_json(const QList<Effect> &effects)
{
    QJsonArray a;
    for (const Effect &e : effects)
        a.append(QJsonObject{{s("id"), e.id},
                             {s("kind"), e.kind},
                             {s("enabled"), e.enabled},
                             {s("params"), to_json(e.params)},
                             {s("text"), to_json(e.text)}});
    return a;
}

QList<Effect> effects_of(const QJsonValue &value)
{
    QList<Effect> list;
    for (const QJsonValue &v : value.toArray()) {
        const QJsonObject o = v.toObject();
        list.append(Effect{o.value(s("id")).toInteger(), o.value(s("kind")).toString(), o.value(s("enabled")).toBool(true),
                           params_of(o.value(s("params"))), texts_of(o.value(s("text")))});
    }
    return list;
}

QJsonObject to_json(const Clip &c)
{
    QJsonObject o{{s("id"), c.id},       {s("media"), c.media}, {s("start"), c.start}, {s("length"), c.length},
                  {s("in"), c.in}};
    if (!c.name.isEmpty())
        o.insert(s("name"), c.name);
    if (!c.label.isEmpty())
        o.insert(s("label"), c.label);
    if (c.speed != 1)
        o.insert(s("speed"), c.speed);
    if (c.reverse)
        o.insert(s("reverse"), true);
    if (!c.enabled)
        o.insert(s("enabled"), false);
    if (c.link)
        o.insert(s("link"), c.link);
    if (c.angle)
        o.insert(s("angle"), c.angle);
    if (!c.params.isEmpty())
        o.insert(s("params"), to_json(c.params));
    if (!c.effects.isEmpty())
        o.insert(s("effects"), to_json(c.effects));
    if (!c.settings.isEmpty())
        o.insert(s("settings"), to_json(c.settings));
    return o;
}

Clip clip_of(const QJsonObject &o)
{
    Clip c;
    c.id = o.value(s("id")).toInteger();
    c.media = o.value(s("media")).toString();
    c.name = o.value(s("name")).toString();
    c.label = o.value(s("label")).toString();
    c.start = std::max<qint64>(0, o.value(s("start")).toInteger());
    c.length = std::max<qint64>(1, o.value(s("length")).toInteger());
    c.in = o.value(s("in")).toDouble();
    c.speed = std::clamp(o.value(s("speed")).toDouble(1), 1e-6, 100.0); /* a frozen picture is that slow */
    c.reverse = o.value(s("reverse")).toBool();
    c.enabled = o.value(s("enabled")).toBool(true);
    c.link = o.value(s("link")).toInteger();
    c.angle = o.value(s("angle")).toInt();
    c.params = params_of(o.value(s("params")));
    c.effects = effects_of(o.value(s("effects")));
    c.settings = texts_of(o.value(s("settings")));
    return c;
}

} // namespace

QJsonObject Project::toJson(const QString &folder) const
{
    QJsonArray items;
    for (const MediaItem &m : media) {
        QJsonArray list;
        for (const Angle &a : m.angles)
            list.append(QJsonObject{{s("media"), a.media}, {s("name"), a.name}, {s("offset"), a.offset},
                                    {s("video"), a.video}, {s("audio"), a.audio}});
        QJsonObject o{{s("id"), m.id},           {s("name"), m.name},         {s("kind"), s(media_kind_id(m.kind))},
                      {s("bin"), m.bin},         {s("label"), m.label},       {s("path"), m.path},
                      {s("sequence"), m.sequence}, {s("width"), m.width},     {s("height"), m.height},
                      {s("fps"), m.fps},         {s("duration"), m.duration}, {s("video"), m.video},
                      {s("audio"), m.audio},     {s("info"), m.info},         {s("start"), m.start},
                      {s("in"), m.in},           {s("out"), m.out},           {s("settings"), to_json(m.settings)},
                      {s("angles"), list}};
        if (!folder.isEmpty() && !m.path.isEmpty()) {
            const QString beside = QDir(folder).relativeFilePath(m.path);
            if (!QDir::isAbsolutePath(beside))
                o.insert(s("beside"), beside);
        }
        items.append(o);
    }
    QJsonArray all;
    for (const Sequence &q : sequences) {
        QJsonArray rows;
        for (const Track &t : q.tracks) {
            QJsonArray list, joins;
            for (const Clip &c : t.clips)
                list.append(to_json(c));
            for (const Transition &x : t.transitions) {
                QJsonObject values;
                for (auto it = x.values.begin(); it != x.values.end(); ++it)
                    values.insert(it.key(), it.value());
                joins.append(QJsonObject{{s("id"), x.id}, {s("kind"), x.kind}, {s("left"), x.left}, {s("right"), x.right},
                                         {s("at"), x.at}, {s("before"), x.before}, {s("after"), x.after},
                                         {s("alone"), x.alone}, {s("curve"), x.curve}, {s("values"), values}});
            }
            rows.append(QJsonObject{{s("id"), t.id},         {s("name"), t.name},     {s("video"), t.video},
                                    {s("locked"), t.locked}, {s("hidden"), t.hidden}, {s("mute"), t.mute},
                                    {s("solo"), t.solo},     {s("sync"), t.sync},     {s("target"), t.target},
                                    {s("volume"), t.volume}, {s("pan"), t.pan},       {s("height"), t.height},
                                    {s("clips"), list},      {s("transitions"), joins}, {s("effects"), to_json(t.effects)}});
        }
        QJsonArray marks;
        for (const Marker &m : q.markers)
            marks.append(QJsonObject{{s("id"), m.id}, {s("frame"), m.frame}, {s("length"), m.length},
                                     {s("name"), m.name}, {s("comment"), m.comment}, {s("color"), m.color}});
        QJsonArray words;
        for (const Caption &c : q.captions)
            words.append(QJsonObject{{s("id"), c.id}, {s("start"), c.start}, {s("length"), c.length}, {s("text"), c.text}});
        QJsonObject one{{s("id"), q.id},           {s("name"), q.name},       {s("width"), q.width},
                               {s("height"), q.height},   {s("rateNum"), q.rate.num}, {s("rateDen"), q.rate.den},
                               {s("tracks"), rows},       {s("markers"), marks},     {s("in"), q.in},
                               {s("out"), q.out},         {s("volume"), q.volume},   {s("effects"), to_json(q.effects)}};
        if (!words.isEmpty() || !q.captionLook.isEmpty() || !q.captionsShown) {
            one.insert(s("captions"), words);
            one.insert(s("captionLook"), to_json(q.captionLook));
            one.insert(s("captionsShown"), q.captionsShown);
        }
        all.append(one);
    }
    return QJsonObject{{s("application"), s("flux-vision")},
                       {s("format"), kFormat},
                       {s("name"), name},
                       {s("bins"), QJsonArray::fromStringList(bins)},
                       {s("media"), items},
                       {s("sequences"), all},
                       {s("current"), current},
                       {s("nextId"), nextId}};
}

bool Project::fromJson(const QJsonObject &json, Project &project, QString *error, const QString &folder)
{
    if (json.value(s("application")).toString() != s("flux-vision")) {
        if (error)
            *error = s("This is not a Flux Vision project.");
        return false;
    }
    if (json.value(s("format")).toInt() > kFormat) {
        if (error)
            *error = s("This project was made with a newer Flux Vision.");
        return false;
    }
    Project p;
    p.name = json.value(s("name")).toString();
    p.current = json.value(s("current")).toString();
    p.nextId = std::max<qint64>(1, json.value(s("nextId")).toInteger(1));
    for (const QJsonValue &v : json.value(s("bins")).toArray())
        p.bins << v.toString();
    for (const QJsonValue &v : json.value(s("media")).toArray()) {
        const QJsonObject o = v.toObject();
        MediaItem m;
        m.id = o.value(s("id")).toString();
        m.name = o.value(s("name")).toString();
        m.kind = media_kind_from_id(o.value(s("kind")).toString());
        m.bin = o.value(s("bin")).toString();
        m.label = o.value(s("label")).toString();
        m.path = o.value(s("path")).toString();
        if (const QString beside = o.value(s("beside")).toString();
            !folder.isEmpty() && !beside.isEmpty() && !QFileInfo::exists(m.path)) {
            const QString moved = QDir::cleanPath(QDir(folder).absoluteFilePath(beside));
            if (QFileInfo::exists(moved))
                m.path = moved;
        }
        m.sequence = o.value(s("sequence")).toString();
        m.width = o.value(s("width")).toInt();
        m.height = o.value(s("height")).toInt();
        m.fps = o.value(s("fps")).toDouble();
        m.duration = o.value(s("duration")).toDouble();
        m.video = o.value(s("video")).toBool();
        m.audio = o.value(s("audio")).toBool();
        m.info = o.value(s("info")).toString();
        m.start = o.value(s("start")).toDouble(-1);
        m.in = o.value(s("in")).toDouble(-1);
        m.out = o.value(s("out")).toDouble(-1);
        m.settings = texts_of(o.value(s("settings")));
        for (const QJsonValue &a : o.value(s("angles")).toArray()) {
            const QJsonObject x = a.toObject();
            m.angles.append(Angle{x.value(s("media")).toString(), x.value(s("name")).toString(),
                                  x.value(s("offset")).toDouble(), x.value(s("video")).toInteger(),
                                  x.value(s("audio")).toInteger()});
        }
        p.media.append(m);
    }
    for (const QJsonValue &v : json.value(s("sequences")).toArray()) {
        const QJsonObject o = v.toObject();
        Sequence q;
        q.id = o.value(s("id")).toString();
        q.name = o.value(s("name")).toString();
        q.width = std::clamp(o.value(s("width")).toInt(1920), 16, 16384);
        q.height = std::clamp(o.value(s("height")).toInt(1080), 16, 16384);
        q.rate = {std::max(1, o.value(s("rateNum")).toInt(25)), std::max(1, o.value(s("rateDen")).toInt(1))};
        q.in = o.value(s("in")).toInteger(-1);
        q.out = o.value(s("out")).toInteger(-1);
        q.volume = o.value(s("volume")).toDouble();
        q.effects = effects_of(o.value(s("effects")));
        q.captionLook = texts_of(o.value(s("captionLook")));
        q.captionsShown = o.value(s("captionsShown")).toBool(true);
        for (const QJsonValue &c : o.value(s("captions")).toArray()) {
            const QJsonObject x = c.toObject();
            q.captions.append(Caption{x.value(s("id")).toInteger(), std::max<qint64>(0, x.value(s("start")).toInteger()),
                                      std::max<qint64>(1, x.value(s("length")).toInteger()), x.value(s("text")).toString()});
        }
        for (const QJsonValue &r : o.value(s("tracks")).toArray()) {
            const QJsonObject x = r.toObject();
            Track t;
            t.id = x.value(s("id")).toInteger();
            t.name = x.value(s("name")).toString();
            t.video = x.value(s("video")).toBool(true);
            t.locked = x.value(s("locked")).toBool();
            t.hidden = x.value(s("hidden")).toBool();
            t.mute = x.value(s("mute")).toBool();
            t.solo = x.value(s("solo")).toBool();
            t.sync = x.value(s("sync")).toBool(true);
            t.target = x.value(s("target")).toBool(true);
            t.volume = x.value(s("volume")).toDouble();
            t.pan = x.value(s("pan")).toDouble();
            t.height = x.value(s("height")).toInt();
            t.effects = effects_of(x.value(s("effects")));
            for (const QJsonValue &c : x.value(s("clips")).toArray())
                t.clips.append(clip_of(c.toObject()));
            std::stable_sort(t.clips.begin(), t.clips.end(),
                             [](const Clip &a, const Clip &b) { return a.start < b.start; });
            for (const QJsonValue &j : x.value(s("transitions")).toArray()) {
                const QJsonObject y = j.toObject();
                Transition k;
                k.id = y.value(s("id")).toInteger();
                k.kind = y.value(s("kind")).toString();
                k.left = y.value(s("left")).toInteger();
                k.right = y.value(s("right")).toInteger();
                k.at = y.value(s("at")).toInteger();
                k.before = std::max<qint64>(0, y.value(s("before")).toInteger());
                k.after = std::max<qint64>(0, y.value(s("after")).toInteger());
                k.alone = y.value(s("alone")).toBool();
                k.curve = std::clamp(y.value(s("curve")).toDouble(), -100.0, 100.0);
                const QJsonObject values = y.value(s("values")).toObject();
                for (auto it = values.begin(); it != values.end(); ++it)
                    k.values.insert(it.key(), it.value().toDouble());
                t.transitions.append(k);
            }
            q.tracks.append(t);
        }
        for (const QJsonValue &m : o.value(s("markers")).toArray()) {
            const QJsonObject x = m.toObject();
            q.markers.append(Marker{x.value(s("id")).toInteger(), x.value(s("frame")).toInteger(),
                                    x.value(s("length")).toInteger(), x.value(s("name")).toString(),
                                    x.value(s("comment")).toString(), x.value(s("color")).toString()});
        }
        p.sequences.append(q);
    }
    for (Sequence &q : p.sequences)
        for (Caption &c : q.captions)
            p.nextId = std::max(p.nextId, c.id + 1);
    /* Ids that a hand-edited file has twice would find the wrong clip. */
    QSet<qint64> used;
    const auto unique = [&](qint64 &id) {
        p.nextId = std::max(p.nextId, id + 1);
        if (id <= 0 || used.contains(id))
            id = p.newId();
        used.insert(id);
    };
    for (Sequence &q : p.sequences)
        for (Track &t : q.tracks) {
            unique(t.id);
            for (Clip &c : t.clips)
                unique(c.id);
        }
    if (!p.sequence(p.current))
        p.current = p.sequences.isEmpty() ? QString() : p.sequences.first().id;
    project = std::move(p);
    return true;
}

bool save_project(const QString &path, const Project &project, QString *error)
{
    QSaveFile file(path);
    const QByteArray json = QJsonDocument(project.toJson(QFileInfo(path).absolutePath())).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool load_project(const QString &path, Project &project, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QJsonParseError wrong;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &wrong);
    if (wrong.error != QJsonParseError::NoError) {
        if (error)
            *error = wrong.errorString();
        return false;
    }
    return Project::fromJson(document.object(), project, error, QFileInfo(path).absolutePath());
}

QString new_uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

} // namespace flux::vision
