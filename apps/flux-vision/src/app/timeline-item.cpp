#include "timeline-item.h"

#include "core/media/probe.h"
#include "app-settings.h"
#include "theme-manager.h"

#include <QCursor>
#include <QGuiApplication>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QStyleHints>

#include <algorithm>
#include <array>
#include <cmath>

namespace flux::vision {

namespace {

constexpr int kCurve = 32; /* pieces of a drawn curve */
constexpr double kEdge = 7, kVideoRow = 56, kAudioRow = 60, kSplit = 8, kTitle = 16;
constexpr int kRuler = 28, kCaptions = 24;
constexpr double kLoud = 15, kQuiet = -40; /* the volume line's range, dB */

QColor token(const char *name) { return QColor(ThemeManager::instance()->tokens().value(QLatin1String(name)).toString()); }

struct Label {
    const char *id, *name, *color;
};
const Label kLabels[] = {
    {"blue", QT_TRANSLATE_NOOP("Labels", "Blue"), "#3f6fb5"},     {"teal", QT_TRANSLATE_NOOP("Labels", "Teal"), "#2f8f8b"},
    {"green", QT_TRANSLATE_NOOP("Labels", "Green"), "#3f8a55"},   {"yellow", QT_TRANSLATE_NOOP("Labels", "Yellow"), "#a88a2c"},
    {"orange", QT_TRANSLATE_NOOP("Labels", "Orange"), "#b36a2e"}, {"red", QT_TRANSLATE_NOOP("Labels", "Red"), "#ad4640"},
    {"pink", QT_TRANSLATE_NOOP("Labels", "Pink"), "#a84f85"},     {"violet", QT_TRANSLATE_NOOP("Labels", "Violet"), "#7357b8"},
    {"gray", QT_TRANSLATE_NOOP("Labels", "Grey"), "#66666f"},
};

QString label_for(const QString &kind)
{
    static const QHash<QString, QString> of{
        {QStringLiteral("title"), QStringLiteral("violet")},   {QStringLiteral("virtual_set"), QStringLiteral("pink")},
        {QStringLiteral("sequence"), QStringLiteral("teal")},  {QStringLiteral("multicam"), QStringLiteral("orange")},
        {QStringLiteral("image"), QStringLiteral("yellow")},   {QStringLiteral("adjustment"), QStringLiteral("gray")},
        {QStringLiteral("color"), QStringLiteral("gray")},     {QStringLiteral("bars"), QStringLiteral("gray")},
        {QStringLiteral("audio"), QStringLiteral("green")}};
    return of.value(kind, QStringLiteral("blue"));
}

} // namespace

QVariantList TimelineItem::labels()
{
    QVariantList list;
    for (const Label &label : kLabels)
        list.append(QVariantMap{{QStringLiteral("id"), QLatin1String(label.id)},
                                {QStringLiteral("name"), QCoreApplication::translate("Labels", label.name)},
                                {QStringLiteral("color"), QLatin1String(label.color)}});
    return list;
}

QColor TimelineItem::labelColor(const QString &label, const QString &kind)
{
    const QString id = label.isEmpty() ? label_for(kind) : label;
    for (const Label &l : kLabels)
        if (id == QLatin1String(l.id))
            return QColor(QLatin1String(l.color));
    return QColor(QStringLiteral("#3f6fb5"));
}

TimelineItem::TimelineItem(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptHoverEvents(true);
    setFlag(ItemAcceptsDrops);
    setFlag(ItemIsFocusScope);
    setOpaquePainting(true);
    setAntialiasing(true);
    Editor *editor = Editor::instance();
    const auto repaint = [this] { QQuickPaintedItem::update(); };
    const auto look = [this] {
        const QString film = AppSettings::instance()->value(QStringLiteral("timelineFilm")).toString();
        const QVariant waves = AppSettings::instance()->value(QStringLiteral("timelineWaves"));
        const bool shown = !waves.isValid() || waves.toBool();
        if (film == m_film && shown == m_waves)
            return;
        m_film = film;
        m_waves = shown;
        QQuickPaintedItem::update();
    };
    look();
    connect(AppSettings::instance(), &AppSettings::changed, this, look);
    connect(editor, &Editor::sequenceChanged, this, [this] {
        layout();
        emit viewChanged();
        QQuickPaintedItem::update();
    });
    connect(editor, &Editor::mediaChanged, this, repaint);
    connect(editor, &Editor::selectionChanged, this, repaint);
    connect(editor, &Editor::captionChanged, this, repaint);
    connect(editor, &Editor::drawn, this, repaint);
    connect(editor, &Editor::toolChanged, this, repaint);
    /* The same place of the view is another frame, or cut another way. */
    for (const auto changed : {&Editor::toolChanged, &Editor::sequenceChanged})
        connect(editor, changed, this, &TimelineItem::showRazor);
    connect(this, &TimelineItem::viewChanged, this, &TimelineItem::showRazor);
    connect(this, &QQuickItem::windowChanged, this, [this, before = QPointer<QQuickWindow>()](QQuickWindow *now) mutable {
        if (before)
            before->removeEventFilter(this);
        if (now)
            now->installEventFilter(this); /* Shift, wherever the focus is */
        before = now;
    });
    connect(ThemeManager::instance(), &ThemeManager::changed, this, repaint);
    connect(editor, &Editor::positionChanged, this, [this, editor] {
        /* While it plays, the next page when the playhead leaves this one. */
        if (editor->playing() && m_doing == Doing::Nothing) {
            const double x = xOf(double(editor->position()));
            if (x > width() - 4 || x < 0)
                setOrigin(double(editor->position()) - (editor->speed() < 0 ? width() / m_zoom * 0.95 : 0));
        }
        emit playheadChanged();
    });
    connect(editor, &Editor::fileChanged, this, [this, path = QString(), first = true]() mutable {
        /* Another project: from its start, all of it in view. */
        const QString now = Editor::instance()->projectPath();
        if (!first && now == path)
            return;
        first = false;
        path = now;
        QMetaObject::invokeMethod(this, &TimelineItem::fit, Qt::QueuedConnection);
    });
    m_scroller.setInterval(30);
    connect(&m_scroller, &QTimer::timeout, this, [this] {
        /* A drag held at an end of the view goes on. */
        const double out = m_last.x() > width() - 12 ? m_last.x() - width() + 12 : m_last.x() < 12 ? m_last.x() - 12 : 0;
        if (out == 0)
            return;
        const double before = m_origin;
        setOrigin(m_origin + std::clamp(out, -40.0, 40.0) / m_zoom);
        if (m_origin != before)
            update(m_last, QGuiApplication::queryKeyboardModifiers());
    });
    layout();
}

/* ---- where things are ---- */

int TimelineItem::rulerHeight() const
{
    const Sequence *s = Editor::instance()->active();
    return kRuler + (s && !s->captions.isEmpty() ? kCaptions : 0);
}

void TimelineItem::layout()
{
    const Sequence *s = Editor::instance()->active();
    QList<Row> rows;
    double y = 0;
    if (s) {
        const QList<int> video = s->rows(true), audio = s->rows(false);
        for (qsizetype i = video.size(); i-- > 0;) {
            const Track &track = s->tracks[video[i]];
            const double h = track.height > 0 ? track.height : kVideoRow;
            rows.append({track.id, video[i], true, y, h});
            y += h + 1;
        }
        m_split = y;
        y += kSplit;
        for (const int i : audio) {
            const Track &track = s->tracks[i];
            const double h = track.height > 0 ? track.height : kAudioRow;
            rows.append({track.id, i, false, y, h});
            y += h + 1;
        }
    }
    const bool same = std::equal(rows.begin(), rows.end(), m_rows.begin(), m_rows.end(), [](const Row &a, const Row &b) {
        return a.id == b.id && a.y == b.y && a.height == b.height && a.track == b.track;
    });
    m_rows = rows;
    if (!same || m_height != y) {
        m_height = y;
        emit rowsChanged();
        setTop(m_top);
    }
}

QVariantList TimelineItem::rows() const
{
    QVariantList list;
    for (const Row &row : m_rows)
        list.append(QVariantMap{{QStringLiteral("id"), row.id}, {QStringLiteral("y"), row.y},
                                {QStringLiteral("height"), row.height}, {QStringLiteral("video"), row.video}});
    return list;
}

double TimelineItem::span() const
{
    const Sequence *s = Editor::instance()->active();
    const double shown = width() / m_zoom;
    return std::max(s ? double(s->length()) + shown * 0.6 : 0.0, m_origin + shown);
}

double TimelineItem::playheadX() const { return xOf(double(Editor::instance()->position())); }

void TimelineItem::moved()
{
    emit viewChanged();
    emit playheadChanged();
    QQuickPaintedItem::update();
}

void TimelineItem::setZoom(double zoom)
{
    zoom = std::clamp(zoom, 0.0005, 60.0);
    if (zoom == m_zoom)
        return;
    m_zoom = zoom;
    moved();
}

void TimelineItem::setOrigin(double origin)
{
    origin = std::max(0.0, origin);
    if (origin == m_origin)
        return;
    m_origin = origin;
    moved();
}

void TimelineItem::setTop(double top)
{
    top = std::clamp(top, 0.0, std::max(0.0, m_height - (height() - rulerHeight())));
    if (top == m_top)
        return;
    m_top = top;
    moved();
}

void TimelineItem::zoomBy(double factor, double x)
{
    /* About the playhead when it can be seen. */
    if (x < 0) {
        x = playheadX();
        if (x < 0 || x > width())
            x = width() / 2;
    }
    const double at = frameAt(x);
    m_zoom = std::clamp(m_zoom * factor, 0.0005, 60.0);
    m_origin = std::max(0.0, at - x / m_zoom);
    moved();
}

void TimelineItem::fit()
{
    const Sequence *s = Editor::instance()->active();
    const double length = s && s->length() > 0 ? double(s->length()) : 25.0 * 60;
    m_origin = 0;
    m_zoom = std::clamp((width() - 40) / length, 0.0005, 60.0);
    moved();
}

void TimelineItem::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickPaintedItem::geometryChange(now, before);
    setTop(m_top);
    emit viewChanged();
}

double TimelineItem::volumeY(const Clip &clip, double time, const Row &row) const
{
    const double db = std::clamp(clip.param(QStringLiteral("volume"), time), kQuiet, kLoud);
    return kTitle + (row.height - kTitle - 2) * (kLoud - db) / (kLoud - kQuiet);
}

std::optional<QPointF> TimelineItem::fadeAt(const Track &track, const Row &row, const Clip &clip, edit::Edge edge) const
{
    const double a = xOf(double(clip.start)), b = xOf(double(clip.end()));
    if (track.locked || b - a < 48 || row.height < kTitle + 16 || Editor::instance()->tool() != QLatin1String("select"))
        return {};
    bool shared = false;
    const Transition *fade = edit::fade_of(track, clip.id, edge, &shared);
    if (shared)
        return {};
    /* Beside the edge, which is for trimming. */
    const double length = fade ? double(fade->before + fade->after) * m_zoom : 0, in = kEdge + 6;
    const double x = edge == edit::Edge::Start ? std::clamp(a + length, a + in, b - in) : std::clamp(b - length, a + in, b - in);
    return QPointF(x, row.y + kTitle + 6);
}

TimelineItem::Hit TimelineItem::hitAt(QPointF at) const
{
    Hit hit;
    hit.frame = std::max<qint64>(0, qint64(std::floor(frameAt(at.x()))));
    const Sequence *s = Editor::instance()->active();
    if (!s)
        return hit;
    if (at.y() < kRuler) {
        hit.part = Part::Ruler;
        for (const Marker &marker : s->markers)
            if (std::abs(xOf(double(marker.frame)) - at.x()) < 6 && at.y() > kRuler - 14) {
                hit.part = Part::Marker;
                hit.id = marker.id;
            }
        return hit;
    }
    if (at.y() < rulerHeight()) {
        for (const Caption &caption : s->captions) {
            const double a = xOf(double(caption.start)), b = xOf(double(caption.end())), reach = std::min(kEdge, (b - a) / 3);
            if (at.x() < a || at.x() >= b)
                continue;
            hit.id = caption.id;
            hit.part = at.x() < a + reach ? Part::CaptionStart : at.x() > b - reach ? Part::CaptionEnd : Part::Caption;
        }
        return hit;
    }
    const double y = at.y() - rulerHeight() + m_top;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &row = m_rows[i];
        if (y < row.y || y >= row.y + row.height || row.track >= s->tracks.size())
            continue;
        hit.row = i;
        const Track &track = s->tracks[row.track];
        for (const Clip &clip : track.clips) {
            if (xOf(double(clip.end())) < at.x() || xOf(double(clip.start)) > at.x())
                continue;
            double nearest = 7;
            for (const edit::Edge edge : {edit::Edge::Start, edit::Edge::End})
                if (const auto button = fadeAt(track, row, clip, edge); button && std::abs(button->y() - y) < 7 && std::abs(button->x() - at.x()) < nearest) {
                    nearest = std::abs(button->x() - at.x());
                    hit.id = clip.id;
                    hit.part = edge == edit::Edge::Start ? Part::FadeIn : Part::FadeOut;
                }
            if (hit.part != Part::None)
                return hit;
        }
        for (const Transition &x : track.transitions) {
            const double a = xOf(double(x.start())), b = xOf(double(x.end()));
            if (!x.left || !x.right) {
                /* A fade: the dark part over its line. */
                const double along = (at.x() - a) / std::max(1.0, b - a), down = (y - row.y - kTitle) / std::max(1.0, row.height - kTitle);
                if (along < 0 || along > 1 || down < 0 || down > (x.left ? x.through(along) : 1 - x.through(along)))
                    continue;
                hit.id = x.id;
                hit.part = Part::Transition;
                return hit;
            }
            if (at.x() < a - 3 || at.x() > b + 3 || y - row.y < kTitle)
                continue;
            hit.id = x.id;
            hit.part = b - a > 20 && at.x() < a + 5 ? Part::TransitionStart : b - a > 20 && at.x() > b - 5 ? Part::TransitionEnd
                                                                                                          : Part::Transition;
            return hit;
        }
        /* An edge can be taken from a little outside the clip. */
        const Clip *best = nullptr;
        double nearest = kEdge;
        for (const Clip &clip : track.clips) {
            const double a = xOf(double(clip.start)), b = xOf(double(clip.end()));
            if (b < at.x() - kEdge || a > at.x() + kEdge)
                continue;
            const double reach = std::min(kEdge, (b - a) / 3);
            const bool inside = at.x() >= a && at.x() < b;
            const double da = std::abs(at.x() - a), db = std::abs(at.x() - b);
            if (da < std::min(nearest, inside ? reach : 3.0)) {
                nearest = da;
                hit.part = Part::Start;
                hit.id = clip.id;
                best = &clip;
            }
            if (db < std::min(nearest, inside ? reach : 3.0)) {
                nearest = db;
                hit.part = Part::End;
                hit.id = clip.id;
                best = &clip;
            }
            if (!best && inside) {
                hit.part = Part::Body;
                hit.id = clip.id;
                if (!row.video && row.height > 40 &&
                    std::abs(volumeY(clip, clip.mediaTime(frameAt(at.x()), s->rate), row) - (y - row.y)) < 4)
                    hit.part = Part::Volume;
            }
        }
        if (hit.part == Part::None) {
            hit.part = Part::Gap;
        }
        return hit;
    }
    return hit;
}

/* ---- drawing ---- */

void TimelineItem::paint(QPainter *painter)
{
    QPainter &p = *painter;
    const Sequence *s = Editor::instance()->active();
    const QColor gutter = token("gutter"), window = token("window"), border = token("border");
    p.fillRect(QRectF(0, 0, width(), height()), gutter);
    if (!s)
        return;
    QFont font(ThemeManager::instance()->tokens().value(QStringLiteral("fontFamily")).toString());
    font.setPixelSize(ThemeManager::instance()->tokens().value(QStringLiteral("smallFontSize")).toInt());
    p.setFont(font);

    p.save();
    p.setClipRect(QRectF(0, rulerHeight(), width(), height() - rulerHeight()));
    p.translate(0, rulerHeight() - m_top);
    const double end = xOf(double(s->length()));
    for (const Row &row : std::as_const(m_rows)) {
        if (row.y + row.height < m_top || row.y > m_top + height() || row.track >= s->tracks.size())
            continue;
        const Track &track = s->tracks[row.track];
        p.fillRect(QRectF(0, row.y, width(), row.height), window);
        for (const Clip &clip : track.clips)
            if (xOf(double(clip.end())) > -2 && xOf(double(clip.start)) < width() + 2)
                paintClip(p, track, row, clip);
        for (const Transition &x : track.transitions) {
            const double a = xOf(double(x.start())), b = xOf(double(x.end()));
            if (b < 0 || a > width())
                continue;
            const QRectF box(a, row.y + kTitle, std::max(3.0, b - a), row.height - kTitle - 1);
            const bool chosen = x.id == Editor::instance()->selectedTransition();
            QColor tint = token("accent");
            const QColor line = tint.lighter(135);
            tint.setAlpha(chosen ? 150 : 110);
            if (!x.left || !x.right) {
                /* How much there is of the clip, along its time. */
                QPolygonF level;
                for (int i = 0; i <= kCurve; ++i) {
                    const double along = double(i) / kCurve, there = x.through(along);
                    level << QPointF(box.left() + along * box.width(), box.top() + (x.left ? there : 1 - there) * box.height());
                }
                p.setPen(Qt::NoPen);
                /* Dark, so that any picture is quiet under it, then its colour. */
                QPolygonF part = level;
                part << (x.left ? box.topRight() : box.topLeft());
                p.setBrush(QColor(12, 12, 16, 170));
                p.drawPolygon(part);
                p.setBrush(tint);
                p.drawPolygon(part);
                p.setPen(QPen(QColor(0, 0, 0, 150), chosen ? 4.5 : 3.5));
                p.setBrush(Qt::NoBrush);
                p.drawPolyline(level);
                p.setPen(QPen(chosen ? token("bright") : line, chosen ? 2.5 : 1.8));
                p.drawPolyline(level);
                continue;
            }
            p.fillRect(box, QColor(12, 12, 16, 190));
            p.setPen(QPen(chosen ? token("bright") : line, chosen ? 2.5 : 1.5));
            p.setBrush(tint);
            p.drawRect(box.adjusted(1, 1, -1, -1));
            QPolygonF way;
            for (int i = 0; i <= kCurve; ++i)
                way << QPointF(box.left() + 1 + (box.width() - 2) * i / kCurve, box.bottom() - 1 - x.through(double(i) / kCurve) * (box.height() - 2));
            p.drawPolyline(way);
            if (const TransitionKind *kind = transition_kind(x.kind); kind && box.width() > 46) {
                p.setPen(token("bright"));
                p.drawText(box.adjusted(6, 3, -4, 0), Qt::AlignLeft | Qt::AlignTop,
                           p.fontMetrics().elidedText(kind->name, Qt::ElideRight, int(box.width()) - 10));
            }
        }
        for (const Clip &clip : track.clips)
            if (xOf(double(clip.end())) > -2 && xOf(double(clip.start)) < width() + 2)
                paintFades(p, track, row, clip);
        if (track.locked)
            p.fillRect(QRectF(0, row.y, width(), row.height), QBrush(QColor(0, 0, 0, 90), Qt::BDiagPattern));
        if (track.hidden || track.mute)
            p.fillRect(QRectF(0, row.y, width(), row.height), QColor(window.red(), window.green(), window.blue(), 130));
    }
    if (end < width())
        p.fillRect(QRectF(end, 0, 1, m_height), border);
    if (s->in >= 0 || s->out >= 0) {
        QColor shade = token("accent");
        shade.setAlpha(26);
        const double a = xOf(double(std::max<qint64>(0, s->in))), b = s->out >= 0 ? xOf(double(s->out)) : end;
        p.fillRect(QRectF(a, m_top, b - a, height()), shade);
    }

    if (m_dropping && (!m_dropMedia.isEmpty() || !m_dropWhat.isEmpty())) {
        const QColor accent = token("accent");
        QColor fill = accent;
        fill.setAlpha(90);
        const auto mark = [&](double y, double height, qint64 start, qint64 end, const QString &name) {
            const double a = xOf(double(start));
            const QRectF place(a, y + 1, end > start ? std::max(6.0, double(end - start) * m_zoom) : 6.0, height - 2);
            p.setPen(QPen(accent, 1.5));
            p.setBrush(fill);
            p.drawRect(place);
            p.setPen(token("bright"));
            p.drawText(place.adjusted(6, 0, -4, 0).intersected(QRectF(0, place.y(), width(), place.height())), Qt::AlignVCenter | Qt::TextSingleLine, name);
        };
        if (!m_dropWhat.isEmpty())
            for (const Row &row : std::as_const(m_rows))
                if (row.id == m_dropTrack)
                    mark(row.y, row.height, m_dropFrame, m_dropFrame, {});
        /* Where its picture and its sound go. */
        double below = m_height;
        QMap<qint64, double> added;
        for (const Editor::Falling &part : std::as_const(m_falling)) {
            const auto row = std::find_if(m_rows.cbegin(), m_rows.cend(), [&](const Row &r) { return r.id == part.track; });
            if (row != m_rows.cend()) {
                mark(row->y, row->height, part.start, part.end, part.name);
                continue;
            }
            /* On a track that is made for it. */
            if (!added.contains(part.track)) {
                added[part.track] = part.video ? 0 : below;
                below += part.video ? 0 : kAudioRow;
            }
            mark(added[part.track], part.video ? 20 : kAudioRow, part.start, part.end, Editor::tr("New track: %1").arg(part.name));
        }
    }
    if (m_doing == Doing::Marquee && m_started) {
        QColor accent = token("accent");
        p.setPen(accent);
        accent.setAlpha(40);
        p.setBrush(accent);
        const QPointF shift(0, m_top - rulerHeight());
        p.drawRect(QRectF(m_pressed + shift, m_last + shift).normalized());
    }
    p.restore();

    if (m_snapped >= 0) {
        p.setPen(QPen(token("warning"), 1, Qt::DashLine));
        const double x = std::floor(xOf(double(m_snapped))) + 0.5;
        p.drawLine(QPointF(x, rulerHeight()), QPointF(x, height()));
    }
    paintRuler(p, *s);
    if (!s->captions.isEmpty())
        paintCaptions(p, *s);
}

void TimelineItem::paintCaptions(QPainter &p, const Sequence &s)
{
    p.fillRect(QRectF(0, kRuler, width(), kCaptions), token("window"));
    p.fillRect(QRectF(0, kRuler + kCaptions - 1, width(), 1), token("border"));
    QFont font(ThemeManager::instance()->tokens().value(QStringLiteral("fontFamily")).toString());
    font.setPixelSize(ThemeManager::instance()->tokens().value(QStringLiteral("smallFontSize")).toInt());
    p.setFont(font);
    const qint64 chosen = Editor::instance()->caption();
    for (const Caption &caption : s.captions) {
        const double a = std::max(-4.0, xOf(double(caption.start))), b = std::min(width() + 4, xOf(double(caption.end())));
        if (b <= a)
            continue;
        const QRectF box(a + 0.5, kRuler + 2.5, std::max(1.5, b - a - 1), kCaptions - 6);
        p.setPen(QPen(caption.id == chosen ? token("bright") : QColor(0, 0, 0, 120), caption.id == chosen ? 2 : 1));
        p.setBrush(QColor(s.captionsShown ? QStringLiteral("#a8742c") : QStringLiteral("#6b6155")));
        p.drawRoundedRect(box, 3, 3);
        if (box.width() > 16) {
            p.setPen(QColor(255, 255, 255, 235));
            p.drawText(box.adjusted(5, 0, -3, 0), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(QString(caption.text).replace(QLatin1Char('\n'), QLatin1Char(' ')), Qt::ElideRight, int(box.width()) - 8));
        }
    }
}

void TimelineItem::paintRuler(QPainter &p, const Sequence &s)
{
    const QColor muted = token("muted"), border = token("border"), strong = token("borderStrong");
    const double h = kRuler;
    p.fillRect(QRectF(0, 0, width(), h), token("raised"));
    if (s.in >= 0 || s.out >= 0) {
        QColor accent = token("accent");
        accent.setAlpha(120);
        const double a = xOf(double(std::max<qint64>(0, s.in))), b = xOf(double(s.out >= 0 ? s.out : s.length()));
        p.fillRect(QRectF(a, h - 5, std::max(1.0, b - a), 5), accent);
    }
    /* A label about every 110 pixels, at a round time. */
    const double fps = std::max(1.0, std::round(s.rate.fps()));
    static const double steps[] = {1, 2, 5, 10, -0.5, -1, -2, -5, -10, -15, -30, -60, -120, -300, -600, -900, -1800, -3600, -7200, -18000};
    double step = fps * 36000;
    for (const double candidate : steps) {
        const double frames = candidate > 0 ? candidate : std::max(1.0, std::round(-candidate * fps));
        if (frames * m_zoom >= 110) {
            step = frames;
            break;
        }
    }
    const int parts = step >= 10 && std::fmod(step, 10) == 0 ? 10 : step >= 5 && std::fmod(step, 5) == 0 ? 5 : step >= 2 ? 2 : 1;
    QFont font(ThemeManager::instance()->tokens().value(QStringLiteral("monoFamily")).toString());
    font.setPixelSize(ThemeManager::instance()->tokens().value(QStringLiteral("tinyFontSize")).toInt() + 1);
    p.setFont(font);
    p.setRenderHint(QPainter::Antialiasing, false);
    for (double frame = std::floor(m_origin / step) * step; xOf(frame) < width(); frame += step) {
        const double x = std::floor(xOf(frame)) + 0.5;
        p.setPen(strong);
        p.drawLine(QPointF(x, 4), QPointF(x, h));
        for (int i = 1; i < parts; ++i) {
            const double sub = std::floor(xOf(frame + step * i / parts)) + 0.5;
            p.drawLine(QPointF(sub, h - (parts == 10 && i == 5 ? 9 : 5)), QPointF(sub, h));
        }
        p.setPen(muted);
        p.drawText(QPointF(x + 4, 13), timecode(qint64(frame), s.rate));
    }
    p.fillRect(QRectF(0, h - 1, width(), 1), border);
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const Marker &marker : s.markers) {
        const double x = xOf(double(marker.frame));
        if (x < -10 || x > width() + 10)
            continue;
        const QColor color = labelColor(marker.color.isEmpty() ? QStringLiteral("green") : marker.color, {}).lighter(140);
        QPainterPath flag;
        flag.moveTo(x - 4, h - 13);
        flag.lineTo(x + 4, h - 13);
        flag.lineTo(x + 4, h - 6);
        flag.lineTo(x, h - 1);
        flag.lineTo(x - 4, h - 6);
        flag.closeSubpath();
        p.fillPath(flag, color);
    }
}

void TimelineItem::paintClip(QPainter &p, const Track &track, const Row &row, const Clip &clip)
{
    Editor *editor = Editor::instance();
    const Sequence &s = *editor->active();
    const MediaItem *item = editor->project().item(clip.media);
    const bool chosen = editor->selection().contains(clip.id);
    const double a = xOf(double(clip.start)), b = xOf(double(clip.end()));
    /* Only what can be seen is drawn: a long clip zoomed in is very wide. */
    const double left = std::max(a, -20.0), right = std::min(b, width() + 20.0);
    const QRectF box(left, row.y + 0.5, std::max(1.5, right - left), row.height - 1);
    const QString kind = !track.video ? QStringLiteral("audio") : item ? QLatin1String(media_kind_id(item->kind)) : QString();
    QColor color = labelColor(clip.label.isEmpty() && item ? item->label : clip.label, kind);
    if (!ThemeManager::instance()->dark())
        color = color.lighter(135);
    if (!clip.enabled)
        color = token("button");
    p.save();
    QPainterPath shape;
    shape.addRoundedRect(box, 3, 3);
    p.setClipPath(shape, Qt::IntersectClip);
    p.fillRect(box, color.darker(track.video ? 128 : 165));
    const QRectF body(box.x(), row.y + kTitle, box.width(), row.height - kTitle);
    const bool missing = !item || (!item->path.isEmpty() && item->video + item->audio == 0);
    if (item && body.height() > 14 && box.width() > 4) {
        if (track.video && m_film != QLatin1String("none"))
            paintFilm(p, clip, *item, body);
        else if (!track.video && m_waves)
            paintWave(p, clip, *item, body);
    }
    p.fillRect(QRectF(box.x(), box.y(), box.width(), kTitle), color);
    if (track.video && item && item->kind == MediaKind::Title)
        paintParts(p, clip, *item, body);

    if (!track.video && row.height > 40 && box.width() > 8) {
        /* The volume, with its keyframes. */
        const Param volume = clip.paramOf(QStringLiteral("volume"));
        p.setPen(QPen(QColor(255, 255, 255, 170), 1));
        const auto y = [&](double x) { return row.y + volumeY(clip, clip.mediaTime(frameAt(x), s.rate), row); };
        if (!volume.animated()) {
            p.drawLine(QPointF(box.left(), y(left)), QPointF(box.right(), y(left)));
        } else {
            QPolygonF line;
            for (double x = box.left(); x < box.right() + 4; x += 4)
                line << QPointF(x, y(x));
            p.drawPolyline(line);
            p.setBrush(token("bright"));
            for (const Key &key : volume.keys) {
                const double along = (clip.reverse ? clip.in - key.time : key.time - clip.in) / clip.speed;
                const double x = a + along / s.rate.seconds(1) * m_zoom;
                if (x > box.left() && x < box.right())
                    p.drawEllipse(QPointF(x, y(x)), 2.5, 2.5);
            }
        }
    }

    /* The name stays in view as the clip scrolls. */
    const double from = std::max(a, 0.0) + 6;
    if (right - from > 14) {
        QString name = clip.name.isEmpty() && item ? item->name : clip.name;
        if (!item)
            name = QCoreApplication::translate("Timeline", "Missing");
        if (item && item->kind == MediaKind::Text && clip.name.isEmpty())
            name = clip.settings.value(QStringLiteral("text")).simplified();
        if (item && item->kind == MediaKind::Multicam && track.video)
            name = QStringLiteral("[%1] %2").arg(clip.angle + 1).arg(item->angles.value(clip.angle).name);
        if (std::abs(clip.speed - 1) > 1e-4 || clip.reverse)
            name += clip.speed < 1e-3 ? QStringLiteral(" [%1]").arg(QCoreApplication::translate("Timeline", "still"))
                                      : QStringLiteral(" [%1%2%]").arg(clip.reverse ? QStringLiteral("-") : QString()).arg(clip.speed * 100, 0, 'g', 4);
        double x = from;
        if (!clip.effects.isEmpty()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 210));
            p.drawRoundedRect(QRectF(x, row.y + 4, 13, 9), 2, 2);
            QFont tiny = p.font(), was = p.font();
            tiny.setPixelSize(8);
            tiny.setBold(true);
            p.setFont(tiny);
            p.setPen(color.darker(150));
            p.drawText(QRectF(x, row.y + 4, 13, 9), Qt::AlignCenter, QStringLiteral("fx"));
            p.setFont(was);
            x += 18;
        }
        p.setPen(missing ? token("live").lighter(140) : QColor(255, 255, 255, clip.enabled ? 235 : 120));
        p.drawText(QRectF(x, row.y + 1, right - x - 4, kTitle - 1), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(name, Qt::ElideRight, int(right - x - 4)));
    }
    p.restore();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(chosen ? token("bright") : QColor(0, 0, 0, 120), chosen ? 2 : 1));
    p.drawRoundedRect(chosen ? box.adjusted(1, 0.5, -1, -1) : box, 3, 3);
}

/* The buttons that are dragged for a fade: of the clip under the pointer, of
 * the chosen ones, and wherever there is a fade. */
void TimelineItem::paintFades(QPainter &p, const Track &track, const Row &row, const Clip &clip)
{
    for (const edit::Edge edge : {edit::Edge::Start, edit::Edge::End}) {
        const auto at = fadeAt(track, row, clip, edge);
        if (!at || !(edit::fade_of(track, clip.id, edge) || clip.id == m_hovered || Editor::instance()->selection().contains(clip.id)))
            continue;
        const bool held = m_doing == Doing::Fade && m_grabbed.id == clip.id && (edge == edit::Edge::Start) == (m_grabbed.part == Part::FadeIn);
        p.setPen(QPen(QColor(0, 0, 0, 170), 1));
        p.setBrush(held ? token("accent") : QColor(255, 255, 255, 235));
        p.drawEllipse(*at, 4.5, 4.5);
    }
}

/* Where a graphic comes in and where it goes: lighter, up to a line. */
void TimelineItem::paintParts(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box)
{
    Editor *editor = Editor::instance();
    const TitleSpan span = title_span(editor->titleParts(item.path), clip, editor->active()->rate);
    const double a = xOf(double(clip.start)), b = xOf(double(clip.end())), in = xOf(span.in), out = xOf(span.out);
    const QFont was = p.font();
    QFont tiny = was;
    tiny.setPixelSize(ThemeManager::instance()->tokens().value(QStringLiteral("tinyFontSize")).toInt());
    const auto zone = [&](double from, double to, bool comes) {
        if (to - from < 1.5 || to < box.left() || from > box.right())
            return;
        const double edge = comes ? to : from;
        /* It comes up, and goes down. */
        QPolygonF slope;
        slope << QPointF(comes ? from : to, box.bottom()) << QPointF(edge, box.top()) << QPointF(edge, box.bottom());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, clip.enabled ? 70 : 30));
        p.drawPolygon(slope);
        p.setPen(QPen(QColor(255, 255, 255, clip.enabled ? 200 : 90), 1));
        p.drawLine(QPointF(comes ? from : to, box.bottom()), QPointF(edge, box.top()));
        p.drawLine(QPointF(edge, box.top()), QPointF(edge, box.bottom()));
        const QString name = comes ? tr("In", "where a graphic comes in") : tr("Out", "where a graphic goes");
        p.setFont(tiny);
        const double wide = p.fontMetrics().horizontalAdvance(name);
        if (to - from > wide + 10 && box.height() > 24) {
            const QRectF place(comes ? edge - wide - 7 : edge + 3, box.bottom() - p.fontMetrics().height() - 2, wide + 4, p.fontMetrics().height());
            p.fillRect(place, QColor(0, 0, 0, 130));
            p.setPen(QColor(255, 255, 255, 230));
            p.drawText(place, Qt::AlignCenter, name);
        }
        p.setFont(was);
    };
    zone(a, in, true);
    zone(out, b, false);
}

void TimelineItem::paintFilm(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box)
{
    Editor *editor = Editor::instance();
    const Sequence &s = *editor->active();
    if (item.kind == MediaKind::Adjustment || item.kind == MediaKind::Text)
        return;
    const bool sized = item.width > 0 && item.height > 0;
    const double aspect = sized ? double(item.width) / item.height : double(s.width) / s.height;
    /* A few heights only, so that resizing a row does not draw all again. */
    const int asked = box.height() <= 40 ? 36 : box.height() <= 80 ? 72 : 144;
    const double wide = std::max(16.0, box.height() * aspect);
    const double a = xOf(double(clip.start));
    const bool still = item.kind == MediaKind::Image || item.kind == MediaKind::Color || item.kind == MediaKind::Bars ||
                       item.kind == MediaKind::Title || item.kind == MediaKind::VirtualSet;
    /* One every so many seconds of the media: a power of two, so the same
     * pictures serve while zooming. */
    const double each = wide / m_zoom * s.rate.seconds(1) * clip.speed;
    const double grid = std::pow(2.0, std::ceil(std::log2(std::max(0.05, each / 1.5))));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    /* frame: of the sequence, whose picture goes there. */
    const auto draw = [&](double x, double frame, double grid) {
        double seconds = still ? 0 : clip.mediaTime(frame, s.rate);
        QString media = clip.media;
        const MediaItem *shown = &item;
        if (item.kind == MediaKind::Multicam) {
            /* The camera that is shown, at its own time. */
            const AngleAt there = angle_at(editor->project(), item, clip.angle, seconds, true);
            if (!there.media)
                return;
            shown = there.media;
            media = shown->id;
            seconds = shown->still() && shown->kind != MediaKind::Sequence && shown->kind != MediaKind::Multicam ? 0 : there.time;
        }
        if (!still)
            seconds = std::max(0.0, std::round(seconds / grid) * grid);
        if (shown->duration > 0)
            seconds = std::min(seconds, std::max(0.0, shown->duration - 0.1));
        const QImage image = editor->thumbnail(media, seconds, asked);
        if (image.isNull())
            return;
        QRectF place(x, box.y(), wide - 1, box.height());
        if (shown != &item)
            place.setWidth(std::min(place.width(), box.height() * image.width() / image.height()));
        p.drawImage(place, image);
    };
    if (m_film == QLatin1String("ends")) {
        /* The first picture and the last, where there is room for both. */
        const double b = xOf(double(clip.end()));
        if (a + wide > box.left())
            draw(a, double(clip.start), 0.1);
        if (b - a >= wide * 2 && b - wide < box.right())
            draw(b - wide, double(clip.end() - 1), 0.1);
        return;
    }
    for (double x = a + std::floor((box.left() - a) / wide) * wide; x < box.right(); x += wide)
        if (x >= a - 1)
            draw(x, frameAt(x + 1), grid);
}

void TimelineItem::paintWave(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box)
{
    Editor *editor = Editor::instance();
    const Sequence &s = *editor->active();
    const bool cameras = item.kind == MediaKind::Multicam;
    if (!cameras && item.kind != MediaKind::File)
        return;
    /* What is drawn: the file's sound, or the channels that are heard of it. */
    struct Shown {
        SoundPtr sound;
        int heard[2] = {1, 2}; /* on the left and on the right: its channels, as bits */
    };
    /* The file, or each camera that is heard, with what was chosen of it. */
    struct From {
        int angle = 0;
        ChannelMap map;
        const MediaItem *of = nullptr;
        QVarLengthArray<Shown, 4> shown;
    };
    const QString key = QStringLiteral("channels");
    ChannelMap whole = channel_map(clip.settings.value(key));
    if (cameras && !whole.set)
        whole = channel_map(item.settings.value(key));
    if (!cameras && names_cameras(whole))
        whole = {};
    std::vector<From> sources;
    if (cameras && whole.set) {
        const QMap<int, ChannelMap> by = channels_by_camera(whole, angle_of(clip, false));
        for (auto it = by.begin(); it != by.end(); ++it)
            sources.push_back({it.key(), *it, &item, {}});
    } else {
        sources.push_back({angle_of(clip, false), whole, &item, {}});
    }
    /* Left and right are the same: one of them says it all. */
    bool same = false;
    const auto show = [&](From &one, const MediaItem &file) {
        one.shown.clear();
        ChannelMap map = cameras ? fitting_channels(one.map, file.path) : one.map;
        if (!map.set)
            map = channel_map(file.settings.value(key));
        if (!map.set) {
            if (SoundPtr sound = editor->sounds().get(file.path))
                one.shown.append({std::move(sound), {1, 2}});
            same = file.info.endsWith(QLatin1String("mono"));
            return;
        }
        same = whole.set ? whole.sides[0] == whole.sides[1] : map.sides[0] == map.sides[1];
        QMap<QString, std::array<int, 2>> pairs;
        for (int side = 0; side < 2; ++side)
            for (const ChannelRef &ref : std::as_const(map.sides[side]))
                pairs[AudioCache::pairOf(file.path, ref.stream, ref.channel)][std::size_t(side)] |= 1 << (ref.channel % 2);
        for (auto it = pairs.cbegin(); it != pairs.cend(); ++it)
            if (SoundPtr sound = editor->sounds().get(it.key()))
                one.shown.append({std::move(sound), {(*it)[0], (*it)[1]}});
    };
    if (!cameras && !item.path.isEmpty())
        show(sources.front(), item);
    const double per = double(kSampleRate) / kPeakFrames; /* peaks in a second */
    /* The left above, the right below, where there is room for both. */
    const bool two = box.height() >= 20;
    const auto draw = [&](double x, double middle, double half, int low, int high, QVarLengthArray<QLineF, 4096> &lines) {
        lines.append(QLineF(x, middle - half * high / 32767.0, x, middle - half * low / 32767.0 + 0.6));
    };
    bool divided = false;
    QVarLengthArray<QLineF, 4096> lines;
    for (double x = std::floor(box.left()) + 0.5; x < box.right(); x += 1) {
        int low[2] = {}, high[2] = {};
        bool any = false;
        for (From &one : sources) {
            double seconds = clip.mediaTime(frameAt(x), s.rate), speed = clip.speed;
            if (cameras) {
                /* The sound that is heard there. */
                const AngleAt there = angle_at(editor->project(), item, one.angle, seconds, false);
                if (there.media != one.of) {
                    one.of = there.media;
                    one.shown.clear();
                    if (one.of && one.of->kind == MediaKind::File && !one.of->path.isEmpty())
                        show(one, *one.of);
                }
                seconds = there.time;
                speed *= there.speed;
            }
            const double step = s.rate.seconds(1) / m_zoom * speed * per;
            double at = seconds * per;
            if (clip.reverse)
                at -= step;
            const std::int64_t from = std::int64_t(std::floor(at)), to = std::max(from + 1, std::int64_t(std::ceil(at + step)));
            if (to <= 0)
                continue;
            /* At most so many of them: enough for the eye when far out. */
            const std::int64_t skip = std::max<std::int64_t>(1, (to - from) / 24);
            for (const Shown &part : std::as_const(one.shown)) {
                int l[2] = {}, h[2] = {};
                any = part.sound->range(from, to, skip, l, h) || any;
                for (int side = 0; side < 2; ++side)
                    for (int c = 0; c < 2; ++c)
                        if (part.heard[side] & (1 << c)) {
                            low[side] = std::min(low[side], l[c]);
                            high[side] = std::max(high[side], h[c]);
                        }
            }
        }
        if (!any)
            continue;
        if (two && !same) {
            divided = true;
            const double quarter = box.height() / 4;
            draw(x, box.top() + quarter, quarter - 1, low[0], high[0], lines);
            draw(x, box.top() + quarter * 3, quarter - 1, low[1], high[1], lines);
        } else {
            draw(x, box.center().y(), box.height() / 2 - 1, std::min(low[0], low[1]), std::max(high[0], high[1]), lines);
        }
    }
    p.setRenderHint(QPainter::Antialiasing, false);
    if (divided)
        p.fillRect(QRectF(box.left(), std::floor(box.center().y()), box.width(), 1), QColor(0, 0, 0, 90));
    p.setPen(QColor(255, 255, 255, 120));
    p.drawLines(lines.constData(), int(lines.size()));
    p.setRenderHint(QPainter::Antialiasing, true);
    if (divided && box.width() > 60) {
        QFont tiny = p.font();
        tiny.setPixelSize(ThemeManager::instance()->tokens().value(QStringLiteral("tinyFontSize")).toInt());
        const QFont was = p.font();
        p.setFont(tiny);
        p.setPen(QColor(255, 255, 255, 190));
        /* L and R, in what is seen of it. */
        const double x = std::max(box.left(), 0.0) + 4;
        p.drawText(QRectF(x, box.top(), 20, box.height() / 2), Qt::AlignTop, Editor::tr("L", "the left channel"));
        p.drawText(QRectF(x, box.center().y(), 20, box.height() / 2), Qt::AlignTop, Editor::tr("R", "the right channel"));
        p.setFont(was);
    }
}

/* ---- the pointer ---- */

void TimelineItem::say(const QString &text, QPointF at)
{
    if (text == m_hint && at == m_hintAt)
        return;
    m_hint = text;
    m_hintAt = at;
    emit hintChanged();
}

qint64 TimelineItem::snap(qint64 frame, const edit::Ids &leaveOut)
{
    m_snapped = -1;
    Editor *editor = Editor::instance();
    if (!editor->snapping())
        return frame;
    /* The places things were at when the drag began. */
    const Sequence *s = editor->dragging() ? editor->dragBase().active() : editor->active();
    QList<qint64> points = edit::snap_points(*s, leaveOut);
    if (m_doing != Doing::Scrub)
        points.append(editor->position());
    points.append(0);
    double best = 9;
    qint64 to = frame;
    for (const qint64 point : std::as_const(points))
        if (const double d = std::abs(double(point - frame)) * m_zoom; d < best) {
            best = d;
            to = point;
            m_snapped = point;
        }
    return to;
}

/* Of the moving clips, the end that is nearest to something decides. */
qint64 TimelineItem::snapMove(qint64 by)
{
    const Sequence *s = Editor::instance()->dragging() ? Editor::instance()->dragBase().active() : Editor::instance()->active();
    double best = 1e9;
    qint64 to = by, line = -1;
    for (const Track &track : s->tracks)
        for (const Clip &clip : track.clips) {
            if (!m_moving.contains(clip.id))
                continue;
            for (const qint64 edge : {clip.start, clip.end()}) {
                const qint64 there = snap(edge + by, m_moving);
                if (m_snapped < 0)
                    continue;
                if (const double d = std::abs(double(there - edge - by)); d < best) {
                    best = d;
                    to = there - edge;
                    line = m_snapped;
                }
            }
        }
    m_snapped = line;
    return to;
}

void TimelineItem::setCursorFor(const Hit &hit, Qt::KeyboardModifiers modifiers)
{
    const QString tool = Editor::instance()->tool();
    const bool edge = hit.part == Part::Start || hit.part == Part::End;
    Qt::CursorShape shape = Qt::ArrowCursor;
    if (hit.part == Part::Ruler)
        shape = Qt::ArrowCursor;
    else if (hit.part == Part::Marker)
        shape = Qt::PointingHandCursor;
    else if (hit.part == Part::Caption)
        shape = Qt::ArrowCursor;
    else if (hit.part == Part::CaptionStart || hit.part == Part::CaptionEnd)
        shape = Qt::SizeHorCursor;
    else if (tool == QLatin1String("track") || tool == QLatin1String("trackback"))
        shape = Qt::PointingHandCursor;
    else if (hit.part == Part::TransitionStart || hit.part == Part::TransitionEnd)
        shape = Qt::SizeHorCursor;
    else if (edge)
        shape = tool == QLatin1String("ripple") || (modifiers & Qt::ControlModifier) ? Qt::SplitHCursor : Qt::SizeHorCursor;
    else if (hit.part == Part::FadeIn || hit.part == Part::FadeOut)
        shape = Qt::PointingHandCursor;
    else if (hit.part == Part::Volume)
        shape = Qt::SizeVerCursor;
    setCursor(shape);
}

std::optional<TimelineItem::Razor> TimelineItem::razorAt(const Hit &hit, QPointF at, Qt::KeyboardModifiers modifiers)
{
    Editor *editor = Editor::instance();
    const Sequence *s = editor->active();
    if (!s || !hit.id || hit.row < 0 || editor->tool() != QLatin1String("razor") || s->tracks[m_rows[hit.row].track].locked ||
        (hit.part != Part::Body && hit.part != Part::Start && hit.part != Part::End && hit.part != Part::Volume))
        return {};
    Razor razor{snap(qint64(std::lround(frameAt(at.x()))), {}), editor->together({hit.id})};
    m_snapped = -1;
    if (modifiers & Qt::ShiftModifier)
        for (const Track &track : s->tracks)
            if (const Clip *clip = track.clipAt(razor.frame); clip && !track.locked)
                razor.clips.insert(clip->id);
    return razor;
}

void TimelineItem::showRazor()
{
    QVariantList cuts;
    qint64 at = m_razorAt;
    if (m_pointer && m_doing == Doing::Nothing)
        if (const auto razor = razorAt(hitAt(*m_pointer), *m_pointer, m_pointerKeys)) {
            at = razor->frame;
            const Sequence *s = Editor::instance()->active();
            for (const Row &row : std::as_const(m_rows))
                if (row.track < s->tracks.size() && edit::razors(s->tracks[row.track], at, razor->clips))
                    cuts.append(QVariantMap{{QStringLiteral("y"), row.y}, {QStringLiteral("height"), row.height}});
        }
    /* Its x follows the view too. */
    if (cuts.isEmpty() && m_razorCuts.isEmpty())
        return;
    m_razorAt = at;
    m_razorCuts = cuts;
    emit razorChanged();
}

bool TimelineItem::eventFilter(QObject *watched, QEvent *event)
{
    if (m_pointer && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Shift && !key->isAutoRepeat()) {
            m_pointerKeys.setFlag(Qt::ShiftModifier, event->type() == QEvent::KeyPress);
            showRazor();
        }
    }
    return QQuickPaintedItem::eventFilter(watched, event);
}

void TimelineItem::hoverMoveEvent(QHoverEvent *event)
{
    if (m_doing != Doing::Nothing)
        return;
    const Hit hit = hitAt(event->position());
    setCursorFor(hit, event->modifiers());
    m_pointer = event->position();
    m_pointerKeys = event->modifiers();
    showRazor();
    qint64 over = 0;
    if (const Sequence *s = Editor::instance()->active(); s && hit.row >= 0)
        if (const Clip *clip = s->tracks[m_rows[hit.row].track].clipAt(hit.frame))
            over = clip->id;
    if (std::exchange(m_hovered, over) != over)
        QQuickPaintedItem::update();
}

void TimelineItem::hoverLeaveEvent(QHoverEvent *)
{
    unsetCursor();
    m_pointer.reset();
    showRazor();
    if (std::exchange(m_hovered, 0))
        QQuickPaintedItem::update();
}

void TimelineItem::mousePressEvent(QMouseEvent *event)
{
    Editor *editor = Editor::instance();
    const Sequence *s = editor->active();
    forceActiveFocus(Qt::MouseFocusReason);
    if (!s || m_doing != Doing::Nothing)
        return;
    m_pressed = m_last = event->position();
    m_started = false;
    m_snapped = -1;
    const Hit hit = m_grabbed = hitAt(m_pressed);
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    const QString tool = editor->tool();
    event->accept();

    if (event->button() == Qt::MiddleButton) {
        m_doing = Doing::Pan;
        m_panFrom = m_origin;
        m_topFrom = m_top;
        return;
    }
    const bool fade = hit.part == Part::FadeIn || hit.part == Part::FadeOut;
    if (const Sequence *all = editor->active(); all && (fade || hit.part == Part::Body || hit.part == Part::Start || hit.part == Part::End || hit.part == Part::Volume))
        for (const Track &track : all->tracks)
            if (track.find(hit.id))
                editor->showSide(!track.video);
    if (event->button() == Qt::RightButton) {
        const bool clip = fade || hit.part == Part::Body || hit.part == Part::Start || hit.part == Part::End || hit.part == Part::Volume;
        const bool transition = hit.part == Part::Transition || hit.part == Part::TransitionStart || hit.part == Part::TransitionEnd;
        const bool captionHit = hit.part == Part::Caption || hit.part == Part::CaptionStart || hit.part == Part::CaptionEnd;
        if (captionHit)
            editor->selectCaption(hit.id);
        if (clip && !editor->selection().contains(hit.id))
            editor->select(editor->together({hit.id}));
        else if (transition)
            editor->selectTransition(hit.id);
        emit menuRequested(clip ? QStringLiteral("clip")
                           : transition ? QStringLiteral("transition")
                           : hit.part == Part::Marker ? QStringLiteral("marker")
                           : captionHit ? QStringLiteral("caption")
                           : hit.part == Part::Ruler ? QStringLiteral("ruler")
                                                     : QStringLiteral("empty"),
                           clip || transition || captionHit || hit.part == Part::Marker ? hit.id : hit.row >= 0 ? m_rows[hit.row].id : 0,
                           m_pressed.x(), m_pressed.y());
        return;
    }

    if (hit.part == Part::Ruler) {
        m_doing = Doing::Scrub;
        m_scroller.start();
        editor->seek(snap(qint64(std::lround(frameAt(m_pressed.x()))), {}), true);
        m_snapped = -1;
        return;
    }
    if (hit.part == Part::Marker) {
        m_doing = Doing::MarkerMove;
        for (const Marker &marker : s->markers)
            if (marker.id == hit.id) {
                m_from = marker.frame;
                editor->seek(marker.frame);
            }
        return;
    }
    if (m_pressed.y() < rulerHeight()) {
        editor->selectCaption(hit.id);
        for (const Caption &caption : s->captions)
            if (caption.id == hit.id) {
                m_from = hit.part == Part::CaptionEnd ? caption.end() : caption.start;
                m_doing = Doing::CaptionMove;
            }
        return;
    }
    const bool locked = hit.row >= 0 && s->tracks[m_rows[hit.row].track].locked;
    if (const bool back = tool == QLatin1String("trackback"); back || tool == QLatin1String("track")) {
        edit::Ids all;
        for (const Track &track : s->tracks)
            for (const Clip &clip : track.clips)
                if (!track.locked && (back ? clip.start <= hit.frame : clip.end() > hit.frame) &&
                    (!(modifiers & Qt::ShiftModifier) || (hit.row >= 0 && track.id == m_rows[hit.row].id)))
                    all.insert(clip.id);
        editor->select(all);
        m_moving = all;
        m_doing = all.isEmpty() ? Doing::Nothing : Doing::Move;
        return;
    }
    if (fade) {
        /* Before choosing the clip, which says nothing about the fade. */
        const Transition *now = edit::fade_of(s->tracks[m_rows[hit.row].track], hit.id, hit.part == Part::FadeIn ? edit::Edge::Start : edit::Edge::End);
        m_from = now ? now->before + now->after : 0;
        m_curveFrom = now ? now->curve : 0;
        if (!editor->selection().contains(hit.id))
            editor->select(editor->together({hit.id}));
        m_doing = Doing::Fade;
        return;
    }
    if (hit.part == Part::Transition || hit.part == Part::TransitionStart || hit.part == Part::TransitionEnd) {
        editor->selectTransition(hit.id);
        if (hit.part != Part::Transition && !locked) {
            m_doing = Doing::Resize;
            for (const Transition &x : s->tracks[m_rows[hit.row].track].transitions)
                if (x.id == hit.id)
                    m_from = hit.part == Part::TransitionStart ? x.start() : x.end();
        }
        return;
    }
    if (const auto razor = razorAt(hit, m_pressed, modifiers)) {
        editor->change(Editor::tr("Cut"), [&](Project &project, Sequence &q) { edit::razor(project, q, razor->frame, razor->clips); });
        return;
    }
    if (hit.id && !locked && (tool == QLatin1String("slip") || tool == QLatin1String("slide"))) {
        if (!editor->selection().contains(hit.id))
            editor->select(editor->together({hit.id}));
        m_doing = tool == QLatin1String("slip") ? Doing::Slip : Doing::Slide;
        m_moving = editor->together({hit.id});
        return;
    }
    if ((hit.part == Part::Start || hit.part == Part::End) && !locked) {
        const Clip *clip = s->clip(hit.id);
        m_edge = hit.part == Part::Start ? edit::Edge::Start : edit::Edge::End;
        m_from = hit.part == Part::Start ? clip->start : clip->end();
        m_trim = tool == QLatin1String("ripple") || (tool == QLatin1String("select") && (modifiers & Qt::ControlModifier)) ? edit::Trim::Ripple
                 : tool == QLatin1String("roll") ? edit::Trim::Roll
                                                 : edit::Trim::Normal;
        if (!editor->selection().contains(hit.id))
            editor->select(modifiers & Qt::AltModifier ? edit::Ids{hit.id} : editor->together({hit.id}));
        m_doing = tool == QLatin1String("stretch") ? Doing::Stretch : Doing::Trim;
        m_scroller.start();
        return;
    }
    if (hit.part == Part::Volume && !locked && tool == QLatin1String("select")) {
        editor->select(editor->together({hit.id}));
        m_doing = Doing::Volume;
        return;
    }
    if (hit.id) {
        const edit::Ids group = modifiers & Qt::AltModifier ? edit::Ids{hit.id} : editor->together({hit.id});
        m_wasSelected = editor->selection().contains(hit.id);
        if (modifiers & Qt::ShiftModifier) {
            editor->select(m_wasSelected ? editor->selection() - group : editor->selection() + group);
            if (m_wasSelected)
                return;
        } else if (!m_wasSelected) {
            editor->select(group);
        }
        if (locked)
            return;
        m_moving = editor->selection();
        m_doing = Doing::Move;
        m_scroller.start();
        return;
    }
    /* Nothing there. */
    m_before = modifiers & Qt::ShiftModifier ? editor->selection() : edit::Ids{};
    editor->select(m_before);
    m_doing = Doing::Marquee;
}

void TimelineItem::mouseMoveEvent(QMouseEvent *event)
{
    m_last = event->position();
    if (m_doing == Doing::Nothing)
        return;
    if (!m_started && m_doing != Doing::Scrub && m_doing != Doing::Pan) {
        if ((m_last - m_pressed).manhattanLength() < QGuiApplication::styleHints()->startDragDistance() / 2)
            return;
        m_started = true;
    }
    update(m_last, event->modifiers());
}

void TimelineItem::update(QPointF at, Qt::KeyboardModifiers modifiers)
{
    Editor *editor = Editor::instance();
    const double moved = frameAt(at.x()) - (m_doing == Doing::Pan ? 0 : m_grabbed.frame);
    const qint64 by = qint64(std::lround(moved));
    const auto signedText = [&](qint64 frames) {
        return (frames < 0 ? QStringLiteral("-") : QStringLiteral("+")) + editor->timecodeOf(std::abs(frames));
    };
    m_snapped = -1;
    switch (m_doing) {
    case Doing::Nothing:
        return;
    case Doing::Scrub: {
        const qint64 frame = std::max<qint64>(0, qint64(std::lround(frameAt(at.x()))));
        const qint64 to = modifiers & Qt::ShiftModifier ? snap(frame, {}) : frame;
        if (to != editor->position())
            editor->seek(to, true);
        break;
    }
    case Doing::Pan:
        setOrigin(m_panFrom - (at.x() - m_pressed.x()) / m_zoom);
        setTop(m_topFrom - (at.y() - m_pressed.y()));
        return;
    case Doing::Marquee: {
        const QRectF area = QRectF(m_pressed, at).normalized();
        const Sequence *s = editor->active();
        edit::Ids clips = m_before;
        for (const Row &row : std::as_const(m_rows)) {
            const double y = row.y - m_top + rulerHeight();
            if (y > area.bottom() || y + row.height < area.top() || s->tracks[row.track].locked)
                continue;
            for (const Clip &clip : s->tracks[row.track].clips)
                if (xOf(double(clip.start)) < area.right() && xOf(double(clip.end())) > area.left())
                    clips.insert(clip.id);
        }
        editor->select(modifiers & Qt::AltModifier ? clips : editor->together(clips));
        break;
    }
    case Doing::Move: {
        const bool copying = modifiers & Qt::AltModifier, inserting = modifiers & Qt::ControlModifier;
        if (!editor->dragging())
            editor->beginDrag(copying ? Editor::tr("Duplicate") : Editor::tr("Move"));
        const qint64 to = snapMove(by);
        /* Which row it is over now, among those of its kind. */
        int up = 0;
        if (m_grabbed.row >= 0) {
            const bool video = m_rows[m_grabbed.row].video;
            const double y = at.y() - rulerHeight() + m_top;
            int now = m_grabbed.row, first = -1, last = -1;
            for (int i = 0; i < m_rows.size(); ++i) {
                if (m_rows[i].video != video)
                    continue;
                first = first < 0 ? i : first;
                last = i;
                if (y >= m_rows[i].y && y < m_rows[i].y + m_rows[i].height + 1)
                    now = i;
            }
            if (y < m_rows[first].y)
                now = video ? first - 1 : first; /* above the topmost: a new track */
            if (y > m_rows[last].y + m_rows[last].height)
                now = video ? last : last + 1;
            up = video ? m_grabbed.row - now : now - m_grabbed.row;
        }
        const bool video = m_grabbed.row >= 0 && m_rows[m_grabbed.row].video;
        const edit::Ids moving = m_moving;
        editor->drag([&](Project &project, Sequence &s) {
            if (up > 0) {
                const QList<int> rows = s.rows(video);
                int highest = 0;
                for (int i = 0; i < rows.size(); ++i)
                    for (const Clip &clip : std::as_const(s.tracks)[rows[i]].clips)
                        if (moving.contains(clip.id))
                            highest = i;
                for (int i = int(rows.size()); i <= highest + up; ++i)
                    edit::add_track(project, s, video);
            }
            if (!copying) {
                edit::move(project, s, moving, to, video ? up : 0, video ? 0 : up, inserting);
                return;
            }
            QList<edit::Placed> copies;
            QHash<qint64, qint64> links;
            for (const bool kind : {true, false}) {
                const QList<int> rows = s.rows(kind);
                for (int i = 0; i < rows.size(); ++i)
                    for (const Clip &clip : std::as_const(s.tracks)[rows[i]].clips) {
                        const int row = i + (kind == video ? up : 0);
                        if (!moving.contains(clip.id) || row < 0 || row >= rows.size() || clip.start + to < 0)
                            continue;
                        edit::Placed copy{std::as_const(s.tracks)[rows[row]].id, clip};
                        copy.clip.id = project.newId();
                        copy.clip.start += to;
                        for (Effect &effect : copy.clip.effects)
                            effect.id = project.newId();
                        if (clip.link) {
                            if (!links.contains(clip.link))
                                links[clip.link] = project.newId();
                            copy.clip.link = links[clip.link];
                        }
                        copies.append(copy);
                    }
            }
            edit::place(project, s, copies, inserting);
        });
        say(signedText(to), at);
        break;
    }
    case Doing::Trim:
    case Doing::Stretch: {
        if (!editor->dragging())
            editor->beginDrag(m_doing == Doing::Stretch ? Editor::tr("Rate stretch") : Editor::tr("Trim"));
        const edit::Ids own = editor->together({m_grabbed.id});
        const qint64 to = snap(qint64(std::lround(frameAt(at.x()) - frameAt(m_pressed.x()))) + m_from, own) - m_from;
        const bool linked = editor->property("linking").toBool() && !(modifiers & Qt::AltModifier);
        qint64 went = 0;
        editor->drag([&](Project &project, Sequence &s) {
            went = m_doing == Doing::Stretch ? edit::stretch(project, s, m_grabbed.id, m_edge, to, linked)
                                             : edit::trim(project, s, m_grabbed.id, m_edge, to, m_trim, linked);
        });
        if (went != to)
            m_snapped = -1;
        const Clip *clip = editor->active()->clip(m_grabbed.id);
        say(signedText(went) + (clip ? QStringLiteral("   ") + editor->timecodeOf(clip->length) : QString()), at);
        break;
    }
    case Doing::Slip:
    case Doing::Slide: {
        if (!editor->dragging())
            editor->beginDrag(m_doing == Doing::Slip ? Editor::tr("Slip") : Editor::tr("Slide"));
        qint64 went = 0;
        editor->drag([&](Project &project, Sequence &s) {
            went = m_doing == Doing::Slip ? edit::slip(project, s, m_moving, -by) : edit::slide(project, s, m_grabbed.id, by);
        });
        say(signedText(went), at);
        break;
    }
    case Doing::Resize: {
        if (!editor->dragging())
            editor->beginDrag(Editor::tr("Transition"));
        const qint64 to = qint64(std::lround(frameAt(at.x())));
        qint64 length = 0;
        editor->drag([&](Project &, Sequence &s) {
            for (Track &track : s.tracks)
                for (const Transition &x : std::as_const(track.transitions)) {
                    if (x.id != m_grabbed.id)
                        continue;
                    const bool start = m_grabbed.part == Part::TransitionStart;
                    const qint64 half = std::max<qint64>(1, start ? x.at - to : to - x.at);
                    /* Both sides follow when it is across the cut. */
                    const bool both = x.before > 0 && x.after > 0 && std::abs(x.before - x.after) <= 1 && !(modifiers & Qt::ShiftModifier);
                    edit::resize_transition(s, x.id, start || both ? half : x.before, !start || both ? half : x.after);
                    return;
                }
        });
        for (const Track &track : editor->active()->tracks)
            for (const Transition &x : track.transitions)
                if (x.id == m_grabbed.id)
                    length = x.before + x.after;
        say(editor->timecodeOf(length), at);
        break;
    }
    case Doing::Fade: {
        if (!editor->dragging())
            editor->beginDrag(Editor::tr("Fade"));
        const Clip *clip = editor->active()->clip(m_grabbed.id);
        if (!clip)
            break;
        const bool in = m_grabbed.part == Part::FadeIn, video = m_rows[m_grabbed.row].video;
        const qint64 edge = in ? clip->start : clip->end(), by = qint64(std::lround((at.x() - m_pressed.x()) / m_zoom));
        const qint64 to = snap(edge + (in ? m_from : -m_from) + by, {});
        const qint64 inside = in ? to - edge : edge - to, wanted = std::max<qint64>(0, inside);
        /* Out over the clip beside it: one transition for the two. */
        if (const qint64 beyond = -inside; beyond * m_zoom > 8) {
            bool made = false;
            editor->drag([&](Project &project, Sequence &s) {
                const auto of = [&]() { return edit::fade_of(s.tracks[m_rows[m_grabbed.row].track], m_grabbed.id, in ? edit::Edge::Start : edit::Edge::End); };
                if (!of())
                    edit::set_fade(project, s, m_grabbed.id, in ? edit::Edge::Start : edit::Edge::End, 1,
                                   video ? QStringLiteral("dissolve") : QStringLiteral("constant_power"));
                const Transition *fade = of();
                const qint64 id = fade ? fade->id : 0;
                made = id && edit::join_fade(s, id);
                if (made)
                    edit::resize_transition(s, id, beyond, beyond);
                else if (id)
                    edit::set_fade(project, s, m_grabbed.id, in ? edit::Edge::Start : edit::Edge::End, 0, {});
            });
            say(made ? Editor::tr("Transition") + QLatin1Char(' ') + editor->timecodeOf(beyond * 2)
                     : (in ? Editor::tr("Fade in") : Editor::tr("Fade out")) + QLatin1Char(' ') + editor->timecodeOf(0), at);
            break;
        }
        /* Up and down is its curve, once it is meant. */
        const double down = at.y() - m_pressed.y(), meant = std::abs(down) < 8 ? 0 : down < 0 ? down + 8 : down - 8;
        double curve = std::clamp(std::round(m_curveFrom - meant), -100.0, 100.0);
        if (meant && std::abs(curve) < 4)
            curve = 0;
        qint64 length = 0;
        editor->drag([&](Project &project, Sequence &s) {
            length = edit::set_fade(project, s, m_grabbed.id, in ? edit::Edge::Start : edit::Edge::End, wanted,
                                    video ? QStringLiteral("dissolve") : QStringLiteral("constant_power"), curve);
        });
        if (length != wanted)
            m_snapped = -1;
        say((in ? Editor::tr("Fade in") : Editor::tr("Fade out")) + QLatin1Char(' ') + editor->timecodeOf(length) +
                QStringLiteral("   ") + Editor::tr("Curve: %1").arg(curve > 0 ? QStringLiteral("+%1").arg(curve) : QString::number(curve)), at);
        break;
    }
    case Doing::Volume: {
        if (!editor->dragging())
            editor->beginDrag(Editor::tr("Volume"));
        const double db = -(at.y() - m_pressed.y()) / (m_rows[m_grabbed.row].height - kTitle - 2) * (kLoud - kQuiet);
        double now = 0;
        editor->drag([&](Project &, Sequence &s) {
            Clip *clip = s.clip(m_grabbed.id);
            if (!clip)
                return;
            Param param = clip->paramOf(QStringLiteral("volume"));
            const auto moved = [&](double v) { return std::clamp(std::round((v + db) * 10) / 10, -60.0, kLoud); };
            param.value = moved(param.value);
            for (Key &key : param.keys)
                key.value = moved(key.value);
            now = param.at(clip->mediaTime(m_grabbed.frame, s.rate));
            clip->params[QStringLiteral("volume")] = param;
        });
        say(QStringLiteral("%1 dB").arg(now, 0, 'f', 1), at);
        break;
    }
    case Doing::MarkerMove: {
        if (!editor->dragging())
            editor->beginDrag(Editor::tr("Marker"));
        const qint64 to = std::max<qint64>(0, qint64(std::lround(frameAt(at.x()))));
        editor->drag([&](Project &, Sequence &s) {
            for (Marker &marker : s.markers)
                if (marker.id == m_grabbed.id)
                    marker.frame = to;
        });
        say(editor->timecodeOf(to), at);
        break;
    }
    case Doing::CaptionMove: {
        if (!editor->dragging())
            editor->beginDrag(Editor::tr("Caption"));
        const qint64 to = std::max<qint64>(0, snap(m_from + qint64(std::lround(frameAt(at.x()) - frameAt(m_pressed.x()))), {}));
        const QString edge = m_grabbed.part == Part::CaptionStart ? QStringLiteral("start")
                             : m_grabbed.part == Part::CaptionEnd ? QStringLiteral("end") : QStringLiteral("move");
        editor->drag([&](Project &, Sequence &s) { Editor::timeCaption(s, m_grabbed.id, edge, to); });
        say(editor->timecodeOf(to), at);
        break;
    }
    case Doing::Edge:
        break;
    }
    QQuickPaintedItem::update();
}

void TimelineItem::finish(bool keep)
{
    Editor *editor = Editor::instance();
    if (editor->dragging())
        editor->endDrag(keep);
    m_doing = Doing::Nothing;
    m_started = false;
    m_snapped = -1;
    m_scroller.stop();
    say({}, {});
    QQuickPaintedItem::update();
}

void TimelineItem::mouseReleaseEvent(QMouseEvent *event)
{
    Editor *editor = Editor::instance();
    /* A click on one of several chosen clips chooses that one. */
    if (m_doing == Doing::Move && !m_started && m_wasSelected && !(event->modifiers() & Qt::ShiftModifier) && m_grabbed.id &&
        editor->tool() == QLatin1String("select"))
        editor->select(event->modifiers() & Qt::AltModifier ? edit::Ids{m_grabbed.id} : editor->together({m_grabbed.id}));
    finish(true);
    setCursorFor(hitAt(event->position()), event->modifiers());
}

void TimelineItem::mouseUngrabEvent()
{
    if (m_doing != Doing::Nothing)
        finish(false);
}

void TimelineItem::mouseDoubleClickEvent(QMouseEvent *event)
{
    const Hit hit = hitAt(event->position());
    Editor *editor = Editor::instance();
    if (hit.part == Part::Marker) {
        emit markerOpened(hit.id);
        return;
    }
    if (hit.part == Part::Caption || hit.part == Part::CaptionStart || hit.part == Part::CaptionEnd) {
        finish(false);
        emit captionOpened(hit.id);
        return;
    }
    /* Its second press began to move the clip. */
    m_doing = Doing::Nothing;
    if (hit.part == Part::Body || hit.part == Part::Volume)
        if (const Clip *clip = editor->active()->clip(hit.id))
            if (const MediaItem *item = editor->project().item(clip->media))
                emit clipOpened(item->id, QLatin1String(media_kind_id(item->kind)));
}

void TimelineItem::wheelEvent(QWheelEvent *event)
{
    const QPoint angle = event->angleDelta();
    if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) {
        const int by = angle.y() ? angle.y() : angle.x();
        zoomBy(std::pow(1.25, by / 120.0), event->position().x());
    } else if (angle.x() || (event->modifiers() & Qt::ShiftModifier) || m_height <= height() - rulerHeight() ||
               event->position().y() < rulerHeight()) {
        setOrigin(m_origin - (angle.x() ? angle.x() : angle.y()) / 120.0 * 90 / m_zoom);
    } else {
        setTop(m_top - angle.y() / 120.0 * 48);
    }
    event->accept();
}

/* ---- dropped on it ---- */

void TimelineItem::dragEnterEvent(QDragEnterEvent *event)
{
    const QMimeData *data = event->mimeData();
    Editor *editor = Editor::instance();
    m_dropMedia.clear();
    m_dropWhat.clear();
    m_dropFiles.clear();
    if (data->hasFormat(QStringLiteral("application/x-flux-media"))) {
        m_dropMedia = QString::fromUtf8(data->data(QStringLiteral("application/x-flux-media"))).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    } else if (data->hasFormat(QStringLiteral("application/x-flux-effect"))) {
        /* "video|audio effect|transition <id>" */
        m_dropWhat = QString::fromUtf8(data->data(QStringLiteral("application/x-flux-effect")));
        m_dropAudio = m_dropWhat.startsWith(QLatin1String("audio"));
    } else if (data->hasUrls()) {
        m_dropMedia = {QString()};
        /* What is in them is not known yet: by their names, and as five seconds. */
        static const QMimeDatabase types;
        for (const QUrl &url : data->urls()) {
            MediaItem item;
            const QString type = types.mimeTypeForFile(url.toLocalFile(), QMimeDatabase::MatchExtension).name();
            item.audio = type.startsWith(QLatin1String("audio/")) || type.startsWith(QLatin1String("video/"));
            item.video = !type.startsWith(QLatin1String("audio/"));
            item.name = url.fileName();
            m_dropFiles.append(item);
        }
    } else {
        event->ignore();
        return;
    }
    m_dropping = true;
    event->acceptProposedAction();
}

void TimelineItem::dragMoveEvent(QDragMoveEvent *event)
{
    const QPointF at = event->position();
    const Sequence *s = Editor::instance()->active();
    const Hit hit = hitAt(at);
    m_dropTrack = 0;
    m_falling.clear();
    if (!m_dropWhat.isEmpty()) {
        if (hit.row >= 0 && m_rows[hit.row].video != m_dropAudio) {
            const Track &track = s->tracks[m_rows[hit.row].track];
            m_dropFrame = hit.frame;
            const bool transition = m_dropWhat.section(QLatin1Char(' '), 1, 1) == QLatin1String("transition");
            if (const Clip *clip = track.clipAt(hit.frame)) {
                m_dropTrack = track.id;
                m_dropFrame = !transition ? clip->start : hit.frame - clip->start < clip->length / 2 ? clip->start : clip->end();
            }
        }
        event->setAccepted(m_dropTrack != 0);
    } else {
        m_dropFrame = snap(std::max<qint64>(0, qint64(std::lround(frameAt(at.x())))), {});
        if (hit.row >= 0)
            m_dropTrack = m_rows[hit.row].id;
        else if (!m_rows.isEmpty())
            m_dropTrack = (at.y() < rulerHeight() + m_split - m_top ? m_rows.first() : m_rows.last()).id;
        event->setDropAction(Qt::CopyAction);
        event->accept();
        const bool insert = event->modifiers() & Qt::ControlModifier;
        m_falling = Editor::instance()->falling(m_dropMedia, m_dropFiles, m_dropTrack, m_dropFrame, insert);
        QStringList where;
        for (const Editor::Falling &part : std::as_const(m_falling))
            if (!where.contains(part.name))
                where.append(part.name);
        say((insert ? Editor::tr("Insert") : Editor::tr("Overwrite")) + (where.isEmpty() ? QString() : QStringLiteral(": ") + where.mid(0, 6).join(QStringLiteral(" + "))), at);
    }
    QQuickPaintedItem::update();
}

void TimelineItem::dragLeaveEvent(QDragLeaveEvent *)
{
    m_dropping = false;
    m_falling.clear();
    m_snapped = -1;
    say({}, {});
    QQuickPaintedItem::update();
}

void TimelineItem::dropEvent(QDropEvent *event)
{
    Editor *editor = Editor::instance();
    const bool insert = event->modifiers() & Qt::ControlModifier;
    if (!m_dropWhat.isEmpty() && m_dropTrack) {
        const QString what = m_dropWhat.section(QLatin1Char(' '), 1, 1), id = m_dropWhat.section(QLatin1Char(' '), 2);
        if (what == QLatin1String("transition")) {
            const qint64 track = m_dropTrack, at = m_dropFrame;
            qint64 made = 0;
            editor->change(Editor::tr("Add a transition"), [&](Project &project, Sequence &s) {
                made = edit::add_transition(project, s, track, at, id, std::max<qint64>(2, s.rate.frames(1)), 0, 2);
            });
            if (made)
                editor->selectTransition(made);
        } else if (const Clip *clip = editor->active()->track(m_dropTrack)->clipAt(m_dropFrame)) {
            /* On all the chosen ones, when it is one of them. */
            if (!editor->selection().contains(clip->id))
                editor->select(editor->together({clip->id}));
            editor->addEffect(id, m_dropAudio);
        }
    } else if (event->mimeData()->hasUrls() && !event->mimeData()->hasFormat(QStringLiteral("application/x-flux-media"))) {
        editor->importTo(event->mimeData()->urls(), m_dropTrack, m_dropFrame, insert);
    } else if (!m_dropMedia.isEmpty()) {
        editor->putMedia(m_dropMedia, m_dropTrack, m_dropFrame, insert);
    }
    event->acceptProposedAction();
    dragLeaveEvent(nullptr);
    forceActiveFocus(Qt::MouseFocusReason);
}

} // namespace flux::vision
