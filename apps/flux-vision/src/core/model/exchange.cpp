#include "exchange.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>

namespace flux::vision {

QList<Caption> read_captions(const QString &given, const Rate &rate)
{
    static const QRegularExpression times(QStringLiteral(
        "(?:(\\d+):)?(\\d{1,2}):(\\d{1,2})[,.](\\d{1,3})\\s*-->\\s*(?:(\\d+):)?(\\d{1,2}):(\\d{1,2})[,.](\\d{1,3})"));
    static const QRegularExpression tags(QStringLiteral("<[^>]*>|\\{\\\\[^}]*\\}"));
    QString text = given;
    text.remove(QChar(0xfeff)).replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = text.split(QLatin1Char('\n'));
    QList<Caption> list;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto m = times.match(lines[i]);
        if (!m.hasMatch())
            continue;
        const auto at = [&](int from) {
            return m.captured(from).toDouble() * 3600 + m.captured(from + 1).toDouble() * 60 + m.captured(from + 2).toDouble() +
                   m.captured(from + 3).leftJustified(3, QLatin1Char('0')).toDouble() / 1000;
        };
        Caption caption;
        caption.start = rate.frames(at(1));
        caption.length = std::max<qint64>(1, rate.frames(at(5)) - caption.start);
        QStringList words;
        while (++i < lines.size() && !lines[i].trimmed().isEmpty())
            words << lines[i].trimmed();
        caption.text = words.join(QLatin1Char('\n')).remove(tags).trimmed();
        if (!caption.text.isEmpty())
            list.append(caption);
    }
    std::stable_sort(list.begin(), list.end(), [](const Caption &a, const Caption &b) { return a.start < b.start; });
    for (qsizetype i = 1; i < list.size(); ++i)
        if (list[i - 1].end() > list[i].start)
            list[i - 1].length = std::max<qint64>(1, list[i].start - list[i - 1].start);
    return list;
}

namespace {

QString stamp(double seconds, QChar point)
{
    const qint64 ms = std::llround(seconds * 1000);
    return QStringLiteral("%1:%2:%3%4%5")
        .arg(ms / 3600000, 2, 10, QLatin1Char('0'))
        .arg(ms / 60000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 1000 % 60, 2, 10, QLatin1Char('0'))
        .arg(point)
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

} // namespace

QString write_srt(const Sequence &s)
{
    QString out;
    int number = 0;
    for (const Caption &c : s.captions)
        out += QStringLiteral("%1\n%2 --> %3\n%4\n\n")
                   .arg(QString::number(++number), stamp(s.rate.seconds(c.start), QLatin1Char(',')),
                        stamp(s.rate.seconds(c.end()), QLatin1Char(',')), c.text);
    return out;
}

QString write_vtt(const Sequence &s)
{
    QString out = QStringLiteral("WEBVTT\n\n");
    for (const Caption &c : s.captions)
        out += QStringLiteral("%1 --> %2\n%3\n\n")
                   .arg(stamp(s.rate.seconds(c.start), QLatin1Char('.')), stamp(s.rate.seconds(c.end()), QLatin1Char('.')), c.text);
    return out;
}

QString write_edl(const Project &project, const Sequence &s, qint64 id)
{
    QString out = QStringLiteral("TITLE: %1\nFCM: %2\n\n").arg(s.name.toUpper().left(70),
                                                               s.rate.den == 1001 ? QStringLiteral("DROP FRAME") : QStringLiteral("NON-DROP FRAME"));
    const Track *track = s.track(id);
    if (!track)
        return out;
    int number = 0;
    for (const Clip &clip : track->clips) {
        const MediaItem *item = project.item(clip.media);
        const double start = item && item->start > 0 ? item->start : 0;
        const qint64 in = s.rate.frames(start + (clip.reverse ? clip.in - s.rate.seconds(clip.length) * clip.speed : clip.in));
        const qint64 length = std::max<qint64>(1, std::llround(double(clip.length) * clip.speed));
        out += QStringLiteral("%1  AX       V     C        %2 %3 %4 %5\n")
                   .arg(++number, 3, 10, QLatin1Char('0'))
                   .arg(timecode(in, s.rate), timecode(in + length, s.rate), timecode(clip.start, s.rate), timecode(clip.end(), s.rate));
        if (std::abs(clip.speed - 1) > 1e-4 || clip.reverse)
            out += QStringLiteral("M2   AX       %1                %2\n")
                       .arg((clip.reverse ? -1 : 1) * clip.speed * s.rate.fps(), 0, 'f', 1).arg(timecode(in, s.rate));
        out += QStringLiteral("* FROM CLIP NAME: %1\n\n").arg(!clip.name.isEmpty() ? clip.name : item ? item->name : QString());
    }
    return out;
}

QByteArray write_xml(const Project &project, const Sequence &s, int *skipped)
{
    QByteArray out;
    QXmlStreamWriter x(&out);
    x.setAutoFormatting(true);
    x.setAutoFormattingIndent(1);
    x.writeStartDocument();
    x.writeDTD(QStringLiteral("<!DOCTYPE xmeml>"));
    const auto text = [&](const char *name, const QString &value) { x.writeTextElement(QLatin1String(name), value); };
    const auto number = [&](const char *name, qint64 value) { text(name, QString::number(value)); };
    const auto rate = [&](const Rate &r) {
        x.writeStartElement(QStringLiteral("rate"));
        number("timebase", std::lround(r.fps()));
        text("ntsc", r.den == 1001 ? QStringLiteral("TRUE") : QStringLiteral("FALSE"));
        x.writeEndElement();
    };
    const auto size = [&](int w, int h) {
        x.writeStartElement(QStringLiteral("samplecharacteristics"));
        number("width", w);
        number("height", h);
        x.writeEndElement();
    };
    x.writeStartElement(QStringLiteral("xmeml"));
    x.writeAttribute(QStringLiteral("version"), QStringLiteral("4"));
    x.writeStartElement(QStringLiteral("sequence"));
    x.writeAttribute(QStringLiteral("id"), QStringLiteral("sequence-1"));
    text("name", s.name);
    number("duration", s.length());
    rate(s.rate);
    x.writeStartElement(QStringLiteral("timecode"));
    rate(s.rate);
    text("string", timecode(0, s.rate));
    number("frame", 0);
    text("displayformat", s.rate.den == 1001 ? QStringLiteral("DF") : QStringLiteral("NDF"));
    x.writeEndElement();

    /* Which clips are written, and the place of each: links name them. */
    struct Where {
        qint64 clip, link;
        bool video;
        int track, index;
    };
    QList<Where> all;
    int left = 0;
    for (const bool video : {true, false}) {
        int row = 0;
        for (const int i : s.rows(video)) {
            ++row;
            int index = 0;
            for (const Clip &clip : s.tracks[i].clips) {
                const MediaItem *item = project.item(clip.media);
                if (!item || (item->kind != MediaKind::File && item->kind != MediaKind::Image)) {
                    ++left;
                    continue;
                }
                all.append({clip.id, clip.link, video, row, ++index});
            }
        }
    }
    if (skipped)
        *skipped = left;
    QStringList files;
    x.writeStartElement(QStringLiteral("media"));
    for (const bool video : {true, false}) {
        x.writeStartElement(video ? QStringLiteral("video") : QStringLiteral("audio"));
        if (video) {
            x.writeStartElement(QStringLiteral("format"));
            size(s.width, s.height);
            x.writeEndElement();
        }
        for (const int i : s.rows(video)) {
            const Track &track = s.tracks[i];
            x.writeStartElement(QStringLiteral("track"));
            text("enabled", track.hidden || track.mute ? QStringLiteral("FALSE") : QStringLiteral("TRUE"));
            text("locked", track.locked ? QStringLiteral("TRUE") : QStringLiteral("FALSE"));
            const auto join = [&](const Transition &t) {
                x.writeStartElement(QStringLiteral("transitionitem"));
                number("start", t.start());
                number("end", t.end());
                text("alignment", !t.before ? QStringLiteral("start-black") : !t.after ? QStringLiteral("end-black") : QStringLiteral("center"));
                rate(s.rate);
                x.writeStartElement(QStringLiteral("effect"));
                text("name", video ? QStringLiteral("Cross Dissolve") : QStringLiteral("Cross Fade (+3dB)"));
                text("effectid", video ? QStringLiteral("Cross Dissolve") : QStringLiteral("KGAudioTransCrossFade3dB"));
                text("effecttype", QStringLiteral("transition"));
                text("mediatype", video ? QStringLiteral("video") : QStringLiteral("audio"));
                x.writeEndElement();
                x.writeEndElement();
            };
            for (const Clip &clip : track.clips) {
                const auto mine = std::find_if(all.begin(), all.end(), [&](const Where &w) { return w.clip == clip.id; });
                if (mine == all.end())
                    continue;
                const MediaItem &item = *project.item(clip.media);
                const Transition *in = nullptr, *over = nullptr;
                for (const Transition &t : track.transitions) {
                    if (t.right == clip.id)
                        in = &t;
                    if (t.left == clip.id)
                        over = &t;
                }
                if (in && !in->left)
                    join(*in);
                x.writeStartElement(QStringLiteral("clipitem"));
                x.writeAttribute(QStringLiteral("id"), QStringLiteral("clip-%1").arg(clip.id));
                text("name", clip.name.isEmpty() ? item.name : clip.name);
                text("enabled", clip.enabled ? QStringLiteral("TRUE") : QStringLiteral("FALSE"));
                number("duration", item.duration > 0 ? s.rate.frames(item.duration) : clip.length);
                rate(s.rate);
                /* A side under a transition is said by the transition. */
                number("start", in ? -1 : clip.start);
                number("end", over ? -1 : clip.end());
                const double first = clip.reverse ? clip.in - s.rate.seconds(clip.length) * clip.speed : clip.in;
                const qint64 from = s.rate.frames(std::max(0.0, first) / std::max(0.0001, clip.speed));
                number("in", std::max<qint64>(0, from - (in ? in->before : 0)));
                number("out", from + clip.length + (over ? over->after : 0));
                const QString file = QStringLiteral("file-%1").arg(item.id);
                x.writeStartElement(QStringLiteral("file"));
                x.writeAttribute(QStringLiteral("id"), file);
                if (!files.contains(file)) {
                    files << file;
                    text("name", QFileInfo(item.path).fileName());
                    /* file://localhost/C%3a/…, as Premiere writes it. */
                    QString path = QString::fromLatin1(QUrl::toPercentEncoding(QFileInfo(item.path).absoluteFilePath(), "/"));
                    text("pathurl", QStringLiteral("file://localhost/") + path);
                    const Rate own = item.fps > 0 ? Rate::of(item.fps) : s.rate;
                    rate(own);
                    number("duration", item.duration > 0 ? own.frames(item.duration) : 1);
                    x.writeStartElement(QStringLiteral("media"));
                    if (item.video) {
                        x.writeStartElement(QStringLiteral("video"));
                        size(item.width, item.height);
                        x.writeEndElement();
                    }
                    if (item.audio) {
                        x.writeStartElement(QStringLiteral("audio"));
                        number("channelcount", 2);
                        x.writeEndElement();
                    }
                    x.writeEndElement();
                }
                x.writeEndElement();
                if (std::abs(clip.speed - 1) > 1e-4 || clip.reverse) {
                    x.writeStartElement(QStringLiteral("filter"));
                    x.writeStartElement(QStringLiteral("effect"));
                    text("name", QStringLiteral("Time Remap"));
                    text("effectid", QStringLiteral("timeremap"));
                    text("effectcategory", QStringLiteral("motion"));
                    text("effecttype", QStringLiteral("motion"));
                    text("mediatype", video ? QStringLiteral("video") : QStringLiteral("audio"));
                    const auto parameter = [&](const char *id, const QString &value) {
                        x.writeStartElement(QStringLiteral("parameter"));
                        text("parameterid", QLatin1String(id));
                        text("name", QLatin1String(id));
                        text("value", value);
                        x.writeEndElement();
                    };
                    parameter("speed", QString::number(clip.speed * 100));
                    parameter("reverse", clip.reverse ? QStringLiteral("TRUE") : QStringLiteral("FALSE"));
                    x.writeEndElement();
                    x.writeEndElement();
                }
                if (!video) {
                    x.writeStartElement(QStringLiteral("sourcetrack"));
                    text("mediatype", QStringLiteral("audio"));
                    number("trackindex", 1);
                    x.writeEndElement();
                }
                if (clip.link)
                    for (const Where &other : std::as_const(all))
                        if (other.link == clip.link) {
                            x.writeStartElement(QStringLiteral("link"));
                            text("linkclipref", QStringLiteral("clip-%1").arg(other.clip));
                            text("mediatype", other.video ? QStringLiteral("video") : QStringLiteral("audio"));
                            number("trackindex", other.track);
                            number("clipindex", other.index);
                            x.writeEndElement();
                        }
                x.writeEndElement();
                if (over)
                    join(*over);
            }
            x.writeEndElement();
        }
        x.writeEndElement();
    }
    x.writeEndElement();
    for (const Marker &marker : s.markers) {
        x.writeStartElement(QStringLiteral("marker"));
        text("name", marker.name);
        text("comment", marker.comment);
        number("in", marker.frame);
        number("out", marker.length > 0 ? marker.frame + marker.length : -1);
        x.writeEndElement();
    }
    x.writeEndElement();
    x.writeEndElement();
    x.writeEndDocument();
    return out;
}

} // namespace flux::vision
