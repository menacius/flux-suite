/* Words: text clips and captions. */

#include "editor.h"

#include "core/model/exchange.h"
#include "core/render/text-picture.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>

namespace flux::vision {

QStringList Editor::fonts() const
{
    static const QStringList all = [] {
        QStringList list = QFontDatabase::families();
        list.removeIf([](const QString &name) { return name.startsWith(QLatin1Char('@')); });
        return list;
    }();
    return all;
}

/* A text clip at the playhead, over what is there. One item of the project
 * serves them all: what they say is the clips' own. */
void Editor::addText(const QString &words)
{
    edit::Ids made;
    change(tr("Text"), [&](Project &project, Sequence &s) {
        QString media;
        for (const MediaItem &item : std::as_const(project.media))
            if (item.kind == MediaKind::Text)
                media = item.id;
        if (media.isEmpty()) {
            MediaItem item;
            item.kind = MediaKind::Text;
            item.name = tr("Text");
            item.video = true;
            item.settings[QStringLiteral("text")] = tr("Text");
            addItem(project, item);
            media = item.id;
        }
        const qint64 at = m_position, end = at + std::max<qint64>(1, s.rate.frames(5));
        qint64 track = 0;
        for (const int row : s.rows(true)) {
            const Track &there = std::as_const(s.tracks)[row];
            const bool busy = there.locked || std::any_of(there.clips.begin(), there.clips.end(),
                                                          [&](const Clip &c) { return c.start < end && c.end() > at; });
            track = busy ? 0 : track ? track : there.id;
        }
        if (!track)
            track = edit::add_track(project, s, true);
        Clip clip;
        clip.id = project.newId();
        clip.media = media;
        clip.start = at;
        clip.length = end - at;
        clip.settings[QStringLiteral("text")] = words.isEmpty() ? tr("Text") : words;
        made = edit::place(project, s, {{track, clip}}, false);
    });
    if (!made.isEmpty())
        select(made);
}

/* ---- what the graphics say ---- */

/* The texts of a clip: [{ id: of its settings, name, text }]. */
static QVariantList fields_of(const MediaItem &item, const Clip &clip)
{
    QVariantList list;
    const auto add = [&](const QString &key, const QString &name, const QString &usual) {
        list.append(QVariantMap{{QStringLiteral("id"), key}, {QStringLiteral("name"), name},
                                {QStringLiteral("text"), clip.settings.value(key, usual)}});
    };
    if (item.kind == MediaKind::Text)
        add(QStringLiteral("text"), item.name, {});
    else if (item.kind == MediaKind::Title)
        for (const QJsonValue &v : QJsonDocument::fromJson(item.settings.value(QStringLiteral("fields")).toUtf8()).array())
            if (v[QLatin1String("kind")].toString() != QLatin1String("image"))
                add(QStringLiteral("text.") + v[QLatin1String("id")].toString(), v[QLatin1String("name")].toString(),
                    v[QLatin1String("value")].toString());
    return list;
}

QVariantList Editor::texts() const
{
    const Sequence *s = active();
    if (!s)
        return {};
    struct Found {
        const Track *track;
        const Clip *clip;
    };
    QList<Found> found;
    const QList<int> rows = s->rows(true);
    /* Those that come together: the one on top first, as they are seen. */
    for (qsizetype i = rows.size(); i-- > 0;)
        for (const Clip &clip : s->tracks[rows[i]].clips)
            found.append({&s->tracks[rows[i]], &clip});
    std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.clip->start < b.clip->start; });
    QVariantList list;
    for (const auto &[track, clip] : std::as_const(found)) {
        const MediaItem *item = m_project.item(clip->media);
        const QVariantList fields = item ? fields_of(*item, *clip) : QVariantList();
        if (fields.isEmpty())
            continue;
        list.append(QVariantMap{{QStringLiteral("id"), clip->id},
                                {QStringLiteral("media"), clip->media},
                                {QStringLiteral("kind"), QLatin1String(media_kind_id(item->kind))},
                                {QStringLiteral("name"), clip->name.isEmpty() && item->kind != MediaKind::Text ? item->name : clip->name},
                                {QStringLiteral("track"), track->name},
                                {QStringLiteral("locked"), track->locked},
                                {QStringLiteral("start"), clip->start},
                                {QStringLiteral("end"), clip->end()},
                                {QStringLiteral("from"), timecode(clip->start, s->rate)},
                                {QStringLiteral("to"), timecode(clip->end(), s->rate)},
                                {QStringLiteral("fields"), fields}});
    }
    return list;
}

void Editor::setText(qint64 clip, const QString &field, const QString &text)
{
    change(tr("Text of a graphic"), [&](Project &, Sequence &s) {
        Track *track = nullptr;
        if (Clip *c = s.clip(clip, &track); c && !track->locked)
            c->settings[field] = text;
    }, QStringLiteral("graphic text %1 %2").arg(clip).arg(field));
}

void Editor::replaceTexts(const QString &what, const QString &with)
{
    if (what.isEmpty())
        return;
    int count = 0;
    change(tr("Replace in the texts"), [&](Project &project, Sequence &s) {
        for (Track &track : s.tracks) {
            if (track.locked || !track.video)
                continue;
            for (Clip &clip : track.clips) {
                const MediaItem *item = std::as_const(project).item(clip.media);
                if (!item)
                    continue;
                for (const QVariant &v : fields_of(*item, clip)) {
                    const QVariantMap field = v.toMap();
                    QString text = field.value(QStringLiteral("text")).toString();
                    const qsizetype here = text.count(what, Qt::CaseInsensitive);
                    if (!here)
                        continue;
                    count += int(here);
                    clip.settings[field.value(QStringLiteral("id")).toString()] = text.replace(what, with, Qt::CaseInsensitive);
                }
            }
        }
    });
    inform(tr("%n text(s) replaced.", nullptr, count));
}

void Editor::showText(qint64 clip)
{
    const Clip *c = active() ? active()->clip(clip) : nullptr;
    if (!c)
        return;
    const qint64 start = c->start, end = c->end();
    if (!m_selection.contains(clip) || m_selection.size() > 1)
        select({clip});
    if (m_position < start || m_position >= end)
        seek(start + std::min((end - start) / 2, active()->rate.frames(2)));
}

/* ---- captions ---- */

QVariantList Editor::captions() const
{
    QVariantList list;
    if (const Sequence *s = active())
        for (const Caption &c : s->captions)
            list.append(QVariantMap{{QStringLiteral("id"), c.id},
                                    {QStringLiteral("start"), c.start},
                                    {QStringLiteral("end"), c.end()},
                                    {QStringLiteral("from"), timecode(c.start, s->rate)},
                                    {QStringLiteral("to"), timecode(c.end(), s->rate)},
                                    {QStringLiteral("speed"), double(c.text.size()) / std::max(0.01, s->rate.seconds(c.length))},
                                    {QStringLiteral("text"), c.text}});
    return list;
}

QVariantMap Editor::captionLook() const
{
    QVariantMap map;
    const Sequence *s = active();
    for (const char *name : {"font", "size", "bold", "italic", "color", "stroke", "stroke_color", "shadow", "box", "box_color",
                             "box_opacity", "place"}) {
        const QString key = QLatin1String(name);
        map.insert(key, s ? s->captionLook.value(key, text_default(key, true)) : text_default(key, true));
    }
    return map;
}

void Editor::setCaptionLook(const QString &name, const QString &value, bool live)
{
    change(tr("Captions' look"), [&](Project &, Sequence &s) { s.captionLook[name] = value; }, QStringLiteral("caption ") + name);
    if (!live)
        endMerge();
}

void Editor::showCaptions(bool on)
{
    change(tr("Show the captions"), [&](Project &, Sequence &s) { s.captionsShown = on; });
}

bool Editor::captionsShown() const { return active() && active()->captionsShown; }

void Editor::selectCaption(qint64 id)
{
    if (m_caption == id)
        return;
    m_caption = id;
    emit captionChanged();
}

/* One at the playhead, three seconds or as long as there is room. */
void Editor::addCaption()
{
    const Sequence *now = active();
    if (const Caption *there = now->captionAt(m_position)) {
        selectCaption(there->id);
        return;
    }
    qint64 id = 0;
    change(tr("Add a caption"), [&](Project &project, Sequence &s) {
        Caption caption;
        caption.id = id = project.newId();
        caption.start = m_position;
        caption.length = std::max<qint64>(1, s.rate.frames(3));
        for (const Caption &other : std::as_const(s.captions))
            if (other.start > caption.start)
                caption.length = std::min(caption.length, other.start - caption.start);
        caption.text = tr("Caption");
        s.captions.append(caption);
        std::sort(s.captions.begin(), s.captions.end(), [](const Caption &a, const Caption &b) { return a.start < b.start; });
    });
    selectCaption(id);
}

void Editor::setCaption(qint64 id, const QString &text)
{
    change(tr("Caption"), [&](Project &, Sequence &s) {
        for (Caption &caption : s.captions)
            if (caption.id == id)
                caption.text = text;
    }, QStringLiteral("caption text %1").arg(id));
}

/* edge: "start", "end", "move". Where the next one begins is the end. */
void Editor::timeCaption(Sequence &s, qint64 id, const QString &edge, qint64 to)
{
    for (qsizetype i = 0; i < s.captions.size(); ++i) {
        if (std::as_const(s.captions)[i].id != id)
            continue;
        Caption &c = s.captions[i];
        const qint64 least = i > 0 ? std::as_const(s.captions)[i - 1].end() : 0;
        const qint64 most = i + 1 < s.captions.size() ? std::as_const(s.captions)[i + 1].start : edit::kEndless;
        const qint64 end = c.end();
        if (edge == QLatin1String("start")) {
            c.start = std::clamp(to, least, end - 1);
            c.length = end - c.start;
        } else if (edge == QLatin1String("end")) {
            c.length = std::clamp(to, c.start + 1, most) - c.start;
        } else {
            c.start = std::clamp(to, least, std::max(least, most - c.length));
        }
        return;
    }
}

void Editor::moveCaption(qint64 id, const QString &edge, const QString &time)
{
    const qint64 to = parse_timecode(time, active()->rate, m_position);
    if (to >= 0)
        change(tr("Caption"), [&](Project &, Sequence &s) { timeCaption(s, id, edge, to); });
}

void Editor::removeCaption(qint64 id)
{
    change(id ? tr("Remove a caption") : tr("Remove all captions"), [&](Project &, Sequence &s) {
        s.captions.removeIf([&](const Caption &c) { return !id || c.id == id; });
    });
    if (!id || id == m_caption)
        selectCaption(0);
}

/* Cuts the one at the playhead in two, where its words are then. */
void Editor::splitCaption()
{
    const Caption *there = active()->captionAt(m_position);
    if (!there || there->start == m_position) {
        complain(tr("Put the playhead inside a caption."));
        return;
    }
    const Caption whole = *there;
    change(tr("Split the caption"), [&](Project &project, Sequence &s) {
        for (qsizetype i = 0; i < s.captions.size(); ++i) {
            if (std::as_const(s.captions)[i].id != whole.id)
                continue;
            qsizetype at = qsizetype(std::llround(double(m_position - whole.start) / double(whole.length) * double(whole.text.size())));
            /* Between two words, the nearest. */
            qsizetype best = -1;
            for (qsizetype k = 0; k < whole.text.size(); ++k)
                if (whole.text[k].isSpace() && (best < 0 || std::abs(k - at) < std::abs(best - at)))
                    best = k;
            at = best < 0 ? whole.text.size() : best;
            Caption second = whole;
            second.id = project.newId();
            second.start = m_position;
            second.length = whole.end() - m_position;
            second.text = whole.text.mid(at).trimmed();
            s.captions[i].length = m_position - whole.start;
            s.captions[i].text = whole.text.left(at).trimmed();
            s.captions.insert(i + 1, second);
            return;
        }
    });
}

void Editor::joinCaption(qint64 id)
{
    change(tr("Join with the next caption"), [&](Project &, Sequence &s) {
        for (qsizetype i = 0; i + 1 < s.captions.size(); ++i)
            if (std::as_const(s.captions)[i].id == id) {
                const Caption next = std::as_const(s.captions)[i + 1];
                s.captions[i].length = next.end() - std::as_const(s.captions)[i].start;
                s.captions[i].text += QLatin1Char(' ') + next.text;
                s.captions.removeAt(i + 1);
                return;
            }
    });
}

void Editor::importCaptions(const QUrl &url)
{
    QFile file(url.toLocalFile());
    if (!file.open(QIODevice::ReadOnly)) {
        complain(file.errorString());
        return;
    }
    const QByteArray bytes = file.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8(bytes);
    if (utf8.hasError()) { /* an old one, in Windows' own letters */
        QStringDecoder local(QStringDecoder::System);
        text = local(bytes);
    }
    const QList<Caption> read = read_captions(text, active()->rate);
    if (read.isEmpty()) {
        complain(tr("There are no subtitles in %1.").arg(QFileInfo(file).fileName()));
        return;
    }
    change(tr("Import subtitles"), [&](Project &project, Sequence &s) {
        s.captions = read;
        for (Caption &caption : s.captions)
            caption.id = project.newId();
        s.captionsShown = true;
    });
    inform(tr("%n caption(s) from %1.", nullptr, int(read.size())).arg(QFileInfo(file).fileName()));
}

bool Editor::writeText(const QUrl &url, const QByteArray &bytes)
{
    QFile file(url.toLocalFile());
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        complain(tr("It could not be saved: %1").arg(file.errorString()));
        return false;
    }
    inform(tr("Saved %1").arg(QDir::toNativeSeparators(file.fileName())));
    return true;
}

void Editor::exportCaptions(const QUrl &url)
{
    const Sequence &s = *active();
    const bool web = url.path().endsWith(QLatin1String(".vtt"), Qt::CaseInsensitive);
    writeText(url, (web ? write_vtt(s) : write_srt(s)).toUtf8());
}

} // namespace flux::vision
