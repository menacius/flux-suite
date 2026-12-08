#include "project-panel.h"
#include "title-localization.h"

#include "fxm-canvas-background.h"
#include "fxm-dock-bar.h"
#include "fxm-thumbnail-size.h"
#include "fxm-title-tile.h"
#include "title-assets.h"
#include "title-data.h"
#include "external-data-library.h"
#include "title-preview-renderer.h"

#include <QAction>
#include <QByteArray>
#include <QDropEvent>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace fxm::editor {

namespace {

constexpr int kIdRole = Qt::UserRole;
constexpr int kNameRole = Qt::UserRole + 1;
constexpr int kTypeIconRole = Qt::UserRole + 2;
constexpr int kTypeLabelRole = Qt::UserRole + 3;
constexpr int kArtworkRole = Qt::UserRole + 4;
constexpr int kExternalDataRole = Qt::UserRole + 5;
constexpr int kSceneWindowsRole = Qt::UserRole + 6;
/* The row thumbnail of the OBS dock's list view. */
constexpr QSize kListThumbnail(64, 36);
constexpr int kListRowHeight = 44;
/* Artwork is kept at this width so resizing tiles never re-renders titles. */
constexpr int kArtworkWidth = 384;

QString view_settings_key()
{
    return QStringLiteral("project_panel/list_view");
}

QSettings panel_settings()
{
    return QSettings(QStringLiteral("FluxMotion"), QStringLiteral("EditorPanels"));
}

bool has_external_data(const Title &title)
{
    return title.external_data_enabled && fxm::data_library::title_uses_data_sources(title);
}

QPixmap compose_thumbnail(const QListWidgetItem &item, const QSize &size,
                          qreal ratio, bool badges)
{
    QPixmap composed(size * ratio);
    composed.setDevicePixelRatio(ratio);
    composed.fill(Qt::transparent);
    QPainter painter(&composed);
    const QRect frame = fxm::ui::title_tile_frame(size);
    fxm::ui::paint_title_tile_surface(painter, frame,
                                      item.data(kArtworkRole).value<QPixmap>());
    if (badges) {
        const bool windows = item.data(kSceneWindowsRole).toInt() > 0;
        const QByteArray type_icon = item.data(kTypeIconRole).toString().toUtf8();
        /* Scene window tiles are identified by their label, not a type icon. */
        int slot = 0;
        if (!windows)
            fxm::ui::paint_title_tile_badge(
                painter, fxm::ui::title_tile_badge_rect(frame, slot++, windows),
                fxm_icon(type_icon.constData(), QColor(Qt::white)));
        if (item.data(kExternalDataRole).toBool())
            fxm::ui::paint_title_tile_badge(
                painter, fxm::ui::title_tile_badge_rect(frame, slot, windows),
                fxm_icon("globe.svg", QColor(Qt::white)));
        fxm::ui::paint_scene_windows_badge(painter, frame,
                                           item.data(kSceneWindowsRole).toInt());
    }
    return composed;
}

/* Returns true when something the thumbnail shows has changed. */
bool apply_title_type(QListWidgetItem *item, const Title &title)
{
    const QString icon_name = QString::fromUtf8(
        title_type_icon_name(title_display_graphic_type(title)));
    const QString label = fxm::ui::title_tile_type_label(title);
    const int windows = fxm::ui::title_scene_window_count(title);
    const bool external = has_external_data(title);
    const QString name = item->data(kNameRole).toString();
    const QString tooltip = QStringLiteral("%1\n%2 · %3×%4 · %5 s")
        .arg(name, label).arg(title.width).arg(title.height)
        .arg(title.duration, 0, 'f', 2);
    if (item->toolTip() != tooltip)
        item->setToolTip(tooltip);
    if (item->data(kTypeIconRole).toString() == icon_name &&
        item->data(kExternalDataRole).toBool() == external &&
        item->data(kSceneWindowsRole).toInt() == windows)
        return false;
    item->setData(kTypeIconRole, icon_name);
    item->setData(kTypeLabelRole, label);
    item->setData(kExternalDataRole, external);
    item->setData(kSceneWindowsRole, windows);
    item->setText(name);
    return true;
}

/* Grid tiles use the stock library rendering; list rows mirror the OBS dock:
 * thumbnail, name and the graphic type icon at the end of the row. */
class ProjectItemDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const auto *view = qobject_cast<const QListView *>(option.widget);
        if (!view || view->viewMode() != QListView::ListMode) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem panel(option);
        initStyleOption(&panel, index);
        panel.text.clear();
        panel.icon = QIcon();
        panel.features &= ~(QStyleOptionViewItem::HasDisplay |
                            QStyleOptionViewItem::HasDecoration);
        option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &panel,
                                            painter, option.widget);

        painter->save();
        const QRect row = option.rect.adjusted(4, 0, -6, 0);
        const QRect thumb(QPoint(row.left(), row.center().y() - kListThumbnail.height() / 2),
                          kListThumbnail);
        index.data(Qt::DecorationRole).value<QIcon>().paint(painter, thumb);
        const QRect type_rect(row.right() - 15, row.center().y() - 7, 16, 16);
        const QByteArray type_icon = index.data(kTypeIconRole).toString().toUtf8();
        fxm_icon(type_icon.constData()).paint(painter, type_rect);
        const QRect text(thumb.right() + 8, row.top(),
                         std::max(0, type_rect.left() - thumb.right() - 14), row.height());
        painter->setPen(option.palette.color(option.state.testFlag(QStyle::State_Selected)
                                                 ? QPalette::HighlightedText
                                                 : QPalette::Text));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                          option.fontMetrics.elidedText(index.data(kNameRole).toString(),
                                                        Qt::ElideRight, text.width()));
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        const auto *view = qobject_cast<const QListView *>(option.widget);
        if (view && view->viewMode() == QListView::ListMode)
            return QSize(0, kListRowHeight);
        return QStyledItemDelegate::sizeHint(option, index);
    }
};

/* QListWidget's own internal move only repositions icons in a grid, so the
 * reorder is applied to the items themselves in both views. */
class ProjectListWidget final : public QListWidget {
public:
    using QListWidget::QListWidget;

    std::function<void()> reordered;

protected:
    void dropEvent(QDropEvent *event) override
    {
        if (event->source() != this) {
            event->ignore();
            return;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPoint position = event->position().toPoint();
#else
        const QPoint position = event->pos();
#endif
        int target = count();
        if (QListWidgetItem *over = itemAt(position)) {
            const QRect rect = visualItemRect(over);
            const bool after = viewMode() == QListView::ListMode
                ? position.y() > rect.center().y()
                : position.x() > rect.center().x();
            target = row(over) + (after ? 1 : 0);
        }
        QList<QListWidgetItem *> moving;
        for (int index = 0; index < count(); ++index)
            if (item(index)->isSelected() && !item(index)->isHidden())
                moving.push_back(item(index));
        if (moving.isEmpty())
            return;
        QListWidgetItem *current = currentItem();
        for (QListWidgetItem *moved : moving) {
            const int from = row(moved);
            if (from < target)
                --target;
            takeItem(from);
        }
        for (QListWidgetItem *moved : moving) {
            insertItem(target++, moved);
            moved->setSelected(true);
        }
        if (current)
            setCurrentItem(current, QItemSelectionModel::NoUpdate);
        /* Copy keeps Qt from removing the source rows after this returns. */
        event->setDropAction(Qt::CopyAction);
        event->accept();
        if (reordered)
            reordered();
    }
};

} // namespace

ProjectPanel::ProjectPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("FluxMotionProjectPanel"));
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    outer->addLayout(layout, 1);

    auto *top = new QHBoxLayout;
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("FluxMotionProjectSearch"));
    search_->setClearButtonEnabled(true);
    search_->setPlaceholderText(fxm_tr("OBSTitles.SearchProjectPlaceholder"));
    top->addWidget(search_, 1);
    view_ = new QToolButton(this);
    view_->setAutoRaise(true);
    view_->setFocusPolicy(Qt::StrongFocus);
    view_->setFixedSize(fxm::ui::kDockBarButtonWidth, fxm::ui::kDockBarButtonHeight);
    view_->setIconSize(QSize(fxm::ui::kDockBarIconExtent, fxm::ui::kDockBarIconExtent));
    top->addWidget(view_);
    layout->addLayout(top);

    auto *list = new ProjectListWidget(this);
    list_ = list;
    list_->setObjectName(QStringLiteral("FluxMotionProjectItems"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setItemDelegate(new ProjectItemDelegate(list_));
    layout->addWidget(list_, 1);

    empty_ = new QLabel(fxm_tr("OBSTitles.NoTitlesOrGraphicsInThisProject"), this);
    empty_->setObjectName(QStringLiteral("FluxMotionProjectEmpty"));
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    layout->addWidget(empty_, 1);
    empty_->hide();

    size_row_ = new QWidget(this);
    auto *size_layout = new QVBoxLayout(size_row_);
    size_layout->setContentsMargins(0, 0, 0, 0);
    thumbnail_size_ = fxm::ui::add_thumbnail_size_row(
        size_layout, list_, QStringLiteral("project"),
        [this](int) { applyViewMetrics(); });
    layout->addWidget(size_row_);

    auto *toolbar = fxm::ui::make_dock_bar(this);
    const auto make_button = [toolbar](const char *icon_name, const QString &tooltip) {
        QToolButton *button = fxm::ui::add_dock_bar_button(toolbar, icon_name, tooltip);
        button->setProperty("fxmProjectIcon", QString::fromUtf8(icon_name));
        return button;
    };
    create_ = make_button("add.svg", fxm_tr("OBSTitles.NewTitle2"));
    duplicate_ = make_button("duplicate.svg", QStringLiteral("Duplicate"));
    rename_ = make_button("rename.svg", QStringLiteral("Rename"));
    remove_ = make_button("delete.svg", QStringLiteral("Delete"));
    fxm::ui::add_dock_bar_stretch(toolbar);
    import_ = make_button("import.svg", fxm_tr("OBSTitles.ImportTitle3"));
    export_ = make_button("export.svg", fxm_tr("OBSTitles.ExportTitle3"));
    insert_ = make_button("add-to-scene.svg",
                          QStringLiteral("Insert as title/graphic layer"));
    outer->addWidget(toolbar);

    setListView(panel_settings().value(view_settings_key(), false).toBool());
    connect(view_, &QToolButton::clicked, this, [this]() {
        setListView(!list_view_);
        panel_settings().setValue(view_settings_key(), list_view_);
    });
    fxm::ui::subscribe_canvas_background(this, [this]() { refreshThumbnails(); });
    list->reordered = [this]() {
        if (!rebuilding_ && reorder_handler_)
            reorder_handler_(itemOrder());
    };

    connect(search_, &QLineEdit::textChanged, this,
            [this](const QString &text) { applyFilter(text); });
    connect(list_, &QListWidget::itemSelectionChanged, this,
            [this]() { updateActions(); });
    connect(list_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) {
                if (item && open_handler_)
                    open_handler_(item->data(kIdRole).toString().toStdString());
            });
    connect(list_, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &position) { showContextMenu(position); });
    connect(create_, &QToolButton::clicked, this,
            [this]() { if (create_handler_) create_handler_(); });
    connect(duplicate_, &QToolButton::clicked, this,
            [this]() { if (duplicate_handler_) duplicate_handler_(selectedIds()); });
    connect(rename_, &QToolButton::clicked, this, [this]() {
        const auto ids = selectedIds();
        if (ids.size() == 1 && rename_handler_) rename_handler_(ids.front());
    });
    connect(remove_, &QToolButton::clicked, this,
            [this]() { if (delete_handler_) delete_handler_(selectedIds()); });
    connect(import_, &QToolButton::clicked, this,
            [this]() { if (import_handler_) import_handler_(); });
    connect(export_, &QToolButton::clicked, this,
            [this]() { if (export_handler_) export_handler_(selectedIds()); });
    connect(insert_, &QToolButton::clicked, this, [this]() {
        const auto ids = selectedIds();
        if (ids.size() == 1 && insert_handler_) insert_handler_(ids.front());
    });
    updateActions();
}

void ProjectPanel::setTitles(
    const std::vector<std::shared_ptr<Title>> &titles,
    const std::string &active_title_id)
{
    rebuilding_ = true;
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (const auto &title : titles) {
        if (!title)
            continue;
        const QString name = QString::fromStdString(title->name);
        auto *item = new QListWidgetItem(list_);
        item->setData(kIdRole, QString::fromStdString(title->id));
        item->setData(kNameRole, name);
        item->setData(kArtworkRole, fxm::ui::title_tile_artwork(*title, kArtworkWidth));
        apply_title_type(item, *title);
        if (title->id == active_title_id)
            list_->setCurrentItem(item);
    }
    rebuilding_ = false;
    applyViewMetrics();
    applyFilter(search_->text());
    updateActions();
}

QListWidgetItem *ProjectPanel::findItem(const std::string &title_id) const
{
    const QString id = QString::fromStdString(title_id);
    for (int row = 0; row < list_->count(); ++row) {
        QListWidgetItem *item = list_->item(row);
        if (item && item->data(kIdRole).toString() == id)
            return item;
    }
    return nullptr;
}

void ProjectPanel::updateTitleType(const Title &title)
{
    QListWidgetItem *item = findItem(title.id);
    if (item && apply_title_type(item, title))
        refreshThumbnail(item);
}

void ProjectPanel::updateTitlePreview(const Title &title)
{
    QListWidgetItem *item = findItem(title.id);
    if (!item)
        return;
    apply_title_type(item, title);
    item->setData(kArtworkRole, fxm::ui::title_tile_artwork(title, kArtworkWidth));
    refreshThumbnail(item);
}

void ProjectPanel::setListView(bool list_view)
{
    list_view_ = list_view;
    list_->setViewMode(list_view ? QListView::ListMode : QListView::IconMode);
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setDragEnabled(true);
    list_->viewport()->setAcceptDrops(true);
    list_->setDropIndicatorShown(true);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setHorizontalScrollBarPolicy(list_view ? Qt::ScrollBarAlwaysOff
                                                  : Qt::ScrollBarAsNeeded);
    const QString tooltip = list_view ? fxm_tr("OBSTitles.ShowAsThumbnails")
                                      : fxm_tr("OBSTitles.ShowAsList");
    view_->setProperty("fxmProjectIcon", list_view ? QStringLiteral("icon-view.svg")
                                                   : QStringLiteral("list-view.svg"));
    view_->setIcon(fxm::ui::stateful_icon(list_view ? "icon-view.svg" : "list-view.svg"));
    view_->setToolTip(tooltip);
    view_->setAccessibleName(tooltip);
    /* List rows have one fixed size, like the OBS dock. */
    size_row_->setVisible(!list_view);
    applyViewMetrics();
}

void ProjectPanel::applyViewMetrics()
{
    list_->setUniformItemSizes(true);
    if (list_view_) {
        list_->setSpacing(0);
        list_->setGridSize(QSize());
        list_->setIconSize(kListThumbnail);
    } else {
        const QSize tile = fxm::ui::title_tile_size(thumbnail_size_->value());
        list_->setSpacing(2);
        list_->setIconSize(tile);
        list_->setGridSize(fxm::ui::title_tile_cell(tile));
    }
    refreshThumbnails();
}

void ProjectPanel::refreshThumbnails()
{
    for (int row = 0; row < list_->count(); ++row)
        refreshThumbnail(list_->item(row));
    list_->doItemsLayout();
}

void ProjectPanel::refreshThumbnail(QListWidgetItem *item)
{
    if (!item)
        return;
    const QPixmap thumbnail = compose_thumbnail(*item, list_->iconSize(),
                                                devicePixelRatioF(), !list_view_);
    /* A selected item keeps its true colours instead of Qt's selection tint. */
    QIcon icon(thumbnail);
    icon.addPixmap(thumbnail, QIcon::Selected);
    item->setIcon(icon);
    item->setSizeHint(list_view_ ? QSize(0, kListRowHeight) : list_->gridSize());
}

void ProjectPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (!event)
        return;
    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::ApplicationPaletteChange ||
        event->type() == QEvent::StyleChange)
        refreshIcons();
}

void ProjectPanel::refreshIcons()
{
    for (QToolButton *button : {view_, create_, duplicate_, rename_, remove_,
                                import_, export_, insert_}) {
        if (!button) continue;
        const QByteArray icon_name =
            button->property("fxmProjectIcon").toString().toUtf8();
        if (!icon_name.isEmpty())
            button->setIcon(fxm::ui::stateful_icon(icon_name.constData()));
    }
    if (list_ && thumbnail_size_)
        refreshThumbnails();
}

void ProjectPanel::setActiveTitle(const std::string &title_id)
{
    if (QListWidgetItem *item = findItem(title_id)) {
        list_->setCurrentItem(item);
        list_->scrollToItem(item);
    }
}

std::vector<std::string> ProjectPanel::selectedIds() const
{
    std::vector<std::string> ids;
    for (QListWidgetItem *item : list_->selectedItems())
        if (item) ids.push_back(item->data(kIdRole).toString().toStdString());
    return ids;
}

std::vector<std::string> ProjectPanel::itemOrder() const
{
    std::vector<std::string> ids;
    ids.reserve(static_cast<std::size_t>(list_->count()));
    for (int row = 0; row < list_->count(); ++row) {
        if (const QListWidgetItem *item = list_->item(row))
            ids.push_back(item->data(kIdRole).toString().toStdString());
    }
    return ids;
}

void ProjectPanel::updateActions()
{
    const std::size_t count = selectedIds().size();
    duplicate_->setEnabled(count > 0);
    rename_->setEnabled(count == 1);
    remove_->setEnabled(count > 0 && list_->count() > 1);
    export_->setEnabled(count > 0);
    insert_->setEnabled(count == 1);
}

void ProjectPanel::applyFilter(const QString &query)
{
    const QString needle = query.trimmed();
    int visible = 0;
    for (int row = 0; row < list_->count(); ++row) {
        QListWidgetItem *item = list_->item(row);
        if (!item) continue;
        const bool match = needle.isEmpty() ||
            item->data(kNameRole).toString().contains(
                needle, Qt::CaseInsensitive);
        item->setHidden(!match);
        visible += match ? 1 : 0;
    }
    empty_->setText(list_->count() == 0
        ? fxm_tr("OBSTitles.NoTitlesOrGraphicsInThisProject")
        : fxm_tr("OBSTitles.NoProjectItemsMatchYourSearch"));
    empty_->setVisible(visible == 0);
    list_->setVisible(visible != 0);
}

void ProjectPanel::showContextMenu(const QPoint &position)
{
    QMenu menu(this);
    QAction *open = menu.addAction(fxm_icon("edit.svg"), fxm_tr("OBSTitles.Open"));
    QAction *create = menu.addAction(fxm_icon("add.svg"), fxm_tr("OBSTitles.NewTitle"));
    QAction *duplicate = menu.addAction(fxm_icon("duplicate.svg"), fxm_tr("OBSTitles.Duplicate"));
    QAction *rename = menu.addAction(fxm_icon("rename.svg"), fxm_tr("OBSTitles.Rename"));
    QAction *remove = menu.addAction(fxm_icon("delete.svg"), fxm_tr("OBSTitles.Delete"));
    menu.addSeparator();
    QAction *import = menu.addAction(fxm_icon("import.svg"), fxm_tr("OBSTitles.ImportTitle"));
    QAction *export_action = menu.addAction(fxm_icon("export.svg"), fxm_tr("OBSTitles.ExportTitle"));
    QAction *insert_action = menu.addAction(
        fxm_icon("add-to-scene.svg"),
        fxm_tr("OBSTitles.InsertAsTitleGraphicLayer"));
    const auto ids = selectedIds();
    open->setEnabled(ids.size() == 1);
    duplicate->setEnabled(!ids.empty());
    rename->setEnabled(ids.size() == 1);
    remove->setEnabled(!ids.empty() && list_->count() > 1);
    export_action->setEnabled(!ids.empty());
    insert_action->setEnabled(ids.size() == 1);
    QAction *chosen = menu.exec(list_->viewport()->mapToGlobal(position));
    if (chosen == open && open_handler_) open_handler_(ids.front());
    else if (chosen == create && create_handler_) create_handler_();
    else if (chosen == duplicate && duplicate_handler_) duplicate_handler_(ids);
    else if (chosen == rename && rename_handler_) rename_handler_(ids.front());
    else if (chosen == remove && delete_handler_) delete_handler_(ids);
    else if (chosen == import && import_handler_) import_handler_();
    else if (chosen == export_action && export_handler_) export_handler_(ids);
    else if (chosen == insert_action && insert_handler_) insert_handler_(ids.front());
}

} // namespace fxm::editor
