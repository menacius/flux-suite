#pragma once

#include <QApplication>
#include <QEvent>
#include <QPalette>
#include <QString>
#include <QWidget>

/* OBS styles its own docks through "OBSDock ..." theme selectors. Docks that a
 * plugin registers with the frontend's custom-dock call are plain QDockWidgets,
 * so those selectors never match them. These helpers mirror the relevant Yami
 * rules, deriving colors from the palette that the active OBS theme installs. */
namespace fxm::ui {

constexpr int kObsBorderRadius = 4;

inline QColor obs_shade(int dark_factor, int light_factor)
{
    const QColor base = QApplication::palette().color(QPalette::Base);
    return base.lightness() < 128 ? base.lighter(dark_factor)
                                  : base.darker(light_factor);
}

/* Counterparts of the theme's --border_color and hover outline. Neither one has
 * a QPalette role of its own. */
inline QColor obs_border_color() { return obs_shade(150, 118); }
inline QColor obs_hover_border_color() { return obs_shade(220, 150); }

/* Counterpart of "OBSDock QToolBar" and "OBSDock QToolBar QToolButton". */
inline QString obs_dock_toolbar_style()
{
    return QStringLiteral(
        "QToolBar{padding:1px;margin:0px;spacing:0px;border:none;"
        "border-top:1px solid %1;}"
        "QToolBar QToolButton{background:transparent;border:1px solid transparent;"
        "border-radius:%3px;margin:1px;margin-top:2px;padding:4px;}"
        "QToolBar QToolButton:hover,QToolBar QToolButton:focus{border-color:%2;}"
        "QToolBar QToolButton:pressed{background:palette(mid);}"
        "QToolBar QToolButton:disabled{background:transparent;}"
        "QToolBar QToolButton:checked{background:palette(highlight);"
        "color:palette(highlighted-text);border-color:%2;}")
        .arg(obs_border_color().name(), obs_hover_border_color().name())
        .arg(kObsBorderRadius);
}

/* A bordered box for grouped controls inside a dock or dialog. */
inline QString obs_panel_style(const QString &selector)
{
    return QStringLiteral("%1{border:1px solid %2;border-radius:%3px;}")
        .arg(selector, obs_border_color().name())
        .arg(kObsBorderRadius);
}

/* Applies a palette-derived style sheet and rebuilds it on theme changes. */
class ObsThemedStyle final : public QObject {
public:
    using Builder = QString (*)(const QString &selector);

    static void install(QWidget *widget, Builder builder)
    {
        auto *style = new ObsThemedStyle(widget, builder);
        widget->installEventFilter(style);
        style->apply();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange ||
            event->type() == QEvent::ApplicationPaletteChange)
            apply();
        return QObject::eventFilter(watched, event);
    }

private:
    ObsThemedStyle(QWidget *widget, Builder builder)
        : QObject(widget), widget_(widget), builder_(builder) {}

    void apply()
    {
        const QString style = builder_(QLatin1Char('#') + widget_->objectName());
        if (widget_->styleSheet() != style)
            widget_->setStyleSheet(style);
    }

    QWidget *widget_;
    Builder builder_;
};

/* Counterpart of "OBSDock > QWidget": the framed body below the dock title.
 * The widget needs an object name before this is called. */
inline void apply_obs_dock_body_style(QWidget *body)
{
    body->setAttribute(Qt::WA_StyledBackground, true);
    ObsThemedStyle::install(body, [](const QString &selector) {
        return QStringLiteral(
            "%1{background:palette(base);border:1px solid %2;border-top:none;"
            "border-bottom-left-radius:%3px;border-bottom-right-radius:%3px;}")
            .arg(selector, obs_border_color().name())
            .arg(kObsBorderRadius);
    });
}

} // namespace fxm::ui
