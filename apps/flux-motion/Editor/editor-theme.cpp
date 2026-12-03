#include "editor-theme.h"
#include "title-assets.h"

#include <QApplication>
#include <QPalette>
#include <QProxyStyle>
#include <QSettings>
#include <QStyleFactory>
#include <QStyleHints>

#include <utility>

namespace {

/* Dock title buttons, the toolbar overflow button and the line edit clear
 * button ask the style for their glyphs; hand them the application's set. */
class FluxMotionStyle final : public QProxyStyle {
public:
    FluxMotionStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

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
        return QProxyStyle::standardIcon(standard, option, widget);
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
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0x1e, 0x1e, 0x21));
    palette.setColor(QPalette::WindowText, QColor(0xd8, 0xd8, 0xdd));
    palette.setColor(QPalette::Base, QColor(0x17, 0x17, 0x1a));
    palette.setColor(QPalette::AlternateBase, QColor(0x23, 0x23, 0x27));
    palette.setColor(QPalette::ToolTipBase, QColor(0x29, 0x29, 0x2e));
    palette.setColor(QPalette::ToolTipText, QColor(0xf2, 0xf2, 0xf5));
    palette.setColor(QPalette::Text, QColor(0xd8, 0xd8, 0xdd));
    palette.setColor(QPalette::Button, QColor(0x2a, 0x2a, 0x2f));
    palette.setColor(QPalette::ButtonText, QColor(0xd8, 0xd8, 0xdd));
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Link, QColor(0x78, 0x38, 0xf5));
    palette.setColor(QPalette::Highlight, QColor(0x78, 0x38, 0xf5));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Light, QColor(0x45, 0x45, 0x4c));
    palette.setColor(QPalette::Midlight, QColor(0x38, 0x38, 0x3f));
    palette.setColor(QPalette::Mid, QColor(0x37, 0x37, 0x3d));
    palette.setColor(QPalette::Dark, QColor(0x12, 0x12, 0x14));
    palette.setColor(QPalette::Shadow, QColor(0x0a, 0x0a, 0x0b));
    palette.setColor(QPalette::PlaceholderText, QColor(0x82, 0x82, 0x8b));

    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6c, 0x6c, 0x74));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6c, 0x6c, 0x74));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6c, 0x6c, 0x74));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x3c, 0x30, 0x5c));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(0xa0, 0xa0, 0xa8));
    return palette;
}

/* Single source of truth for the standalone Editor chrome. Editor widgets
 * opt into shared roles through the "fxmBar" and "fxmRole" properties instead
 * of carrying private style sheets. */
QString flux_motion_stylesheet()
{
    QString style = QStringLiteral(R"(
QMainWindow, QDialog { background: @window; }
QMainWindow::separator { background: @gutter; width: 4px; height: 4px; }
QMainWindow::separator:hover { background: @accent; }
QSplitter::handle { background: @gutter; }
QSplitter::handle:hover { background: @accent; }

QMenuBar { background: @gutter; border: none; padding: 0 4px; }
QMenuBar::item { background: transparent; padding: 3px 9px; border-radius: 4px; }
QMenuBar::item:selected { background: @hover; color: @bright; }
QMenu { background: @raised; border: 1px solid @border_strong; padding: 4px; }
QMenu::item { padding: 5px 24px; border-radius: 4px; }
QMenu::item:selected { background: @accent; color: white; }
QMenu::item:disabled { color: @disabled; }
/* A checked item that has an icon shows its state as a framed icon. */
QMenu::icon { left: 5px; padding: 2px; }
QMenu::icon:checked { background: @selection; border: 1px solid @accent; border-radius: 4px; }
QMenu::separator { height: 1px; background: @border_strong; margin: 4px 8px; }

QDockWidget { font-weight: 600; }
QDockWidget::title {
    background: @window; border-bottom: 1px solid @border;
    padding: 5px 8px; text-align: left;
}

QTabWidget::pane { border: none; border-top: 1px solid @border; }
QTabBar { background: transparent; }
QTabBar::tab {
    background: transparent; color: @muted; border: none;
    border-bottom: 2px solid transparent; padding: 4px 9px;
}
QTabBar::tab:hover { color: @bright; background: @raised; }
QTabBar::tab:selected { color: @bright; border-bottom-color: @accent; }
QTabBar::scroller { width: 18px; }
QTabBar QToolButton { background: @raised; border: none; border-radius: 0; padding: 0; }
QTabBar QToolButton:hover { background: @hover; }

QToolBar { background: @window; border: none; spacing: 2px; padding: 2px 4px; }
QToolBar::separator:horizontal { background: @border_strong; width: 1px; margin: 6px 4px; }
QToolBar::separator:vertical { background: @border_strong; height: 1px; margin: 4px 6px; }

QPushButton, QToolButton {
    background: @button; border: 1px solid @border; border-radius: 4px; padding: 3px 8px;
}
/* Tool buttons are mostly icons: side padding would shrink the glyph. */
QToolButton { padding: 2px; }
QPushButton:hover, QToolButton:hover { background: @hover; border-color: @border_strong; }
QPushButton:pressed, QToolButton:pressed { background: @gutter; }
QPushButton:checked, QToolButton:checked {
    background: @selection; border-color: @accent; color: white;
}
QPushButton:default { border-color: @accent; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled, QToolButton:disabled { color: @disabled; border-color: @border; }

QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox {
    background: @input; border: 1px solid @border; border-radius: 4px; padding: 3px 6px;
    selection-background-color: @accent; selection-color: white;
}
QLineEdit:hover, QPlainTextEdit:hover, QTextEdit:hover, QComboBox:hover,
QSpinBox:hover, QDoubleSpinBox:hover { border-color: @border_strong; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QComboBox:focus,
QSpinBox:focus, QDoubleSpinBox:focus { border-color: @accent; }
QComboBox QAbstractItemView {
    background: @raised; border: 1px solid @border_strong; outline: none;
    selection-background-color: @accent; selection-color: white;
}

QListView, QTreeView, QTableView {
    background: @input; border: 1px solid @border; border-radius: 4px; outline: none;
}
QListView::item:hover, QTreeView::item:hover { background: @raised; }
QListView::item:selected, QTreeView::item:selected, QTableView::item:selected {
    background: @selection; color: white;
}
QHeaderView::section {
    background: @window; color: @muted; border: none;
    border-right: 1px solid @border; border-bottom: 1px solid @border; padding: 4px 6px;
}

QGroupBox { border: 1px solid @border; border-radius: 4px; margin-top: 14px; padding-top: 4px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 3px; color: @muted; }

QSlider::groove:horizontal { height: 3px; background: @border_strong; border-radius: 1px; }
QSlider::sub-page:horizontal { height: 3px; background: @accent; border-radius: 1px; }
QSlider::handle:horizontal { width: 11px; margin: -4px 0; background: @bright; border-radius: 5px; }

QProgressBar { background: @input; border: 1px solid @border; border-radius: 4px; text-align: center; }
QProgressBar::chunk { background: @accent; border-radius: 3px; }

QScrollBar:vertical { background: transparent; border: none; width: 7px; margin: 0; }
QScrollBar:horizontal { background: transparent; border: none; height: 7px; margin: 0; }
QScrollBar::handle:vertical { background: @border_strong; min-height: 28px; border-radius: 3px; }
QScrollBar::handle:horizontal { background: @border_strong; min-width: 28px; border-radius: 3px; }
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: @scroll_hover; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QStatusBar { background: @gutter; color: @muted; border-top: 1px solid @border; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: @muted; padding: 0 6px; }
QToolTip { color: @bright; background: @raised; border: 1px solid @border_strong; padding: 4px 6px; }

QFrame#FluxMotionProjectBrowser {
    background: @window; border: 1px solid @border; border-radius: 4px;
}
QListWidget#FluxMotionProjectItems { background: transparent; border: none; padding: 3px; }
QListWidget#FluxMotionProjectItems::item { min-height: 26px; padding: 2px 5px; border-radius: 4px; }
QListWidget#FluxMotionProjectItems::item:hover { background: @hover; }
QListWidget#FluxMotionProjectItems::item:selected { background: @selection; color: white; }
QLabel#FluxMotionProjectEmpty { color: @muted; border: none; }
QToolBar#FluxMotionDockToolbar { border-top: 1px solid @border; padding: 2px 3px; spacing: 1px; }
QToolBar#FluxMotionDockToolbar QToolButton {
    background: transparent; border-color: transparent; padding: 3px;
}
QToolBar#FluxMotionDockToolbar QToolButton:hover { background: @hover; border-color: @border_strong; }
QToolBar#FluxMotionDockToolbar QToolButton:pressed { background: @gutter; }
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
    min-width: 26px; max-width: 26px; min-height: 26px; max-height: 26px;
}
QToolBar[fxmBar="main"] QToolButton:hover { background: @hover; }
QToolBar[fxmBar="main"] QToolButton:pressed { background: @gutter; }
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
    background: transparent; border: 1px solid transparent; border-radius: 7px; padding: 0;
}
QWidget#FluxMotionToolsSidebarPanel QToolButton:hover { background: @hover; }
QWidget#FluxMotionToolsSidebarPanel QToolButton:checked { background: @accent; border-color: @accent; }
QWidget#FluxMotionToolsSidebarPanel QToolButton::menu-indicator { image: none; width: 0; }
QWidget#FluxMotionToolsSidebarPanel QToolButton[fxmSwatchSwap="true"] {
    background: @button; border-color: @border_strong; border-radius: 5px;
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

    /* Longer token names come first so a token never matches a prefix. */
    const std::pair<const char *, const char *> tokens[] = {
        {"@border_strong", "#46464e"}, {"@border", "#303036"},
        {"@accent_text", "#b99cff"},   {"@accent", "#7838f5"},
        {"@selection", "#43307a"},     {"@scroll_hover", "#62626c"},
        {"@window", "#1e1e21"},        {"@gutter", "#121214"},
        {"@input", "#17171a"},         {"@raised", "#29292e"},
        {"@button", "#2a2a2f"},        {"@hover", "#35353c"},
        {"@bright", "#f2f2f5"},        {"@muted", "#92929b"},
        {"@disabled", "#6c6c74"},
    };
    for (const auto &token : tokens)
        style.replace(QLatin1String(token.first), QLatin1String(token.second));
    return style;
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
