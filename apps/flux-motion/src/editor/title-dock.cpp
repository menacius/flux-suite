/*
 * title-dock.cpp
 */

#include "title-dock.h"
#include "fxm-static-regex.h"
#include "fxm-title-tile.h"
#include "effect-runtime.h"
#include "fxm-modern-controls.h"
#include "fxm-color-picker.h"
#include <QDialog>
#include "obs-dock-style.h"
#include "live-text-cue-field.h"
#include "title-data.h"
#include "host-context-provider.h"
#include "title-preview-renderer.h"
#include "title-serialization-schema.h"
#include "live-text-cue-utils.h"
#include "title-variables.h"
#include "title-variables-settings.h"
#include "variables-dialog.h"
#include "title-snapshot.h"
#include "canvas-preview.h"
#include "title-assets.h"
#include "timecode-spinbox.h"
#include "title-localization.h"
#include "fxm-theme-style.h"
#include "cache-manager.h"
#include "title-logger.h"
#include "image-layer-utils.h"
#include "effect-runtime.h"
#include "extensions/effect-extension-catalog.h"
#include "build-info.h"
#include "template-library-dialog.h"
#include "mogrt-export-dialog.h"
#include "image-export-dialog.h"
#include "kdenlive-export.h"
#include "external-data-settings-dialog.h"
#include "data-sources-dialog.h"
#include "external-data-binding-dialog.h"
#include "external-data-table-mapping-dialog.h"
#include "external-data.h"
#include "external-data-library.h"
#include "external-data-provider.h"
#include "external-data-log.h"

#include <QAction>
#include <QBuffer>
#include <QCheckBox>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QInputDialog>
#include <QLabel>
#include <QIODevice>
#include <QItemSelectionModel>
#include <QMenu>
#include <QMimeData>
#include <QTextEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QMainWindow>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QIcon>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStyledItemDelegate>
#include <QApplication>
#include <QToolButton>
#include <QToolBar>
#include <QDoubleSpinBox>
#include <QSettings>
#include <QWidgetAction>
#include <QPushButton>
#include <QListView>
#include <QListWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QFont>
#include <QFontDatabase>
#include <QFrame>
#include <QFocusEvent>
#include <QSizePolicy>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QHeaderView>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSpinBox>
#include <QTextOption>
#include <QTextDocument>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QPen>
#include <QSet>
#include <QPixmap>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolTip>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QColorDialog>
#include <QEvent>
#include <QRegularExpression>
#include <memory>
#include <algorithm>
#include <functional>
#include <numeric>
#include <iterator>
#include <sstream>
#include <array>
#include <cmath>
#include <cstring>


#include "long-press-tool-button.h"

/* Used by dock-lifecycle.inc before the implementation module that defines it. */
static bool title_has_bound_host_source(const std::string &title_id);

/* Ordered implementation modules. Keep this list in source order. */
/* The plugin does not link the Properties panel, so the dock opens the same
 * colour picker widget in a small themed popup of its own. Returns false when
 * the colour was not changed. */
static bool dock_pick_color(QWidget *anchor, const QString &, const QColor &initial,
                            QColor &result)
{
    const QPalette pal = qApp->palette();
    QDialog popup(anchor, Qt::Popup | Qt::FramelessWindowHint);
    popup.setStyleSheet(QStringLiteral(
        "QDialog{background:%1;border:1px solid %2;}"
        "QLabel{color:%3;font-size:11px;background:transparent;}"
        "QLineEdit,QSpinBox,QComboBox{color:%4;background:%5;border:1px solid %2;"
        "border-radius:2px;padding:2px 4px;}")
        .arg(pal.color(QPalette::Window).name(QColor::HexRgb),
             pal.color(QPalette::Mid).name(QColor::HexRgb),
             pal.color(QPalette::WindowText).name(QColor::HexRgb),
             pal.color(QPalette::Text).name(QColor::HexRgb),
             pal.color(QPalette::Base).name(QColor::HexRgb)));
    auto *layout = new QVBoxLayout(&popup);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    const QColor start = initial.isValid() ? initial : QColor(Qt::white);
    auto *picker = new fxm::ui::ColorPicker(&popup, 170);
    picker->setFixedWidth(320);
    picker->set_color(start);
    picker->set_original(start);
    layout->addWidget(picker);
    QColor latest = start;
    bool edited = false;
    picker->changed = [&](const QColor &color) {
        latest = color;
        edited = true;
    };
    popup.adjustSize();
    QPoint at = QCursor::pos() + QPoint(14, 14);
    if (anchor)
        at = anchor->mapToGlobal(QPoint(0, anchor->height() + 4));
    popup.move(at);
    popup.exec();
    if (!edited)
        return false;
    result = latest;
    return true;
}

#include "title-dock/template-library-helpers.inc"
#include "title-dock/import-export-helpers.inc"
#include "title-dock/dock-ui.inc"
#include "title-dock/collapsible-titles.inc"
#include "title-dock/dock-lifecycle.inc"
#include "title-dock/list-selection-cues.inc"
#include "title-dock/live-text-cache-playlist.inc"
#include "title-dock/title-actions.inc"
