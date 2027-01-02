#pragma once

/* The timeline: the ruler and the tracks with their clips, and the tools that
 * work on them. What moves while it plays (the playhead) is drawn over it by
 * QML, so that this is painted only when something changed. */

#include "editor.h"

#include <optional>
#include <QQuickPaintedItem>

namespace flux::vision {

class TimelineItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TimelineView)
    /* Pixels in a frame, the first frame shown, and how far down. */
    Q_PROPERTY(double zoom READ zoom WRITE setZoom NOTIFY viewChanged)
    Q_PROPERTY(double origin READ origin WRITE setOrigin NOTIFY viewChanged)
    Q_PROPERTY(double scrollY READ top WRITE setTop NOTIFY viewChanged)
    /* Frames there are to scroll through, and pixels of tracks. */
    Q_PROPERTY(double span READ span NOTIFY viewChanged)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY rowsChanged)
    Q_PROPERTY(double playheadX READ playheadX NOTIFY playheadChanged)
    /* [{ id, y, height }] from the top, y without the scrolling. */
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(int rulerHeight READ rulerHeight NOTIFY viewChanged) /* and the captions' band */
    /* What the pointer is doing, to say it beside it. */
    Q_PROPERTY(QString hint READ hint NOTIFY hintChanged)
    Q_PROPERTY(QPointF hintAt READ hintAt NOTIFY hintChanged)
    /* Where the razor would cut: its x, and [{ y, height }] of the clips, y
     * without the scrolling. */
    Q_PROPERTY(double razorX READ razorX NOTIFY razorChanged)
    Q_PROPERTY(QVariantList razorCuts READ razorCuts NOTIFY razorChanged)

public:
    explicit TimelineItem(QQuickItem *parent = nullptr);

    void paint(QPainter *painter) override;

    double zoom() const { return m_zoom; }
    void setZoom(double zoom);
    double origin() const { return m_origin; }
    void setOrigin(double origin);
    double top() const { return m_top; }
    void setTop(double top);
    double span() const;
    double contentHeight() const { return m_height; }
    double playheadX() const;
    QVariantList rows() const;
    int rulerHeight() const;
    QString hint() const { return m_hint; }
    QPointF hintAt() const { return m_hintAt; }
    double razorX() const { return xOf(double(m_razorAt)); }
    QVariantList razorCuts() const { return m_razorCuts; }

    Q_INVOKABLE void zoomBy(double factor, double x = -1);
    Q_INVOKABLE void fit();
    /* [{ id, name, color }] */
    Q_INVOKABLE static QVariantList labels();
    Q_INVOKABLE static QColor labelColor(const QString &label, const QString &kind);

signals:
    void viewChanged();
    void rowsChanged();
    void playheadChanged();
    void hintChanged();
    void razorChanged();
    /* what: "clip", "transition", "marker", "caption", "empty", "ruler". */
    void menuRequested(const QString &what, qint64 id, double x, double y);
    void clipOpened(const QString &media, const QString &kind);
    void markerOpened(qint64 id);
    void captionOpened(qint64 id);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Row {
        qint64 id = 0;
        int track = 0; /* its place in the sequence */
        bool video = true;
        double y = 0, height = 0;
    };
    enum class Part { None, Ruler, Marker, Body, Start, End, FadeIn, FadeOut, Transition, TransitionStart, TransitionEnd, Volume, Gap, Caption, CaptionStart, CaptionEnd };
    struct Hit {
        Part part = Part::None;
        qint64 id = 0;
        int row = -1;
        qint64 frame = 0;
    };
    enum class Doing { Nothing, Scrub, Move, Trim, Slip, Slide, Stretch, Fade, Marquee, Resize, Volume, MarkerMove, CaptionMove, Pan, Edge };

    void layout();
    void moved();
    double xOf(double frame) const { return (frame - m_origin) * m_zoom; }
    double frameAt(double x) const { return m_origin + x / m_zoom; }
    Hit hitAt(QPointF at) const;
    void setCursorFor(const Hit &hit, Qt::KeyboardModifiers modifiers);
    void update(QPointF at, Qt::KeyboardModifiers modifiers);
    /* The nearest place to snap to; m_snapped is it, or -1. */
    qint64 snap(qint64 frame, const edit::Ids &leaveOut);
    qint64 snapMove(qint64 by);
    void say(const QString &text, QPointF at);
    /* What a click of the razor there cuts. */
    struct Razor {
        qint64 frame = 0;
        edit::Ids clips;
    };
    std::optional<Razor> razorAt(const Hit &hit, QPointF at, Qt::KeyboardModifiers modifiers);
    void showRazor();
    void finish(bool keep);
    double volumeY(const Clip &clip, double time, const Row &row) const;

    /* Where the button of a fade is, in the rows; none where there is no room
     * or the cut has a transition. */
    std::optional<QPointF> fadeAt(const Track &track, const Row &row, const Clip &clip, edit::Edge edge) const;
    void paintFades(QPainter &p, const Track &track, const Row &row, const Clip &clip);
    void paintClip(QPainter &p, const Track &track, const Row &row, const Clip &clip);
    void paintWave(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box);
    void paintFilm(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box);
    void paintParts(QPainter &p, const Clip &clip, const MediaItem &item, const QRectF &box);
    void paintRuler(QPainter &p, const Sequence &sequence);
    void paintCaptions(QPainter &p, const Sequence &sequence);

    QList<Row> m_rows;
    double m_height = 0, m_split = 0;
    /* What the clips show: pictures all along (empty), at the "ends", or "none"; waves. */
    QString m_film;
    bool m_waves = true;
    double m_zoom = 4, m_origin = 0, m_top = 0;

    Doing m_doing = Doing::Nothing;
    QPointF m_pressed, m_last;
    Hit m_grabbed;
    qint64 m_hovered = 0; /* the clip under the pointer */
    std::optional<QPointF> m_pointer; /* over it, with no button */
    Qt::KeyboardModifiers m_pointerKeys;
    qint64 m_razorAt = 0;
    QVariantList m_razorCuts;
    bool m_started = false; /* the pointer went far enough */
    edit::Ids m_moving;
    edit::Edge m_edge = edit::Edge::Start;
    edit::Trim m_trim = edit::Trim::Normal;
    qint64 m_from = 0;
    double m_curveFrom = 0;
    double m_panFrom = 0, m_topFrom = 0;
    edit::Ids m_before; /* chosen before a marquee */
    bool m_wasSelected = false;
    qint64 m_snapped = -1;
    QTimer m_scroller;

    /* Dragged over it. */
    bool m_dropping = false;
    QStringList m_dropMedia;
    QString m_dropWhat; /* an effect or a transition */
    bool m_dropAudio = false;
    qint64 m_dropFrame = 0, m_dropTrack = 0;
    QList<MediaItem> m_dropFiles; /* from outside */
    QList<Editor::Falling> m_falling;

    QString m_hint;
    QPointF m_hintAt;
};

} // namespace flux::vision
