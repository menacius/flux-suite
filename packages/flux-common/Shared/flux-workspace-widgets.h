#pragma once

/* The parts of a main window that Flux Motion and Flux Encoder share with the
 * look of Flux Broadcaster and Flux Vision: the header, the docks as rounded
 * panels on a dark gutter, and the window of settings with its pages at the
 * side. See flux-workspace-style.h. */

#include "flux-workspace-style.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDockWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

namespace flux::workspace {

inline QLabel *make_label(const QString &text, const char *role, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("fluxRole", QString::fromLatin1(role));
    return label;
}

inline QFrame *make_rule(QWidget *parent, bool vertical = false)
{
    auto *rule = new QFrame(parent);
    rule->setProperty("fluxRole", QStringLiteral("rule"));
    if (vertical)
        rule->setFixedSize(1, 24);
    else
        rule->setFixedHeight(1);
    return rule;
}

/* A button that is its icon. */
inline QToolButton *make_icon_button(const QIcon &icon, const QString &tip, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setProperty("fluxRole", QStringLiteral("icon"));
    button->setIcon(icon);
    button->setIconSize(QSize(16, 16));
    button->setFixedSize(28, 28);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

/* An icon with the picture of the chosen tab in another colour. */
inline QIcon tab_icon(const QIcon &normal, const QIcon &chosen)
{
    QIcon icon;
    for (const double ratio : {1.0, 1.5, 2.0}) {
        icon.addPixmap(normal.pixmap(QSize(16, 16), ratio), QIcon::Normal, QIcon::Off);
        icon.addPixmap(chosen.pixmap(QSize(16, 16), ratio), QIcon::Normal, QIcon::On);
    }
    return icon;
}

/* What is open, in the header: a small caption over its name; pressing it
 * opens its menu. */
class HeaderChip final : public QAbstractButton {
public:
    HeaderChip(const QIcon &icon, const QString &caption, QWidget *parent) : QAbstractButton(parent), caption_(caption)
    {
        setIcon(icon);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setFixedHeight(34);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    }
    void setValue(const QString &value)
    {
        if (value_ == value)
            return;
        value_ = value;
        setAccessibleName(caption_ + QStringLiteral(": ") + value);
        updateGeometry();
        update();
    }
    void setMenu(QMenu *menu)
    {
        menu_ = menu;
        connect(this, &QAbstractButton::clicked, menu, [this]() {
            if (menu_)
                menu_->popup(mapToGlobal(QPoint(0, height() + 4)));
        });
    }
    QSize sizeHint() const override
    {
        const int text = std::min(220, std::max(QFontMetrics(small()).horizontalAdvance(caption_.toUpper()),
                                                QFontMetrics(strong()).horizontalAdvance(value_)) + 2);
        return QSize(12 + 18 + 8 + text + 8 + 10 + 10, 34);
    }
    QSize minimumSizeHint() const override { return QSize(90, 34); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette colors = palette();
        const bool lit = underMouse() || (menu_ && menu_->isVisible());
        painter.setPen(colors.color(lit ? QPalette::Light : QPalette::Mid));
        painter.setBrush(lit ? colors.color(QPalette::Button).lighter(125) : colors.color(QPalette::Base));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
        icon().paint(&painter, QRect(12, height() / 2 - 9, 18, 18));
        const QRect text(38, 3, width() - 38 - 26, height() - 6);
        painter.setFont(small());
        painter.setPen(colors.color(QPalette::PlaceholderText));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignTop, caption_.toUpper());
        painter.setFont(strong());
        painter.setPen(colors.color(QPalette::ToolTipText));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignBottom,
                         QFontMetrics(strong()).elidedText(value_, Qt::ElideMiddle, text.width()));
        draw_arrow(painter, QPointF(width() - 15, height() / 2.0), true, colors.color(QPalette::PlaceholderText));
    }
    void enterEvent(QEnterEvent *event) override { update(); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { update(); QAbstractButton::leaveEvent(event); }

private:
    QFont small() const
    {
        QFont font = this->font();
        font.setPixelSize(9);
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        return font;
    }
    QFont strong() const
    {
        QFont font = this->font();
        font.setPixelSize(12);
        font.setWeight(QFont::DemiBold);
        return font;
    }
    QString caption_, value_;
    QPointer<QMenu> menu_;
};

/* The window's header: the program, what is open, its menus, and at the right
 * settings, the layout and the main action. */
class AppHeader final : public QWidget {
public:
    AppHeader(const QIcon &icon, const QString &name, QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("FluxAppHeader"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumWidth(0);
        row_ = new QHBoxLayout(this);
        row_->setContentsMargins(16, 0, 12, 1);
        row_->setSpacing(10);
        auto *picture = new QLabel(this);
        picture->setPixmap(icon.pixmap(QSize(28, 28), devicePixelRatioF()));
        picture->setFixedSize(28, 28);
        row_->addWidget(picture);
        row_->addWidget(make_label(name, "brand", this));
        row_->addStretch(1);
    }
    /* Beside the name, or at the right end. */
    template <typename Widget> Widget *addLeft(Widget *widget)
    {
        row_->insertWidget(2 + left_++, widget, 0, Qt::AlignVCenter);
        return widget;
    }
    template <typename Widget> Widget *addRight(Widget *widget)
    {
        row_->addWidget(widget, 0, Qt::AlignVCenter);
        return widget;
    }
    QPushButton *addButton(const QIcon &icon, const QString &text, const QString &tip, bool primary = false)
    {
        auto *button = new QPushButton(icon, text, this);
        button->setIconSize(QSize(18, 18));
        button->setFixedHeight(32);
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        if (primary)
            button->setProperty("fluxRole", QStringLiteral("primary"));
        return addRight(button);
    }
    /* With the gutter under it. */
    QSize sizeHint() const override { return QSize(QWidget::sizeHint().width(), 52 + kGap); }
    QSize minimumSizeHint() const override { return QSize(0, 52 + kGap); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        painter.fillRect(QRect(0, height() - 1, width(), 1), palette().color(QPalette::Mid));
    }

private:
    QHBoxLayout *row_;
    int left_ = 0;
};

/* The status bar, with the gutter over it. */
class FooterBar final : public QStatusBar {
public:
    explicit FooterBar(QWidget *parent) : QStatusBar(parent)
    {
        setSizeGripEnabled(false);
        setContentsMargins(8, 0, 8, 0);
    }
    QSize sizeHint() const override { return QSize(QStatusBar::sizeHint().width(), 26 + kGap); }
    QSize minimumSizeHint() const override { return QSize(0, 26 + kGap); }
};

/* A dock's edge: one line with round corners, over whatever the dock has. Only
 * the edge is a part of this widget, so what changes inside is not drawn twice. */
class PanelFrame final : public QWidget {
public:
    explicit PanelFrame(QWidget *panel) : QWidget(panel)
    {
        setObjectName(QStringLiteral("FluxPanelFrame"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        panel->installEventFilter(this);
        place();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::ChildAdded || event->type() == QEvent::Show)
            place();
        return QWidget::eventFilter(watched, event);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QColor line = palette().color(QPalette::Mid);
        painter.setPen(line);
        if (parentWidget()->isWindow()) {
            painter.drawRect(rect().adjusted(0, 0, -1, -1));
            return;
        }
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath outside;
        outside.addRect(QRectF(rect()));
        QPainterPath inside;
        inside.addRoundedRect(box, kRadius, kRadius);
        painter.fillPath(outside.subtracted(inside), palette().color(QPalette::Dark));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(box, kRadius, kRadius);
    }

private:
    void place()
    {
        const QRect area = parentWidget()->rect();
        if (geometry() != area || mask().isEmpty()) {
            setGeometry(area);
            QRegion edge(area);
            edge -= area.adjusted(1, 1, -1, -1);
            for (const QPoint &corner : {QPoint(0, 0), QPoint(area.width() - kRadius, 0), QPoint(0, area.height() - kRadius),
                                         QPoint(area.width() - kRadius, area.height() - kRadius)})
                edge += QRect(corner, QSize(kRadius, kRadius));
            setMask(edge);
        }
        raise();
        show();
    }
};

/* A dock's title, its buttons and the one that closes it. What the pointer
 * does on the title is left to QDockWidget: dragging and floating. */
class DockTitleBar final : public QWidget {
public:
    struct Texts {
        QString floating, close, tip;
    };

    DockTitleBar(QDockWidget *dock, const Texts &texts) : QWidget(dock), dock_(dock), texts_(texts)
    {
        setObjectName(QStringLiteral("FluxDockTitleBar"));
        setFixedHeight(35);
        setMinimumWidth(0);
        row_ = new QHBoxLayout(this);
        row_->setContentsMargins(12, 0, 6, 1);
        row_->setSpacing(2);
        row_->addStretch(1);
        close_ = make_icon_button(style()->standardIcon(QStyle::SP_DockWidgetCloseButton, nullptr, this), texts.close, this);
        connect(close_, &QToolButton::clicked, dock, &QDockWidget::close);
        row_->addWidget(close_);
        connect(dock, &QDockWidget::featuresChanged, this, [this]() { refresh(); });
        connect(dock, &QWidget::windowTitleChanged, this, [this]() { update(); });
        refresh();
    }
    static DockTitleBar *of(QDockWidget *dock) { return dock ? dynamic_cast<DockTitleBar *>(dock->titleBarWidget()) : nullptr; }
    /* Left of the close button, in the order they are added. */
    void add(QWidget *widget) { row_->insertWidget(row_->count() - 1, widget, 0, Qt::AlignVCenter); }
    void addSpace(int width) { row_->insertSpacing(row_->count() - 1, width); }
    /* "&&" is how a window's title writes an "&". */
    QString title() const { return dock_->windowTitle().replace(QLatin1String("&&"), QLatin1String("&")); }
    QSize sizeHint() const override { return QSize(80, 35); }
    QSize minimumSizeHint() const override { return QSize(24, 35); }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        refresh();
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        painter.fillRect(QRect(0, height() - 1, width(), 1), palette().color(QPalette::Mid));
        if (narrow()) {
            /* No room for a name: a grip. */
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(Qt::NoPen);
            painter.setBrush(palette().color(QPalette::Light));
            painter.drawRoundedRect(QRectF(width() / 2.0 - 10, height() / 2.0 - 2, 20, 3), 1.5, 1.5);
            return;
        }
        QFont font = this->font();
        font.setPixelSize(11);
        font.setWeight(QFont::Bold);
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        painter.setFont(font);
        painter.setPen(palette().color(QPalette::PlaceholderText));
        int right = width() - 8;
        for (const QObject *child : children())
            if (const auto *widget = qobject_cast<const QWidget *>(child); widget && !widget->isHidden())
                right = std::min(right, widget->geometry().left() - 6);
        const QRect text(12, 0, std::max(0, right - 12), height() - 1);
        painter.drawText(text, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         QFontMetrics(font).elidedText(title().toUpper(), Qt::ElideRight, text.width()));
    }
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        QMenu menu(this);
        QAction *floating = menu.addAction(texts_.floating);
        floating->setCheckable(true);
        floating->setChecked(dock_->isFloating());
        floating->setEnabled(dock_->features().testFlag(QDockWidget::DockWidgetFloatable));
        QAction *close = menu.addAction(texts_.close);
        close->setEnabled(dock_->features().testFlag(QDockWidget::DockWidgetClosable));
        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == floating)
            dock_->setFloating(floating->isChecked());
        else if (chosen == close)
            dock_->close();
    }

private:
    bool narrow() const { return width() < 110; }
    void refresh()
    {
        const auto features = dock_->features();
        close_->setVisible(features.testFlag(QDockWidget::DockWidgetClosable) && !narrow());
        QString tip = features.testFlag(QDockWidget::DockWidgetMovable) ? texts_.tip : QString();
        if (narrow())
            tip = tip.isEmpty() ? title() : title() + QLatin1Char('\n') + tip;
        setToolTip(tip);
        update();
    }

    QDockWidget *dock_;
    Texts texts_;
    QHBoxLayout *row_;
    QToolButton *close_;
};

/* Keeps the docks of a window as panels while they are moved about: their
 * titles, edges and tabs. Put the header and the status bar in the window
 * first; they reach its edges, and the docks stay clear of them. */
class DockChrome final : public QObject {
public:
    using IconOf = std::function<QIcon(const QDockWidget *)>;

    static DockChrome *install(QMainWindow *window, const DockTitleBar::Texts &texts, IconOf icon_of = {})
    {
        return new DockChrome(window, texts, std::move(icon_of));
    }
    /* For a window that is only docks: no second gap beside its empty centre. */
    void setEmptyCentre(bool empty)
    {
        empty_centre_ = empty;
        refresh();
    }
    static void dress(QDockWidget *dock, const DockTitleBar::Texts &texts)
    {
        if (!dock->titleBarWidget()) {
            /* The one it had before something else was in its place. */
            auto *bar = dock->findChild<QWidget *>(QStringLiteral("FluxDockTitleBar"), Qt::FindDirectChildrenOnly);
            dock->setTitleBarWidget(bar ? bar : new DockTitleBar(dock, texts));
            dock->titleBarWidget()->show();
        }
        if (!dock->findChild<QWidget *>(QStringLiteral("FluxPanelFrame"), Qt::FindDirectChildrenOnly))
            new PanelFrame(dock);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
            if (watched == window_->menuWidget() || watched == footer_)
                stretch(static_cast<QWidget *>(watched));
            schedule(0);
            break;
        case QEvent::LayoutRequest:
        case QEvent::Show:
        case QEvent::Hide:
            schedule(0);
            break;
        default: break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    DockChrome(QMainWindow *window, const DockTitleBar::Texts &texts, IconOf icon_of)
        : QObject(window), window_(window), texts_(texts), icon_of_(std::move(icon_of))
    {
        timer_.setSingleShot(true);
        connect(&timer_, &QTimer::timeout, this, [this]() { refresh(); });
        window_->setContentsMargins(kGap, 0, kGap, 0);
        window_->installEventFilter(this);
        if (window_->menuWidget())
            window_->menuWidget()->installEventFilter(this);
        footer_ = dynamic_cast<FooterBar *>(window_->findChild<QStatusBar *>(QString(), Qt::FindDirectChildrenOnly));
        if (footer_)
            footer_->installEventFilter(this);
        for (QDockWidget *dock : docks())
            dock->installEventFilter(this);
        refresh();
    }
    QList<QDockWidget *> docks() const { return window_->findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly); }

    /* To the window's edges: the margins are for the docks. */
    void stretch(QWidget *bar)
    {
        const int height = std::max(bar == footer_ ? 26 : 52, bar->minimumHeight());
        const QRect place(0, bar == footer_ ? window_->height() - height : 0, window_->width(), height);
        if (bar->geometry() != place)
            bar->setGeometry(place);
    }
    void schedule(int delay)
    {
        if (!timer_.isActive())
            timer_.start(delay);
    }
    void refresh()
    {
        if (empty_centre_) {
            bool left = false, right = false;
            for (QDockWidget *dock : docks())
                if (!dock->isHidden() && !dock->isFloating()) {
                    left |= window_->dockWidgetArea(dock) != Qt::RightDockWidgetArea;
                    right |= window_->dockWidgetArea(dock) == Qt::RightDockWidgetArea;
                }
            const QMargins margins(left || !right ? kGap : 0, 0, right || !left ? kGap : 0, 0);
            if (window_->contentsMargins() != margins)
                window_->setContentsMargins(margins);
        }
        /* A new title in the middle of a drag would end it. */
        if (QApplication::mouseButtons() != Qt::NoButton) {
            schedule(120);
            return;
        }
        for (QDockWidget *dock : docks())
            dress(dock, texts_);
        for (QTabBar *tabs : window_->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly)) {
            /* Full names with arrows to scroll, not "Program Propert...". */
            if (tabs->elideMode() != Qt::ElideNone)
                tabs->setElideMode(Qt::ElideNone);
            if (!tabs->usesScrollButtons())
                tabs->setUsesScrollButtons(true);
            if (tabs->expanding())
                tabs->setExpanding(false);
            if (tabs->drawBase())
                tabs->setDrawBase(false);
            for (int index = 0; icon_of_ && index < tabs->count(); ++index) {
                /* QMainWindow keeps which dock a tab is as its data. */
                const auto id = qvariant_cast<quintptr>(tabs->tabData(index));
                for (QDockWidget *dock : docks())
                    if (reinterpret_cast<quintptr>(dock) == id && tabs->tabIcon(index).isNull())
                        tabs->setTabIcon(index, icon_of_(dock));
            }
        }
    }

    QMainWindow *window_;
    QPointer<FooterBar> footer_;
    DockTitleBar::Texts texts_;
    IconOf icon_of_;
    bool empty_centre_ = false;
    QTimer timer_;
};

/* A window of settings: its pages at the side, the chosen one at the right,
 * and a bar with Close under them. What changes is kept at once. */
class SettingsWindow : public QDialog {
public:
    SettingsWindow(const QString &heading, const QString &close, QWidget *parent) : QDialog(parent)
    {
        setObjectName(QStringLiteral("FluxSettingsWindow"));
        setModal(false);
        resize(820, 700);
        setMinimumSize(640, 480);
        auto *all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        auto *middle = new QHBoxLayout;
        middle->setSpacing(0);
        auto *side = new QWidget(this);
        side->setObjectName(QStringLiteral("FluxSettingsSide"));
        side->setAttribute(Qt::WA_StyledBackground, true);
        side->setFixedWidth(200);
        auto *side_layout = new QVBoxLayout(side);
        side_layout->setContentsMargins(8, 14, 8, 8);
        side_layout->setSpacing(10);
        QLabel *name = make_label(heading, "brand", side);
        name->setContentsMargins(8, 0, 0, 0);
        side_layout->addWidget(name);
        list_ = new QListWidget(side);
        list_->setObjectName(QStringLiteral("FluxSettingsPages"));
        list_->setIconSize(QSize(16, 16));
        list_->setFrameShape(QFrame::NoFrame);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        side_layout->addWidget(list_, 1);
        middle->addWidget(side);
        auto *rule = make_rule(this);
        rule->setMinimumHeight(0);
        rule->setMaximumHeight(QWIDGETSIZE_MAX);
        rule->setFixedWidth(1);
        middle->addWidget(rule);
        pages_ = new QStackedWidget(this);
        middle->addWidget(pages_, 1);
        all->addLayout(middle, 1);
        all->addWidget(make_rule(this));
        footer_ = new QHBoxLayout;
        footer_->setContentsMargins(10, 10, 10, 10);
        footer_->setSpacing(8);
        footer_->addStretch(1);
        auto *done = new QPushButton(close, this);
        done->setFixedHeight(32);
        done->setAutoDefault(false);
        connect(done, &QPushButton::clicked, this, &QDialog::close);
        footer_->addWidget(done);
        all->addLayout(footer_);
        connect(list_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    }

    /* A page, and where its settings go. */
    QVBoxLayout *addPage(const QIcon &icon, const QString &name, const QString &about = QString())
    {
        auto *item = new QListWidgetItem(icon, name, list_);
        item->setSizeHint(QSize(0, 36));
        auto *scroll = new QScrollArea(pages_);
        scroll->setProperty("fluxRole", QStringLiteral("page"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *page = new QWidget(scroll);
        auto *layout = new QVBoxLayout(page);
        layout->setContentsMargins(20, 20, 20, 20);
        layout->setSpacing(12);
        layout->addWidget(make_label(name, "title", page));
        if (!about.isEmpty())
            add_hint(layout, about);
        scroll->setWidget(page);
        pages_->addWidget(scroll);
        if (list_->count() == 1)
            list_->setCurrentRow(0);
        return layout;
    }
    void showPage(int index) { list_->setCurrentRow(index); }
    int pageCount() const { return list_->count(); }

    static QLabel *add_hint(QBoxLayout *layout, const QString &text)
    {
        QLabel *label = make_label(text, "hint", layout->parentWidget());
        label->setWordWrap(true);
        layout->addWidget(label);
        return label;
    }
    /* A new part of the page. */
    static QLabel *add_heading(QBoxLayout *layout, const QString &text)
    {
        layout->addSpacing(4);
        layout->addWidget(make_rule(layout->parentWidget()));
        layout->addSpacing(2);
        QLabel *label = make_label(text.toUpper(), "heading", layout->parentWidget());
        layout->addWidget(label);
        return label;
    }
    /* A switch, and under it what it does, clear of the switch itself. */
    static void add_switch(QBoxLayout *layout, QWidget *control, const QString &hint = QString())
    {
        auto *row = new QVBoxLayout;
        row->setSpacing(2);
        row->addWidget(control);
        if (!hint.isEmpty()) {
            QLabel *label = make_label(hint, "hint", layout->parentWidget());
            label->setWordWrap(true);
            label->setContentsMargins(0, 0, kSwitchWidth + 12, 0);
            row->addWidget(label);
        }
        layout->addLayout(row);
    }
    /* What is set at the left, the field at the right. */
    static QLabel *add_field(QBoxLayout *layout, const QString &text, QWidget *field, const QString &hint = QString(),
                             int width = 200)
    {
        auto *row = new QHBoxLayout;
        row->setSpacing(12);
        auto *label = new QLabel(text, layout->parentWidget());
        label->setWordWrap(true);
        row->addWidget(label, 1);
        if (width > 0)
            field->setFixedWidth(width);
        row->addWidget(field);
        layout->addLayout(row);
        if (!hint.isEmpty())
            add_hint(layout, hint);
        return label;
    }
    /* A field that takes the whole width, under its name. */
    static void add_wide(QBoxLayout *layout, const QString &text, QWidget *field, const QString &hint = QString())
    {
        auto *column = new QVBoxLayout;
        column->setSpacing(6);
        column->addWidget(new QLabel(text, layout->parentWidget()));
        column->addWidget(field);
        layout->addLayout(column);
        if (!hint.isEmpty())
            add_hint(layout, hint);
    }

private:
    QListWidget *list_;
    QStackedWidget *pages_;
    QHBoxLayout *footer_;
};

} // namespace flux::workspace
