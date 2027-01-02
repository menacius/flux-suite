#include "ui/flux/flux-theme.h"
#include "flux-theme-tokens.h"
#include "flux-workspace-style.h"

#include <QApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

namespace flux::ui {
namespace {

// Same layered dark workspace as Flux Broadcaster; only the accent differs.
// Panels sit on a darker gutter, inputs are recessed, and the accent is kept
// for focus, the current selection and the primary action.
QPalette fluxEncoderPalette()
{
    return flux::theme::workspace_palette(flux::theme::kEncoderAccent);
}

QString fluxEncoderStylesheet()
{
    QString style = flux::workspace::workspace_stylesheet() + QStringLiteral(R"(
QListView::item, QTreeView::item { min-height: 26px; }
QPushButton, QComboBox { min-height: 16px; }
/* What fills a panel has the panel's edge. */
QDockWidget QListView, QDockWidget QTreeView, QDockWidget QTableView, QDockWidget QPlainTextEdit {
    border: none; border-radius: 0;
}

/* Encoder workspace chrome. */
QLabel#PanelTitle { background: @window; border-bottom: 1px solid @border; color: @muted; letter-spacing: 1px; }
QLabel#EncodingPreview, QLabel#ExportPreview { background: @gutter; border: 1px solid @border; border-radius: 6px; color: @muted; }
QLabel#ExportOutputLink { color: @accent_text; text-decoration: underline; }
QLabel#ExportSummary { background: @input; border: 1px solid @border; border-radius: 6px; padding: 8px; color: @text; }
QLabel#EstimatedFileSize { font-weight: 600; padding: 6px; }
QLabel#ExportSettingsHint { color: @muted; }
QLabel#QueueSelectionSummary { color: @muted; }
QLabel#OutputSummaryPanel { background: @gutter; border: 1px solid @border; border-radius: 6px; color: @text; }
QWidget#PresetBrowserBar { background: @window; border-bottom: 1px solid @border; }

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
QDialog#FluxEncoderExportSettings QScrollArea, QDialog#FluxEncoderExportSettings QScrollArea > QWidget > QWidget { background: transparent; }
QDialog#FluxEncoderExportSettings QDialogButtonBox QPushButton { min-width: 70px; }
QWidget#FluxEncoderResolutionControl { background: transparent; }
QWidget#FluxEncoderResolutionControl QSpinBox { min-width: 120px; }
QPushButton#FluxEncoderMatchSourceButton { min-width: 110px; font-weight: 600; }
QToolButton#FluxEncoderDimensionLink { min-width: 28px; max-width: 28px; border: 0; background: transparent; font-size: 17px; }
QToolButton#FluxEncoderDimensionLink:checked { color: @accent_text; }
QDialog#MetadataExportDialog { background: @window; }
QDialog#MetadataExportDialog QTreeWidget::item { min-height: 25px; border-bottom: 1px solid @border; }
)");

    return flux::theme::apply_workspace_tokens(style, flux::theme::kEncoderAccent);
}

} // namespace

void applyFluxEncoderTheme(QApplication &app)
{
    app.setStyle(new flux::workspace::WorkspaceStyle(flux::theme::kEncoderAccent));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Keeps native window frames and system dialogs in step with the theme.
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    app.setPalette(fluxEncoderPalette());
    app.setStyleSheet(fluxEncoderStylesheet());
}

} // namespace flux::ui
