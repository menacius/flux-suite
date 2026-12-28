#pragma once
// Shared Flux splash / About card. Header-only; needs Qt Widgets + Svg.
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QEventLoop>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSplashScreen>
#include <QSvgRenderer>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace flux::brand {

struct CardSpec {
    QString product;        // "Flux Motion"
    QString tagline;        // one line
    QString version;        // "v.0.8.45-alpha"
    QString build;          // "Development Version 501" (may be empty)
    QString copyright;      // "© 2026 OMNIATV. All rights reserved."
    QString iconPath;       // :/… svg of the app icon
    QColor accent;
    QString aboutTitle;     // localized "About %1"; the app fills it
    QStringList family;     // other products shown as chips (About only)
    int familyActive = -1;
};

constexpr QSize kCardSize{720, 340};

inline QFont cardFont(int px, QFont::Weight w, qreal spacing = 100)
{
    QFont f = QApplication::font();
    f.setPixelSize(px);
    f.setWeight(w);
    f.setLetterSpacing(QFont::PercentageSpacing, spacing);
    return f;
}

inline void drawCardBackground(QPainter &p, const QRectF &r, const QColor &accent)
{
    QPainterPath card;
    card.addRoundedRect(r, 22, 22);
    p.setClipPath(card);

    QLinearGradient base(r.topLeft(), r.bottomLeft());
    base.setColorAt(0, QColor("#1b1b24"));
    base.setColorAt(1, QColor("#0c0c11"));
    p.fillPath(card, base);

    QColor glow = accent;
    glow.setAlpha(70);
    QRadialGradient g(r.left() + 120, r.top() - 20, 420);
    g.setColorAt(0, glow);
    glow.setAlpha(0);
    g.setColorAt(1, glow);
    p.fillRect(r, g);

    // Oversized brand motif: the three bars, cropped by the right edge.
    QColor motif = accent;
    motif.setAlpha(34);
    QLinearGradient mg(r.right() - 330, 0, r.right(), 0);
    QColor m0 = motif; m0.setAlpha(0);
    mg.setColorAt(0, m0);
    mg.setColorAt(1, motif);
    p.setPen(Qt::NoPen);
    p.setBrush(mg);
    const qreal h = 54, x = r.right() - 330;
    p.drawRoundedRect(QRectF(x, r.top() + 62, 380, h), h / 2, h / 2);
    p.drawRoundedRect(QRectF(x + 70, r.top() + 138, 310, h), h / 2, h / 2);
    p.drawRoundedRect(QRectF(x + 160, r.top() + 214, 220, h), h / 2, h / 2);

    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 30), 1));
    p.drawPath(card);
}

inline void drawCardIdentity(QPainter &p, const QRectF &r, const CardSpec &s)
{
    const qreal left = r.left() + 48;
    QSvgRenderer icon(s.iconPath);
    icon.render(&p, QRectF(left - 6, r.top() + 44, 84, 84));

    p.setPen(QColor("#f5f4f9"));
    p.setFont(cardFont(38, QFont::Bold, 98));
    p.drawText(QPointF(left, r.top() + 178), s.product);

    p.setPen(QColor(245, 244, 249, 150));
    p.setFont(cardFont(15, QFont::Normal));
    p.drawText(QPointF(left, r.top() + 206), s.tagline);

    // Version pill.
    QFont pf = cardFont(12, QFont::Medium, 104);
    p.setFont(pf);
    const QString text = s.build.isEmpty() ? s.version : s.version + "  ·  " + s.build;
    const qreal w = QFontMetricsF(pf).horizontalAdvance(text) + 24;
    QRectF pill(left, r.top() + 224, w, 26);
    QColor fill = s.accent; fill.setAlpha(42);
    p.setPen(QPen(QColor(s.accent.lighter(135).red(), s.accent.lighter(135).green(),
                         s.accent.lighter(135).blue(), 130), 1));
    p.setBrush(fill);
    p.drawRoundedRect(pill, 13, 13);
    p.setPen(QColor("#ece9ff"));
    p.drawText(pill, Qt::AlignCenter, text);
}

// Splash: thin progress rail + status across the bottom.
inline void paintSplash(QPainter &p, const QRectF &r, const CardSpec &s, int percent,
                        bool determinate, const QString &status, qreal sweep)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    drawCardBackground(p, r, s.accent);
    drawCardIdentity(p, r, s);

    const qreal x = r.left() + 48, w = r.width() - 96, y = r.bottom() - 44;
    p.setPen(QColor(255, 255, 255, 175));
    p.setFont(cardFont(12, QFont::Normal));
    p.drawText(QRectF(x, y - 26, w - 60, 18), Qt::AlignLeft | Qt::AlignVCenter,
               p.fontMetrics().elidedText(status, Qt::ElideRight, int(w - 60)));
    if (determinate) {
        p.setPen(QColor(255, 255, 255, 215));
        p.drawText(QRectF(x + w - 56, y - 26, 56, 18), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(percent) + "%");
    }
    QRectF rail(x, y, w, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 28));
    p.drawRoundedRect(rail, 2, 2);
    QLinearGradient fg(rail.left(), 0, rail.right(), 0);
    fg.setColorAt(0, s.accent.lighter(125));
    fg.setColorAt(1, s.accent);
    p.setBrush(fg);
    if (determinate) {
        p.drawRoundedRect(QRectF(x, y, w * std::clamp(percent, 0, 100) / 100.0, 4), 2, 2);
    } else {
        const qreal seg = w * 0.28, pos = (w + seg) * sweep - seg;
        p.save();
        p.setClipRect(rail);
        p.drawRoundedRect(QRectF(x + pos, y, seg, 4), 2, 2);
        p.restore();
    }
}

// About: identity + family chips + footer.
inline void paintAbout(QPainter &p, const QRectF &r, const CardSpec &s)
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    drawCardBackground(p, r, s.accent);
    drawCardIdentity(p, r, s);

    const qreal x = r.left() + 48, w = r.width() - 96;
    const qreal fy = r.bottom() - 52;
    p.setPen(QPen(QColor(255, 255, 255, 26), 1));
    p.drawLine(QPointF(x, fy), QPointF(x + w, fy));

    p.setPen(QColor(255, 255, 255, 120));
    p.setFont(cardFont(11, QFont::Normal, 102));
    p.drawText(QRectF(x, fy + 8, w * 0.7, 36), Qt::AlignLeft | Qt::AlignVCenter, s.copyright);
    p.drawText(QRectF(x + w * 0.6, fy + 8, w * 0.4, 36), Qt::AlignRight | Qt::AlignVCenter,
               QObject::tr("Click to close"));
}

class AboutWidget final : public QWidget {
public:
    AboutWidget(CardSpec spec, QWidget *parent = nullptr) : QWidget(parent), spec_(std::move(spec))
    {
        setFixedSize(kCardSize);
        setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paintAbout(p, QRectF(rect()).adjusted(.5, .5, -.5, -.5), spec_);
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && window())
            window()->close();
    }
private:
    CardSpec spec_;
};

inline void showAbout(QWidget *parent, const CardSpec &spec, const QIcon &icon = {})
{
    QDialog dialog(parent);
    dialog.setWindowIcon(icon);
    dialog.setWindowTitle((spec.aboutTitle.isEmpty() ? QStringLiteral("About %1") : spec.aboutTitle)
                              .arg(spec.product));
    dialog.setModal(true);
    dialog.setWindowFlags(dialog.windowFlags() | Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setFixedSize(kCardSize);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new AboutWidget(spec, &dialog));
    dialog.exec();
}

// Drop-in QSplashScreen replacement (finish()/show()/close() keep working).
class SplashScreen : public QSplashScreen {
public:
    explicit SplashScreen(CardSpec spec)
        : QSplashScreen(transparentPixmap(), Qt::WindowStaysOnTopHint), spec_(std::move(spec))
    {
        setAttribute(Qt::WA_TranslucentBackground);
        status_ = QObject::tr("Starting…");
        timer_.setInterval(16);
        QObject::connect(&timer_, &QTimer::timeout, [this] {
            sweep_ += 0.012; if (sweep_ > 1) sweep_ = 0; update();
        });
    }
    void setProgress(int percent, const QString &status)
    {
        determinate_ = true; percent_ = percent; status_ = status; timer_.stop(); refresh();
    }
    void setIndeterminate(const QString &status)
    {
        determinate_ = false; status_ = status; if (!timer_.isActive()) timer_.start(); refresh();
    }
    // For hosts that do not already pump events while reporting progress.
    void setPumpEvents(bool pump) { pumpEvents_ = pump; }
    void snapshotState(int percent, bool determinate, const QString &status, qreal sweep)
    {
        percent_ = percent; determinate_ = determinate; status_ = status; sweep_ = sweep;
    }
protected:
    /* QSplashScreen waits on Show for its window to be exposed, which it
     * cannot be before it is shown: a second lost at every start. The first
     * setProgress paints it. */
    bool event(QEvent *e) override
    {
        return e->type() == QEvent::Show ? QWidget::event(e) : QSplashScreen::event(e);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paintSplash(p, QRectF(rect()).adjusted(.5, .5, -.5, -.5), spec_, percent_, determinate_,
                    status_, sweep_);
    }
private:
    static QPixmap transparentPixmap()
    {
        QPixmap px(kCardSize);
        px.fill(Qt::transparent);
        return px;
    }
    void refresh()
    {
        repaint();
        if (pumpEvents_)
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    CardSpec spec_;
    QString status_;
    int percent_ = 0;
    bool determinate_ = true;
    bool pumpEvents_ = false;
    qreal sweep_ = 0;
    QTimer timer_;
};

} // namespace flux::brand
