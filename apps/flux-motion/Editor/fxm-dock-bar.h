#pragma once

#include "title-assets.h"

#include <QApplication>
#include <QIcon>
#include <QPalette>
#include <QSizePolicy>
#include <QToolBar>
#include <QToolButton>
#include <QWidget>

/* The one footer button bar used by every dock panel. Item actions sit on the
 * left (new, duplicate, rename/edit, delete); transfer actions (import, export,
 * apply/insert, options) sit on the right of the stretch. */
namespace fxm::ui {

constexpr int kDockBarButtonWidth = 28;
constexpr int kDockBarButtonHeight = 26;
constexpr int kDockBarIconExtent = 16;

/* Themed icon with an explicit disabled rendering: the style's generated one
 * barely dims a light monochrome glyph. */
inline QIcon stateful_icon(const char *file_name)
{
    const QColor disabled = QApplication::palette().color(QPalette::Disabled,
                                                          QPalette::ButtonText);
    QIcon icon = fxm_icon(file_name);
    const QIcon dimmed = fxm_icon(file_name, disabled);
    for (int size : {16, 20, 24, 28, 32, 36, 40, 48, 64})
        icon.addPixmap(dimmed.pixmap(QSize(size, size), 1.0), QIcon::Disabled);
    return icon;
}

inline QToolBar *make_dock_bar(QWidget *parent)
{
    auto *bar = new QToolBar(parent);
    /* The central theme styles the bar through this name. */
    bar->setObjectName(QStringLiteral("FluxMotionDockToolbar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(kDockBarIconExtent, kDockBarIconExtent));
    bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return bar;
}

/* Gives a button the shared metrics and puts it on the bar. */
inline QToolButton *add_dock_bar_button(QToolBar *bar, QToolButton *button,
                                        const char *icon_name,
                                        const QString &tooltip)
{
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setIcon(stateful_icon(icon_name));
    button->setIconSize(QSize(kDockBarIconExtent, kDockBarIconExtent));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedSize(kDockBarButtonWidth, kDockBarButtonHeight);
    bar->addWidget(button);
    return button;
}

inline QToolButton *add_dock_bar_button(QToolBar *bar, const char *icon_name,
                                        const QString &tooltip)
{
    return add_dock_bar_button(bar, new QToolButton(bar), icon_name, tooltip);
}

inline void add_dock_bar_stretch(QToolBar *bar)
{
    auto *spacer = new QWidget(bar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
}

} // namespace fxm::ui
