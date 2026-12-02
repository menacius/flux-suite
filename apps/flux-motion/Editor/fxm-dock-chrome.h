#pragma once

#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QEvent>
#include <QMainWindow>
#include <QMenu>
#include <QPainter>
#include <QTabBar>
#include <QTimer>
#include <QWidget>

namespace fxm::ui {

/* A tab already names a tabbed panel, so repeating the name in a title bar only
 * costs height. This grip replaces that bar. It leaves left-button events
 * unhandled, which keeps QDockWidget's own drag and double-click-to-float. */
class DockGrip final : public QWidget {
public:
    explicit DockGrip(QDockWidget *dock) : QWidget(dock), dock_(dock)
    {
        setObjectName(QStringLiteral("FxmDockGrip"));
        setCursor(Qt::OpenHandCursor);
        setToolTip(QObject::tr("Drag to move the panel. Double-click to float it. "
                               "Right-click for more."));
        setAttribute(Qt::WA_Hover, true);
    }

    QSize sizeHint() const override { return QSize(40, 9); }
    QSize minimumSizeHint() const override { return QSize(24, 9); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        QColor color = palette().color(QPalette::WindowText);
        color.setAlpha(underMouse() ? 150 : 55);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(width() / 2.0 - 14.0, height() / 2.0 - 1.5, 28.0, 3.0),
                                1.5, 1.5);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        const auto features = dock_->features();
        QMenu menu(this);
        QAction *float_action = menu.addAction(QObject::tr("Float panel"));
        float_action->setEnabled(features.testFlag(QDockWidget::DockWidgetFloatable));
        QAction *close_action = menu.addAction(QObject::tr("Close panel"));
        close_action->setEnabled(features.testFlag(QDockWidget::DockWidgetClosable));
        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == float_action)
            dock_->setFloating(true);
        else if (chosen == close_action)
            dock_->close();
    }

private:
    QDockWidget *dock_;
};

/* Keeps dock headers and dock tab bars consistent as the user rearranges the
 * workspace. Layout events are coalesced into one deferred pass. */
class DockChrome final : public QObject {
public:
    static void install(QMainWindow *window) { new DockChrome(window); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::LayoutRequest:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Move:
        case QEvent::Resize:
            schedule(0);
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    explicit DockChrome(QMainWindow *window) : QObject(window), window_(window)
    {
        timer_.setSingleShot(true);
        connect(&timer_, &QTimer::timeout, this, [this]() { refresh(); });
        window_->installEventFilter(this);
        for (QDockWidget *dock : docks())
            dock->installEventFilter(this);
        schedule(0);
    }

    QList<QDockWidget *> docks() const
    {
        return window_->findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly);
    }

    void schedule(int delay_ms)
    {
        if (!timer_.isActive())
            timer_.start(delay_ms);
    }

    void refresh()
    {
        /* Swapping a title bar in the middle of a dock drag would cancel it. */
        if (QApplication::mouseButtons() != Qt::NoButton) {
            schedule(120);
            return;
        }
        for (QDockWidget *dock : docks()) {
            const bool tabbed = !dock->isFloating() &&
                                !window_->tabifiedDockWidgets(dock).isEmpty();
            QWidget *bar = dock->titleBarWidget();
            const bool has_grip = bar && bar->objectName() == QStringLiteral("FxmDockGrip");
            if (tabbed && !bar) {
                QWidget *grip = dock->findChild<QWidget *>(QStringLiteral("FxmDockGrip"),
                                                           Qt::FindDirectChildrenOnly);
                if (!grip)
                    grip = new DockGrip(dock);
                dock->setTitleBarWidget(grip);
                grip->show();
            } else if (!tabbed && has_grip) {
                dock->setTitleBarWidget(nullptr);
                bar->hide();
            }
        }
        /* Full panel names with scroll arrows instead of "Program Propert...". */
        for (QTabBar *tabs : window_->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly)) {
            if (tabs->elideMode() != Qt::ElideNone)
                tabs->setElideMode(Qt::ElideNone);
            if (!tabs->usesScrollButtons())
                tabs->setUsesScrollButtons(true);
            if (tabs->expanding())
                tabs->setExpanding(false);
            if (tabs->drawBase())
                tabs->setDrawBase(false);
        }
    }

    QMainWindow *window_;
    QTimer timer_;
};

} // namespace fxm::ui
