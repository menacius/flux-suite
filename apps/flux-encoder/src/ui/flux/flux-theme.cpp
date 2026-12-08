#include "ui/flux/flux-theme.h"
#include "flux-theme-tokens.h"

#include <QApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleHints>

namespace flux::ui {
namespace {

// Same layered dark workspace as Flux Motion; only the accent differs.
// Panels sit on a darker gutter, inputs are recessed, and the accent is kept
// for focus, the current selection and the primary action.
QPalette fluxEncoderPalette()
{
    return flux::theme::workspace_palette(flux::theme::kEncoderAccent);
}

QString fluxEncoderStylesheet()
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
QMenu::separator { height: 1px; background: @border_strong; margin: 4px 8px; }

QDockWidget { font-weight: 600; border: none; }
QDockWidget::title { background: @window; border-bottom: 1px solid @border; padding: 5px 8px; text-align: left; }

QTabWidget::pane { border: none; border-top: 1px solid @border; }
QTabBar { background: transparent; }
QTabBar::tab { background: transparent; color: @muted; border: none; border-bottom: 2px solid transparent; padding: 5px 11px; }
QTabBar::tab:hover { color: @bright; background: @raised; }
QTabBar::tab:selected { color: @bright; border-bottom-color: @accent; }
QTabBar::scroller { width: 18px; }
QTabBar QToolButton { background: @raised; border: none; border-radius: 0; padding: 0; }
QTabBar QToolButton:hover { background: @hover; }

QToolBar { background: @window; border: none; spacing: 2px; padding: 2px 4px; }
QToolBar::separator:horizontal { background: @border_strong; width: 1px; margin: 6px 4px; }

QPushButton, QToolButton { background: @button; border: 1px solid @border; border-radius: 4px; padding: 3px 10px; }
QToolButton { padding: 2px 6px; }
QPushButton:hover, QToolButton:hover { background: @hover; border-color: @border_strong; }
QPushButton:pressed, QToolButton:pressed { background: @gutter; }
QPushButton:checked, QToolButton:checked { background: @selection; border-color: @accent; color: white; }
QPushButton:default { border-color: @accent; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled, QToolButton:disabled { color: @disabled; border-color: @border; background: transparent; }
QPushButton[fluxRole="primary"] { background: @accent; border-color: @accent; color: white; font-weight: 600; padding: 4px 16px; }
QPushButton[fluxRole="primary"]:hover { background: @accent_hover; border-color: @accent_hover; }
QPushButton[fluxRole="primary"]:pressed { background: @accent_pressed; border-color: @accent_pressed; }
QPushButton[fluxRole="primary"]:disabled { background: @selection_dim; border-color: @selection_dim; color: @disabled; }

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

QListView, QTreeView, QTableView, QTreeWidget, QTableWidget {
    background: @input; alternate-background-color: @input_alt; border: 1px solid @border;
    border-radius: 4px; outline: none;
}
QListView::item, QTreeView::item { min-height: 22px; }
QListView::item:hover, QTreeView::item:hover { background: @raised; }
QListView::item:selected, QTreeView::item:selected, QTableView::item:selected,
QTreeWidget::item:selected, QTableWidget::item:selected { background: @selection; color: white; }
QHeaderView::section {
    background: @window; color: @muted; border: none;
    border-right: 1px solid @border; border-bottom: 1px solid @border; padding: 5px 8px;
}

QCheckBox, QRadioButton { spacing: 7px; background: transparent; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; border: 1px solid @border_strong; background: @input; }
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: @accent; border-color: @accent; }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { background: transparent; border-color: @border; }

QGroupBox { border: 1px solid @border; border-radius: 6px; margin-top: 14px; padding-top: 6px; }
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
QToolTip { color: @bright; background: @raised; border: 1px solid @border_strong; padding: 4px 6px; }

/* Encoder workspace chrome. */
QToolBar#FluxEncoderWorkspaceToolbar { background: @window; border: 0; border-bottom: 1px solid @border; padding: 2px 8px; spacing: 4px; }
QComboBox#FluxEncoderWorkspaceSelector { min-height: 20px; border-radius: 6px; padding: 2px 10px; }
QToolButton#FluxEncoderWorkspaceMenuButton { min-height: 24px; max-height: 24px; min-width: 26px; border: 1px solid transparent; border-radius: 6px; background: transparent; padding: 0; }
QToolButton#FluxEncoderWorkspaceMenuButton:hover { background: @hover; }
QWidget#FluxEncoderDockTitleBar { background: @window; border-bottom: 1px solid @border; }
QLabel#FluxEncoderDockTitle { color: @bright; font-weight: 600; }
QToolButton#FluxEncoderDockMenuButton { min-width: 22px; max-width: 22px; min-height: 22px; max-height: 22px; border: 1px solid transparent; border-radius: 6px; background: transparent; padding: 0; }
QToolButton#FluxEncoderDockMenuButton:hover { background: @hover; }
QLabel#PanelTitle { background: @window; border-bottom: 1px solid @border; color: @muted; letter-spacing: 1px; }
QLabel#EncodingPreview, QLabel#ExportPreview { background: @gutter; border: 1px solid @border; border-radius: 6px; color: @muted; }
QLabel#ExportOutputLink { color: @accent_text; text-decoration: underline; }
QLabel#ExportSummary { background: @input; border: 1px solid @border; border-radius: 6px; padding: 8px; color: @text; }
QLabel#EstimatedFileSize { font-weight: 600; padding: 6px; }
QLabel#ExportSettingsHint { color: @muted; }
QLabel#QueueSelectionSummary { color: @muted; }
QToolButton#QueueToolButton { background: transparent; border: 1px solid transparent; border-radius: 6px; min-width: 26px; max-width: 26px; min-height: 26px; max-height: 26px; padding: 0; }
QToolButton#QueueToolButton:hover { background: @hover; }
QToolButton#QueueToolButton:pressed { background: @gutter; }
QToolButton#QueueToolButton:disabled { background: transparent; }
QPushButton#QueueStartButton { border-radius: 15px; padding: 0; min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; }
QTabBar#EncodingPreviewTabs::tab { padding: 4px 14px; }
QLabel#OutputSummaryPanel { background: @gutter; border: 1px solid @border; border-radius: 6px; color: @text; }
QListWidget { background: @input; alternate-background-color: @input_alt; border: 1px solid @border; border-radius: 4px; outline: none; }
QListWidget::item { min-height: 24px; padding: 0 4px; }
QListWidget::item:hover { background: @raised; }
QListWidget::item:selected { background: @selection; color: white; }
QWidget#PresetBrowserBar { background: @window; border-bottom: 1px solid @border; }
QPushButton#ApplyPresetButton { padding: 3px 12px; }
QLineEdit#PresetSearch { border-radius: 12px; padding: 3px 10px; }

QDialog#FluxEncoderExportSettings { background: @window; }
QDialog#FluxEncoderExportSettings QSplitter::handle { background: @gutter; width: 3px; }
QWidget#ExportPreviewWorkspace { background: @gutter; }
QWidget#ExportPreviewToolbar, QWidget#ExportSettingsHeader, QWidget#ExportSettingsFooter { background: @window; }
QWidget#ExportPreviewToolbar { border-bottom: 1px solid @border; }
QWidget#ExportSettingsFooter { border-top: 1px solid @border; }
QWidget#ExportTimelinePanel { background: @input; border-top: 1px solid @border; }
QWidget#ExportSettingsInspector { background: @window; border-left: 1px solid @border; }
QScrollArea#ExportSettingsHeaderScroll { background: @window; border: 0; }
QLabel#ExportInspectorTitle { font-weight: 700; color: @bright; padding: 2px 0 5px 0; }
QLabel#ExportCurrentTimecode { color: @accent_text; font-weight: 700; }
QLabel#ExportDurationTimecode { color: @text; }
QDialog#FluxEncoderExportSettings QTabBar::tab { padding: 7px 10px; }
QDialog#FluxEncoderExportSettings QScrollArea, QDialog#FluxEncoderExportSettings QScrollArea > QWidget > QWidget { background: transparent; }
QDialog#FluxEncoderExportSettings QComboBox, QDialog#FluxEncoderExportSettings QLineEdit,
QDialog#FluxEncoderExportSettings QSpinBox, QDialog#FluxEncoderExportSettings QDoubleSpinBox { min-height: 22px; }
QDialog#FluxEncoderExportSettings QPushButton, QDialog#FluxEncoderExportSettings QToolButton { min-height: 22px; }
QDialog#FluxEncoderExportSettings QDialogButtonBox QPushButton { min-width: 70px; }
QDialog#FluxEncoderExportSettings QDialogButtonBox QPushButton:default { background: @accent; border-color: @accent; color: white; font-weight: 600; }
QDialog#FluxEncoderExportSettings QDialogButtonBox QPushButton:default:hover { background: @accent_hover; border-color: @accent_hover; }
QWidget#FluxEncoderResolutionControl { background: transparent; }
QWidget#FluxEncoderResolutionControl QSpinBox { min-width: 120px; }
QPushButton#FluxEncoderMatchSourceButton { min-width: 110px; font-weight: 600; }
QToolButton#FluxEncoderDimensionLink { min-width: 28px; max-width: 28px; border: 0; background: transparent; font-size: 17px; }
QToolButton#FluxEncoderDimensionLink:checked { color: @accent_text; }
QDialog#MetadataExportDialog { background: @window; }
QDialog#MetadataExportDialog QGroupBox { font-weight: 600; padding: 12px 10px 10px 10px; }
QDialog#MetadataExportDialog QGroupBox::title { color: @bright; }
QDialog#MetadataExportDialog QTreeWidget::item { min-height: 25px; border-bottom: 1px solid @border; }
)");

    return flux::theme::apply_workspace_tokens(style, flux::theme::kEncoderAccent);
}

} // namespace

void applyFluxEncoderTheme(QApplication &app)
{
    if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion")))
        app.setStyle(fusion);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Keeps native window frames and system dialogs in step with the theme.
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    app.setPalette(fluxEncoderPalette());
    app.setStyleSheet(fluxEncoderStylesheet());
}

} // namespace flux::ui
