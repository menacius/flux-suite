#include "editor-theme.h"
#include "title-assets.h"
#include "flux-theme-tokens.h"
#include "flux-workspace-style.h"

#include <QApplication>
#include <QPalette>
#include <QSettings>
#include <QStyleHints>

namespace {

/* The suite's style, with glyphs of the application's own set for what asks the
 * style for them. */
class FluxMotionStyle final : public flux::workspace::WorkspaceStyle {
public:
    FluxMotionStyle() : WorkspaceStyle(flux::theme::kMotionAccent) {}

    QIcon standardIcon(StandardPixmap standard, const QStyleOption *option,
                       const QWidget *widget) const override
    {
        const char *file_name = nullptr;
        switch (standard) {
        case SP_TitleBarCloseButton:
        case SP_DockWidgetCloseButton:
        case SP_LineEditClearButton: file_name = "x.svg"; break;
        case SP_TitleBarNormalButton:
        case SP_TitleBarMaxButton: file_name = "float-panel.svg"; break;
        case SP_ToolBarHorizontalExtensionButton: file_name = "chevrons-right.svg"; break;
        case SP_ToolBarVerticalExtensionButton: file_name = "keyframes-expand.svg"; break;
        default: break;
        }
        if (file_name) {
            const QIcon icon = fxm_icon(file_name);
            if (!icon.isNull())
                return icon;
        }
        return WorkspaceStyle::standardIcon(standard, option, widget);
    }
};

constexpr const char *kSettingsOrg = "FluxMotion";
constexpr const char *kSettingsApp = "Dock";
constexpr const char *kAppearanceGroup = "Appearance";
constexpr const char *kEditorThemeKey = "editorTheme";

/* Neutral, layered dark workspace in the manner of current motion-graphics
 * packages: panels sit on a darker gutter, inputs are recessed, and the brand
 * accent is reserved for focus, the active tool and the current selection. */
QPalette flux_motion_palette()
{
    return flux::theme::workspace_palette(flux::theme::kMotionAccent);
}

/* Single source of truth for the standalone Editor chrome. Editor widgets
 * opt into shared roles through the "fxmBar" and "fxmRole" properties instead
 * of carrying private style sheets. */
QString flux_motion_stylesheet()
{
    QString style = flux::workspace::workspace_stylesheet() + QStringLiteral(R"(
/* What fills a panel has the panel's edge. */
QDockWidget QAbstractScrollArea[fxmFillsDock="true"] { border: none; border-radius: 0; }

QLabel#FluxMotionProjectEmpty { color: @muted; border: none; }
QToolBar#FluxMotionDockToolbar { border-top: 1px solid @border; padding: 2px 3px; spacing: 1px; }
QToolBar#FluxMotionDockToolbar QToolButton {
    background: transparent; border-color: transparent; padding: 3px;
}
QToolBar#FluxMotionDockToolbar QToolButton:hover { background: @hover; }
QToolBar#FluxMotionDockToolbar QToolButton:pressed { background: @border; }
QToolBar#FluxMotionDockToolbar QToolButton:checked {
    background: @selection; border-color: @accent;
}
QToolBar#FluxMotionDockToolbar QToolButton:disabled {
    background: transparent; border-color: transparent;
}
QToolBar#FluxMotionDockToolbar QToolButton::menu-indicator { image: none; width: 0; }

/* Main toolbar: square icon buttons; text actions size to their content. */
QToolBar[fxmBar="main"] { border-bottom: 1px solid @border; padding: 4px 8px; spacing: 2px; }
QToolBar[fxmBar="main"]::separator:horizontal { margin: 5px 5px; }
QToolBar[fxmBar="main"] QToolButton {
    background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 0;
    min-width: 28px; max-width: 28px; min-height: 28px; max-height: 28px;
}
QToolBar[fxmBar="main"] QToolButton:hover { background: @hover; }
QToolBar[fxmBar="main"] QToolButton:pressed { background: @border; }
QToolBar[fxmBar="main"] QToolButton:checked { background: @selection; border-color: @accent; }
QToolBar[fxmBar="main"] QToolButton:disabled { background: transparent; border-color: transparent; }
/* Buttons that open a menu are a little wider and say so with an arrow. */
QToolBar[fxmBar="main"] QToolButton[fxmMenuButton="true"] {
    min-width: 36px; max-width: 36px; padding: 0 10px 0 0;
}
QToolBar[fxmBar="main"] QToolButton[fxmMenuButton="true"]::menu-indicator {
    subcontrol-origin: border; subcontrol-position: right center;
    width: 8px; height: 8px; right: 3px;
}
QToolBar[fxmBar="main"] QToolButton[fxmTextButton="true"] {
    min-width: 76px; max-width: 220px; padding: 0 10px; border-color: @border;
}
QToolBar[fxmBar="main"] QToolButton[fxmTextButton="true"]:checked { border-color: @accent; }
QToolBar[fxmBar="main"] QDoubleSpinBox, QToolBar[fxmBar="main"] QComboBox {
    border-radius: 6px; padding: 2px 6px; min-height: 20px;
}
QToolBar[fxmBar="main"] QLabel { color: @muted; background: transparent; padding: 0 4px; }
QToolBar[fxmBar="main"] QDoubleSpinBox::up-button,
QToolBar[fxmBar="main"] QDoubleSpinBox::down-button { width: 0; border: none; }

/* Tool palette: quiet until hovered, the active tool filled with the accent. */
QWidget#FluxMotionToolsSidebarPanel { background: @window; }
QWidget#FluxMotionToolsSidebarPanel QToolButton {
    background: transparent; border: 1px solid transparent; border-radius: 8px; padding: 0;
}
QWidget#FluxMotionToolsSidebarPanel QToolButton:hover { background: @hover; }
QWidget#FluxMotionToolsSidebarPanel QToolButton:checked { background: @accent; border-color: @accent; }
QWidget#FluxMotionToolsSidebarPanel QToolButton::menu-indicator { image: none; width: 0; }
QWidget#FluxMotionToolsSidebarPanel QToolButton[fxmSwatchSwap="true"] {
    background: @button; border-color: @border_strong; border-radius: 6px;
}
QWidget#FluxMotionToolsSidebarPanel QToolButton[fxmSwatchSwap="true"]:hover {
    background: @hover; border-color: @accent;
}
QFrame#FluxMotionToolSeparator { background: @border_strong; border: none; }

/* Viewer, timeline-transport and timeline-footer strips. */
QWidget[fxmBar="top"], QWidget[fxmBar="bottom"] { background: @window; }
QWidget[fxmBar="top"] { border-bottom: 1px solid @border; }
QWidget[fxmBar="bottom"] { border-top: 1px solid @border; }
QWidget[fxmBar="top"] QLabel, QWidget[fxmBar="bottom"] QLabel { background: transparent; }
QWidget[fxmBar="top"] QPushButton, QWidget[fxmBar="top"] QToolButton,
QWidget[fxmBar="bottom"] QPushButton, QWidget[fxmBar="bottom"] QToolButton {
    background: transparent; border: 1px solid transparent; border-radius: 6px;
    padding: 3px 7px; min-height: 18px;
}
QWidget[fxmBar="top"] QPushButton:hover, QWidget[fxmBar="top"] QToolButton:hover,
QWidget[fxmBar="bottom"] QPushButton:hover, QWidget[fxmBar="bottom"] QToolButton:hover {
    background: @hover;
}
QWidget[fxmBar="top"] QPushButton:pressed, QWidget[fxmBar="top"] QToolButton:pressed,
QWidget[fxmBar="bottom"] QPushButton:pressed, QWidget[fxmBar="bottom"] QToolButton:pressed {
    background: @gutter;
}
QWidget[fxmBar="top"] QPushButton:checked, QWidget[fxmBar="top"] QToolButton:checked,
QWidget[fxmBar="bottom"] QPushButton:checked, QWidget[fxmBar="bottom"] QToolButton:checked {
    background: @selection; border-color: @accent; color: white;
}
QWidget[fxmBar="top"] QToolButton::menu-indicator,
QWidget[fxmBar="bottom"] QToolButton::menu-indicator { image: none; width: 0; }
QWidget[fxmBar="top"] QComboBox, QWidget[fxmBar="bottom"] QComboBox {
    padding: 2px 6px; min-height: 18px;
}
QWidget[fxmBar="bottom"] QSpinBox { padding: 2px 6px; }
QWidget[fxmBar="bottom"] QSpinBox::up-button,
QWidget[fxmBar="bottom"] QSpinBox::down-button { width: 0; border: none; }

QLabel[fxmRole="timecode"], QWidget[fxmBar="top"] QLabel[fxmRole="timecode"] {
    background: @input; color: @accent_text; border: 1px solid @border; border-radius: 4px;
    padding: 2px 10px; font-family: "Cascadia Mono", "Consolas", "DejaVu Sans Mono", monospace;
    font-size: 13px; font-weight: 600;
}
)");

    return flux::theme::apply_workspace_tokens(style, flux::theme::kMotionAccent);
}

} // namespace

namespace fxm::editor {

QString editor_theme_id(EditorTheme theme)
{
    Q_UNUSED(theme);
    return QStringLiteral("flux-motion");
}

EditorTheme editor_theme_from_id(const QString &id)
{
    Q_UNUSED(id);
    // Every legacy profile id migrates to the single supported theme.
    return EditorTheme::FluxMotion;
}

EditorTheme current_editor_theme()
{
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.beginGroup(QString::fromUtf8(kAppearanceGroup));
    const QString id = settings.value(QString::fromUtf8(kEditorThemeKey),
                                      QStringLiteral("flux-motion")).toString();
    if (id != QStringLiteral("flux-motion"))
        settings.setValue(QString::fromUtf8(kEditorThemeKey),
                          QStringLiteral("flux-motion"));
    settings.endGroup();
    settings.sync();
    return editor_theme_from_id(id);
}

void apply_editor_theme(QApplication &application, EditorTheme theme)
{
    Q_UNUSED(theme);
    application.setStyle(new FluxMotionStyle);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    /* Keeps native window frames and system dialogs in step with the theme. */
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    application.setFont(fxm_satoshi_ui_font());
    application.setPalette(flux_motion_palette());
    application.setStyleSheet(flux_motion_stylesheet());
}

void set_current_editor_theme(QApplication &application, EditorTheme theme)
{
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.beginGroup(QString::fromUtf8(kAppearanceGroup));
    settings.setValue(QString::fromUtf8(kEditorThemeKey), editor_theme_id(theme));
    settings.endGroup();
    settings.sync();
    apply_editor_theme(application, theme);
}

} // namespace fxm::editor
