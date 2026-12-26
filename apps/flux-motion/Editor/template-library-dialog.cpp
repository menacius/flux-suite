#include "template-library-dialog.h"

#include "builtin-templates.h"
#include "fxm-title-tile.h"
#include "title-data.h"
#include "title-assets.h"
#include "title-localization.h"
#include "title-preview-renderer.h"

#include <QApplication>
#include <QBuffer>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressDialog>
#include <QCoreApplication>
#include <QEventLoop>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QDialogButtonBox>

#include <algorithm>

namespace fxm::templates_ui {
namespace {

constexpr int kPathRole = Qt::UserRole;
constexpr int kSubtitleRole = Qt::UserRole + 1;
constexpr int kBadgeRole = Qt::UserRole + 2;
constexpr int kFavoriteRole = Qt::UserRole + 3;
constexpr int kSectionRole = Qt::UserRole + 4;
constexpr int kCountRole = Qt::UserRole + 5;
constexpr int kTypeIconRole = Qt::UserRole + 6;
constexpr int kSceneWindowsRole = Qt::UserRole + 7;

constexpr int kMinCard = 150;
constexpr int kMaxCard = 360;
constexpr int kDefaultCard = 224;
constexpr int kThumbStoreWidth = 640;

struct Entry {
    QString path;
    QString key; /* path relative to the library root, for favourites */
    QString title, description, creator, created;
    QString series, type;
    QStringList fields;
    int scene_windows = 0;
    bool loops = false;
    bool stinger = false;
    bool virtual_set = false;
    bool editable_text = false;
    bool built_in = false;
    QPixmap shot; /* transparent where the graphic is */
};

QString trimmed_or(const QString &value, const QString &fallback)
{
    const QString result = value.trimmed();
    return result.isEmpty() ? fallback : result;
}

Entry read_entry(const QDir &root, const QString &path)
{
    Entry entry;
    entry.path = path;
    entry.key = root.relativeFilePath(path);
    entry.title = QFileInfo(path).completeBaseName();
    QJsonObject document;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        document = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject meta = document.value(QStringLiteral("metadata")).toObject();
    auto field = [&](const char *name) {
        const QString key = QString::fromLatin1(name);
        return meta.value(key).toString(document.value(key).toString()).trimmed();
    };
    entry.title = trimmed_or(meta.value(QStringLiteral("title")).toString(
        document.value(QStringLiteral("template_title")).toString()), entry.title);
    entry.description = field("description");
    entry.creator = field("creator");
    entry.created = field("creation_date").left(10);
    QString category = field("category");
    /* Older libraries used the first physical folder as the category. */
    if (category.isEmpty() && entry.key.contains(QLatin1Char('/')))
        category = entry.key.section(QLatin1Char('/'), 0, 0);
    const QString other = fxm_tr("OBSTitles.TemplateUncategorized");
    entry.series = trimmed_or(field("collection"), trimmed_or(category, other));
    entry.type = trimmed_or(field("subcategory"), trimmed_or(category, other));
    entry.built_in = entry.creator == QStringLiteral("Flux Motion");

    const QJsonObject title = document.value(QStringLiteral("title")).toObject();
    entry.loops = title.value(QStringLiteral("playback_mode")).toInt() == 1;
    entry.stinger = title.value(QStringLiteral("graphic_type")).toInt() ==
        static_cast<int>(TitleGraphicType::Stinger);
    for (const QJsonValue &value : title.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject layer = value.toObject();
        if (layer.value(QStringLiteral("use_as_scene_mask")).toBool() ||
            layer.value(QStringLiteral("material_emissive_scene")).toBool())
            ++entry.scene_windows;
        for (const QJsonValue &edit : layer.value(QStringLiteral("object3d_material_edits")).toArray())
            entry.scene_windows += edit.toObject().value(QStringLiteral("emission_scene")).toBool() ? 1 : 0;
        if (is_virtual_set_model(
                layer.value(QStringLiteral("object3d_model_path")).toString().toStdString()))
            entry.virtual_set = true;
        const int layer_type = layer.value(QStringLiteral("type")).toInt();
        if (layer.value(QStringLiteral("expose_text")).toBool() &&
            (layer_type == static_cast<int>(LayerType::Text) ||
             layer_type == static_cast<int>(LayerType::Ticker)))
            entry.editable_text = true;
        if (layer.value(QStringLiteral("expose_text")).toBool())
            entry.fields << layer.value(QStringLiteral("name")).toString();
    }

    QJsonObject shot = meta.value(QStringLiteral("screenshot")).toObject();
    if (shot.isEmpty())
        shot = document.value(QStringLiteral("screenshot")).toObject();
    QPixmap pixmap;
    if (pixmap.loadFromData(QByteArray::fromBase64(
            shot.value(QStringLiteral("data_base64")).toString().toLatin1()), "PNG"))
        entry.shot = pixmap.width() > kThumbStoreWidth
            ? pixmap.scaledToWidth(kThumbStoreWidth, Qt::SmoothTransformation) : pixmap;
    return entry;
}

QList<Entry> scan(const QString &root_path)
{
    QList<Entry> entries;
    const QDir root(root_path);
    QDirIterator it(root_path, {QStringLiteral("*.fxmt"), QStringLiteral("*.fxmp"),
                                QStringLiteral("*.json")},
                    QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext())
        entries.push_back(read_entry(root, it.next()));
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        const int series = QString::compare(a.series, b.series, Qt::CaseInsensitive);
        return series != 0 ? series < 0
            : QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
    });
    return entries;
}

/* Transparent graphics are shown over a neutral "programme" backdrop, so that
 * both white and dark artwork stay readable. */
void paint_preview(QPainter &painter, const QRectF &area, const QPixmap &shot,
                   qreal radius)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(area, radius, radius);
    painter.setClipPath(clip);
    QLinearGradient backdrop(area.topLeft(), area.bottomRight());
    backdrop.setColorAt(0.0, QColor(92, 104, 118));
    backdrop.setColorAt(1.0, QColor(52, 60, 72));
    painter.fillRect(area, backdrop);
    if (!shot.isNull()) {
        const QSizeF size = QSizeF(shot.size()).scaled(area.size(), Qt::KeepAspectRatio);
        painter.drawPixmap(QRectF(area.center() - QPointF(size.width(), size.height()) / 2.0, size),
                           shot, QRectF(shot.rect()));
    }
    painter.restore();
}

class CardDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    int card_width = kDefaultCard;
    bool list = false;
    const QHash<QString, QPixmap> *shots = nullptr;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        const int text = option.fontMetrics.height();
        if (list)
            return QSize(200, std::max(62, text * 2 + 18));
        return QSize(card_width + 12, card_width * 9 / 16 + text * 2 + 30);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QPalette &palette = option.palette;
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const QRectF card = QRectF(option.rect).adjusted(3, 3, -3, -3);

        QColor fill = palette.color(QPalette::Button);
        if (hovered)
            fill = fill.lighter(115);
        if (selected) {
            fill = palette.color(QPalette::Highlight);
            fill.setAlpha(70);
        }
        painter->setPen(selected ? QPen(palette.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));
        painter->setBrush(fill);
        painter->drawRoundedRect(card, 8, 8);

        const QString path = index.data(kPathRole).toString();
        const QPixmap shot = shots ? shots->value(path) : QPixmap();
        const int line = option.fontMetrics.height();
        QRectF thumb, name, sub;
        if (list) {
            const qreal h = card.height() - 10;
            thumb = QRectF(card.left() + 5, card.top() + 5, h * 16 / 9, h);
            name = QRectF(thumb.right() + 10, card.center().y() - line, card.right() - thumb.right() - 42, line);
            sub = name.translated(0, line);
        } else {
            thumb = QRectF(card.left() + 4, card.top() + 4, card.width() - 8, (card.width() - 8) * 9 / 16);
            name = QRectF(thumb.left() + 4, thumb.bottom() + 6, thumb.width() - 8, line);
            sub = name.translated(0, line + 1);
        }
        paint_preview(*painter, thumb, shot, 6);

        const QString badge = index.data(kBadgeRole).toString();
        if (!badge.isEmpty() && !list) {
            QFont small = option.font;
            small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.82));
            const QFontMetrics metrics(small);
            const QRectF tag(thumb.right() - metrics.horizontalAdvance(badge) - 18, thumb.top() + 6,
                             metrics.horizontalAdvance(badge) + 12, metrics.height() + 4);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(0, 0, 0, 175));
            painter->drawRoundedRect(tag, 4, 4);
            painter->setFont(small);
            painter->setPen(Qt::white);
            painter->drawText(tag, Qt::AlignCenter, badge);
        }
        const QByteArray type_icon = index.data(kTypeIconRole).toString().toUtf8();
        const bool scene_windows = index.data(kSceneWindowsRole).toInt() > 0;
        int star_left = int(thumb.left()) + 6;
        if (list) {
            fxm_icon(type_icon.constData()).paint(painter,
                QRect(int(card.right()) - 24, int(card.center().y()) - 8, 16, 16));
        } else if (!scene_windows) {
            /* The type badge of the dock tiles; scene window cards go without. */
            const QRect tag(star_left, int(thumb.top()) + 6,
                            fxm::ui::kTitleTileBadge, fxm::ui::kTitleTileBadge);
            fxm::ui::paint_title_tile_badge(*painter, tag,
                fxm_icon(type_icon.constData(), QColor(Qt::white)));
            star_left = tag.right() + 5;
        }
        if (index.data(kFavoriteRole).toBool()) {
            const QRect star(star_left, int(thumb.top()) + 8, 16, 16);
            fxm_icon("star-filled.svg", QColor(255, 202, 74)).paint(painter, star);
        }

        QFont bold = option.font;
        bold.setBold(true);
        painter->setFont(bold);
        painter->setPen(palette.color(QPalette::Text));
        painter->drawText(name, Qt::AlignLeft | Qt::AlignVCenter,
            QFontMetrics(bold).elidedText(index.data(Qt::DisplayRole).toString(),
                                          Qt::ElideRight, int(name.width())));
        painter->setFont(option.font);
        QColor muted = palette.color(QPalette::Text);
        muted.setAlpha(150);
        painter->setPen(muted);
        painter->drawText(sub, Qt::AlignLeft | Qt::AlignVCenter,
            option.fontMetrics.elidedText(index.data(kSubtitleRole).toString(),
                                          Qt::ElideRight, int(sub.width())));
        painter->restore();
    }
};

/* Section headers and "name ........ count" rows. */
class SidebarDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const bool header = index.data(kSectionRole).toString().isEmpty();
        return QSize(120, option.fontMetrics.height() + (header ? 20 : 12));
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QPalette &palette = option.palette;
        const QRect row = option.rect.adjusted(2, 1, -2, -1);
        QColor text = palette.color(QPalette::Text);
        if (index.data(kSectionRole).toString().isEmpty()) {
            QFont font = option.font;
            font.setBold(true);
            font.setCapitalization(QFont::AllUppercase);
            font.setPointSizeF(std::max(7.0, font.pointSizeF() * 0.85));
            text.setAlpha(130);
            painter->setFont(font);
            painter->setPen(text);
            painter->drawText(row.adjusted(8, 0, 0, -3), Qt::AlignLeft | Qt::AlignBottom,
                              index.data().toString());
        } else {
            const bool selected = option.state & QStyle::State_Selected;
            if (selected || (option.state & QStyle::State_MouseOver)) {
                QColor fill = palette.color(selected ? QPalette::Highlight : QPalette::Button);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                painter->drawRoundedRect(row, 6, 6);
                if (selected)
                    text = palette.color(QPalette::HighlightedText);
            }
            painter->setFont(option.font);
            painter->setPen(text);
            painter->drawText(row.adjusted(10, 0, -34, 0), Qt::AlignLeft | Qt::AlignVCenter,
                option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight,
                                              row.width() - 44));
            text.setAlpha(140);
            painter->setPen(text);
            painter->drawText(row.adjusted(0, 0, -9, 0), Qt::AlignRight | Qt::AlignVCenter,
                              QString::number(index.data(kCountRole).toInt()));
        }
        painter->restore();
    }
};

/* Cards can be dragged onto the titles dock, which imports the file. */
class CardList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    /* Always a copy: a move would drop the card from the library. */
    void startDrag(Qt::DropActions) override { QListWidget::startDrag(Qt::CopyAction); }

    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
    {
        auto *mime = new QMimeData;
        QList<QUrl> urls;
        for (const QListWidgetItem *item : items)
            urls << QUrl::fromLocalFile(item->data(kPathRole).toString());
        mime->setUrls(urls);
        return mime;
    }
};

class LibraryDialog : public QDialog {
public:
    LibraryDialog(QWidget *parent, QString root_path, LibraryHost host)
        : QDialog(parent), root_(std::move(root_path)), host_(std::move(host))
    {
        setObjectName(QStringLiteral("FluxMotionTemplateLibrary"));
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(fxm_tr("OBSTitles.TemplatesLibrary"));
        fxm_apply_brand_icon(this);
        setWindowFlag(Qt::WindowMaximizeButtonHint, true);
        resize(1180, 700);

        QSettings settings = library_settings();
        const QStringList favorites = settings.value(QStringLiteral("favorites")).toStringList();
        favorites_ = QSet<QString>(favorites.begin(), favorites.end());
        section_ = settings.value(QStringLiteral("section"), QStringLiteral("all")).toString();

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(14, 14, 14, 12);
        layout->setSpacing(10);
        layout->addLayout(build_header(settings));

        splitter_ = new QSplitter(Qt::Horizontal, this);
        splitter_->setChildrenCollapsible(false);
        splitter_->addWidget(build_sidebar());
        splitter_->addWidget(build_grid());
        splitter_->addWidget(build_details());
        splitter_->setStretchFactor(1, 1);
        splitter_->setSizes({190, 660, 320});
        splitter_->restoreState(settings.value(QStringLiteral("splitter")).toByteArray());
        layout->addWidget(splitter_, 1);

        auto *footer = new QHBoxLayout;
        count_ = new QLabel(this);
        count_->setEnabled(false);
        footer->addWidget(count_, 1);
        footer->addWidget(build_size_row());
        footer->addSpacing(8);
        auto *buttons = new QDialogButtonBox(this);
        QPushButton *close = buttons->addButton(fxm_tr("OBSTitles.Close"), QDialogButtonBox::RejectRole);
        close->setAutoDefault(false);
        connect(close, &QPushButton::clicked, this, &QWidget::close);
        footer->addWidget(buttons);
        layout->addLayout(footer);

        auto *find = new QShortcut(QKeySequence::Find, this);
        connect(find, &QShortcut::activated, this, [this]() {
            search_->setFocus();
            search_->selectAll();
        });
        auto *remove = new QShortcut(QKeySequence::Delete, grid_);
        remove->setContext(Qt::WidgetShortcut);
        connect(remove, &QShortcut::activated, this, [this]() { delete_current(); });

        restoreGeometry(settings.value(QStringLiteral("geometry")).toByteArray());
        reload();
        search_->setFocus();
    }

    ~LibraryDialog() override
    {
        QSettings settings = library_settings();
        settings.setValue(QStringLiteral("geometry"), saveGeometry());
        settings.setValue(QStringLiteral("splitter"), splitter_->saveState());
        settings.setValue(QStringLiteral("section"), section_);
        settings.setValue(QStringLiteral("cardWidth"), size_->value());
        settings.setValue(QStringLiteral("listView"), list_toggle_->isChecked());
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == search_ && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Down) {
                grid_->setFocus();
                return true;
            }
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                use_current();
                return true;
            }
            if (key->key() == Qt::Key_Escape && !search_->text().isEmpty()) {
                search_->clear();
                return true;
            }
        }
        if (watched == grid_ && event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                use_current();
                return true;
            }
        }
        return QDialog::eventFilter(watched, event);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QDialog::resizeEvent(event);
        update_preview();
    }

private:
    static QSettings library_settings()
    {
        return QSettings(QStringLiteral("FluxMotion"), QStringLiteral("TemplateLibrary"));
    }

    static QToolButton *icon_button(QWidget *parent, const char *icon, const QString &tooltip)
    {
        auto *button = new QToolButton(parent);
        button->setIcon(fxm_icon(icon));
        button->setIconSize(QSize(18, 18));
        button->setAutoRaise(true);
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
        return button;
    }

    QHBoxLayout *build_header(const QSettings &settings)
    {
        auto *row = new QHBoxLayout;
        row->setSpacing(10);
        auto *heading = new QLabel(fxm_tr("OBSTitles.TemplatesLibrary"), this);
        QFont font = heading->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 1.45);
        heading->setFont(font);
        row->addWidget(heading);
        row->addSpacing(8);

        search_ = new QLineEdit(this);
        search_->setPlaceholderText(fxm_tr("OBSTitles.TemplateSearchPlaceholder"));
        search_->setClearButtonEnabled(true);
        search_->setMinimumHeight(30);
        search_->installEventFilter(this);
        connect(search_, &QLineEdit::textChanged, this, [this]() { fill_grid(); });
        row->addWidget(search_, 1);

        list_toggle_ = icon_button(this, "list-view.svg", fxm_tr("OBSTitles.ListViewTooltip"));
        list_toggle_->setCheckable(true);
        list_toggle_->setChecked(settings.value(QStringLiteral("listView"), false).toBool());
        connect(list_toggle_, &QToolButton::toggled, this, [this]() { apply_view(); });
        row->addWidget(list_toggle_);

        auto *folder = icon_button(this, "folder-open.svg", fxm_tr("OBSTitles.TemplateOpenFolder"));
        connect(folder, &QToolButton::clicked, this, [this]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(root_));
        });
        row->addWidget(folder);
        return row;
    }

    /* The zoom control of the dock panels, also driven by Ctrl+wheel. */
    QWidget *build_size_row()
    {
        size_row_ = new QWidget(this);
        auto *row = new QHBoxLayout(size_row_);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        const auto zoom_icon = [this, row](const char *file_name) {
            auto *label = new QLabel(size_row_);
            label->setPixmap(fxm_icon(file_name).pixmap(QSize(14, 14)));
            row->addWidget(label);
        };
        zoom_icon("zoom-out.svg");
        size_ = new QSlider(Qt::Horizontal, size_row_);
        size_->setRange(kMinCard, kMaxCard);
        size_->setPageStep(16);
        size_->setValue(library_settings()
            .value(QStringLiteral("cardWidth"), kDefaultCard).toInt());
        size_->setFixedWidth(140);
        fxm::ui::style_zoom_slider(size_);
        size_->setToolTip(fxm_tr("OBSTitles.TemplateCardSize"));
        size_->setAccessibleName(fxm_tr("OBSTitles.TemplateCardSize"));
        connect(size_, &QSlider::valueChanged, this, [this]() { apply_view(); });
        row->addWidget(size_);
        zoom_icon("zoom-in.svg");
        grid_->viewport()->installEventFilter(new fxm::ui::ThumbnailWheelZoom(size_));
        return size_row_;
    }

    QWidget *build_sidebar()
    {
        sidebar_ = new QListWidget(this);
        sidebar_->setItemDelegate(new SidebarDelegate(sidebar_));
        sidebar_->setFrameShape(QFrame::NoFrame);
        sidebar_->setMouseTracking(true);
        sidebar_->setMinimumWidth(160);
        sidebar_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(sidebar_, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *item) {
            if (!item || item->data(kSectionRole).toString().isEmpty())
                return;
            section_ = item->data(kSectionRole).toString();
            fill_grid();
        });
        return sidebar_;
    }

    QWidget *build_grid()
    {
        stack_ = new QStackedWidget(this);
        grid_ = new CardList(stack_);
        delegate_ = new CardDelegate(grid_);
        delegate_->shots = &shots_;
        grid_->setItemDelegate(delegate_);
        grid_->setMouseTracking(true);
        grid_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        grid_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        grid_->setDragEnabled(true);
        grid_->setDragDropMode(QAbstractItemView::DragOnly);
        grid_->setContextMenuPolicy(Qt::CustomContextMenu);
        grid_->installEventFilter(this);
        connect(grid_, &QListWidget::currentItemChanged, this, [this]() { update_details(); });
        connect(grid_, &QListWidget::itemDoubleClicked, this, [this]() { use_current(); });
        connect(grid_, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &position) { show_menu(position); });
        stack_->addWidget(grid_);
        empty_ = new QLabel(fxm_tr("OBSTitles.TemplateNoMatches"), stack_);
        empty_->setAlignment(Qt::AlignCenter);
        empty_->setWordWrap(true);
        empty_->setEnabled(false);
        stack_->addWidget(empty_);
        return stack_;
    }

    QWidget *build_details()
    {
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setMinimumWidth(280);
        details_ = new QWidget(scroll);
        auto *layout = new QVBoxLayout(details_);
        layout->setContentsMargins(8, 0, 4, 0);
        layout->setSpacing(9);

        preview_ = new QLabel(details_);
        preview_->setAlignment(Qt::AlignCenter);
        preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        layout->addWidget(preview_);

        auto text_label = [this, layout]() {
            auto *label = new QLabel(details_);
            label->setWordWrap(true);
            label->setTextFormat(Qt::PlainText);
            layout->addWidget(label);
            return label;
        };
        name_ = text_label();
        QFont big = name_->font();
        big.setBold(true);
        big.setPointSizeF(big.pointSizeF() * 1.3);
        name_->setFont(big);
        kind_ = text_label();
        kind_->setEnabled(false);
        description_ = text_label();

        use_ = new QPushButton(host_.use_label, details_);
        use_->setIcon(fxm_icon("add.svg", palette().color(QPalette::HighlightedText)));
        use_->setMinimumHeight(36);
        use_->setDefault(false);
        use_->setAutoDefault(false);
        use_->setStyleSheet(QStringLiteral(
            "QPushButton{background:palette(highlight);color:palette(highlighted-text);"
            "border:0;border-radius:6px;font-weight:bold;padding:6px 12px;}"
            "QPushButton:disabled{background:palette(button);}"));
        connect(use_, &QPushButton::clicked, this, [this]() { use_current(); });
        layout->addWidget(use_);

        auto *actions = new QHBoxLayout;
        actions->setSpacing(4);
        favorite_ = icon_button(details_, "star.svg", fxm_tr("OBSTitles.TemplateFavorite"));
        connect(favorite_, &QToolButton::clicked, this, [this]() { toggle_favorite(); });
        actions->addWidget(favorite_);
        edit_ = icon_button(details_, "edit.svg", fxm_tr("OBSTitles.EditTemplateMetadata"));
        edit_->setVisible(static_cast<bool>(host_.edit));
        connect(edit_, &QToolButton::clicked, this, [this]() { edit_current(); });
        actions->addWidget(edit_);
        delete_ = icon_button(details_, "delete.svg", fxm_tr("OBSTitles.DeleteTemplate"));
        connect(delete_, &QToolButton::clicked, this, [this]() { delete_current(); });
        actions->addWidget(delete_);
        actions->addStretch(1);
        layout->addLayout(actions);

        scenes_ = text_label();
        scenes_->setStyleSheet(QStringLiteral(
            "QLabel{background:palette(button);border-left:3px solid palette(highlight);"
            "padding:8px;}"));
        fields_ = text_label();
        info_ = text_label();
        info_->setEnabled(false);
        layout->addStretch(1);
        scroll->setWidget(details_);
        return scroll;
    }

    const Entry *current() const
    {
        const QListWidgetItem *item = grid_->currentItem();
        if (!item)
            return nullptr;
        const QString path = item->data(kPathRole).toString();
        for (const Entry &entry : entries_)
            if (entry.path == path)
                return &entry;
        return nullptr;
    }

    bool in_section(const Entry &entry, const QString &section) const
    {
        if (section == QStringLiteral("favorites"))
            return favorites_.contains(entry.key);
        if (section.startsWith(QStringLiteral("series:")))
            return entry.series == section.mid(7);
        if (section.startsWith(QStringLiteral("type:")))
            return entry.type == section.mid(5);
        return true;
    }

    void reload()
    {
        const QString keep = grid_->currentItem()
            ? grid_->currentItem()->data(kPathRole).toString() : QString();
        entries_ = scan(root_);
        shots_.clear();
        for (const Entry &entry : entries_)
            shots_.insert(entry.path, entry.shot);
        fill_sidebar();
        apply_view();
        fill_grid(keep);
    }

    void fill_sidebar()
    {
        const QSignalBlocker blocker(sidebar_);
        sidebar_->clear();
        QListWidgetItem *chosen = nullptr;
        auto header = [this](const QString &text) {
            auto *item = new QListWidgetItem(text, sidebar_);
            item->setFlags(Qt::NoItemFlags);
        };
        auto row = [this, &chosen](const QString &text, const QString &section) {
            auto *item = new QListWidgetItem(text, sidebar_);
            item->setData(kSectionRole, section);
            item->setData(kCountRole, int(std::count_if(entries_.begin(), entries_.end(),
                [this, &section](const Entry &e) { return in_section(e, section); })));
            if (section == section_)
                chosen = item;
        };
        row(fxm_tr("OBSTitles.TemplateAll"), QStringLiteral("all"));
        row(fxm_tr("OBSTitles.TemplateFavorites"), QStringLiteral("favorites"));
        QStringList series, types;
        for (const Entry &entry : entries_) {
            if (!series.contains(entry.series))
                series << entry.series;
            if (!types.contains(entry.type))
                types << entry.type;
        }
        series.sort(Qt::CaseInsensitive);
        types.sort(Qt::CaseInsensitive);
        header(fxm_tr("OBSTitles.TemplateSeries"));
        for (const QString &name : series)
            row(name, QStringLiteral("series:") + name);
        header(fxm_tr("OBSTitles.TemplateTypes"));
        for (const QString &name : types)
            row(name, QStringLiteral("type:") + name);
        if (!chosen) {
            section_ = QStringLiteral("all");
            chosen = sidebar_->item(0);
        }
        sidebar_->setCurrentItem(chosen);
    }

    bool matches_search(const Entry &entry) const
    {
        const QString haystack = (QStringList{entry.title, entry.description, entry.series,
                                              entry.type, entry.creator} + entry.fields)
            .join(QLatin1Char(' ')) +
            (entry.scene_windows ? QStringLiteral(" scene mask window") : QString()) +
            (entry.loops ? QStringLiteral(" loop") : QString());
        for (const QString &word : search_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (!haystack.contains(word, Qt::CaseInsensitive))
                return false;
        return true;
    }

    static TitleGraphicType type_for(const Entry &entry)
    {
        if (entry.stinger)
            return TitleGraphicType::Stinger;
        if (entry.virtual_set)
            return TitleGraphicType::VirtualSet;
        if (entry.scene_windows)
            return TitleGraphicType::Mask;
        return entry.editable_text ? TitleGraphicType::Title : TitleGraphicType::Graphic;
    }

    static QString badge_for(const Entry &entry)
    {
        if (entry.scene_windows)
            return fxm_tr("OBSTitles.TemplateBadgeScenesFormat").arg(entry.scene_windows);
        if (entry.stinger)
            return fxm_tr("OBSTitles.GraphicTypeStinger");
        return entry.loops ? fxm_tr("OBSTitles.Loop") : QString();
    }

    void fill_grid(QString keep = QString())
    {
        if (keep.isEmpty() && grid_->currentItem())
            keep = grid_->currentItem()->data(kPathRole).toString();
        {
            const QSignalBlocker blocker(grid_);
            grid_->clear();
            QListWidgetItem *chosen = nullptr;
            /* A search looks through the whole library. */
            const bool searching = !search_->text().trimmed().isEmpty();
            for (const Entry &entry : entries_) {
                if (!(searching ? matches_search(entry) : in_section(entry, section_)))
                    continue;
                auto *item = new QListWidgetItem(entry.title, grid_);
                item->setData(kPathRole, entry.path);
                item->setData(kSubtitleRole, entry.series + QStringLiteral("  ·  ") + entry.type);
                item->setData(kBadgeRole, badge_for(entry));
                item->setData(kTypeIconRole, QString::fromUtf8(title_type_icon_name(type_for(entry))));
                item->setData(kSceneWindowsRole, entry.scene_windows);
                item->setData(kFavoriteRole, favorites_.contains(entry.key));
                item->setToolTip(entry.description);
                if (entry.path == keep)
                    chosen = item;
            }
            if (!chosen && grid_->count() > 0)
                chosen = grid_->item(0);
            if (chosen)
                grid_->setCurrentItem(chosen);
        }
        stack_->setCurrentWidget(grid_->count() > 0 ? static_cast<QWidget *>(grid_) : empty_);
        empty_->setText(search_->text().trimmed().isEmpty() && section_ == QStringLiteral("favorites")
            ? fxm_tr("OBSTitles.TemplateNoFavorites") : fxm_tr("OBSTitles.TemplateNoMatches"));
        count_->setText(fxm_tr("OBSTitles.TemplateCountFormat").arg(grid_->count()).arg(entries_.size()));
        if (grid_->currentItem())
            grid_->scrollToItem(grid_->currentItem());
        update_details();
    }

    void apply_view()
    {
        const bool list = list_toggle_->isChecked();
        delegate_->list = list;
        delegate_->card_width = size_->value();
        size_row_->setVisible(!list);
        list_toggle_->setIcon(fxm_icon(list ? "icon-view.svg" : "list-view.svg"));
        list_toggle_->setToolTip(fxm_tr(list ? "OBSTitles.IconViewTooltip"
                                             : "OBSTitles.ListViewTooltip"));
        grid_->setViewMode(list ? QListView::ListMode : QListView::IconMode);
        grid_->setResizeMode(QListView::Adjust);
        grid_->setMovement(QListView::Static);
        grid_->setDragEnabled(true);
        grid_->setSpacing(list ? 1 : 3);
        grid_->setUniformItemSizes(true);
        grid_->doItemsLayout();
    }

    void update_preview()
    {
        if (!preview_)
            return;
        const Entry *entry = current();
        const int width = std::max(120, preview_->width());
        const int height = width * 9 / 16;
        preview_->setFixedHeight(height);
        if (!entry) {
            preview_->clear();
            return;
        }
        const qreal ratio = devicePixelRatioF();
        QPixmap canvas(QSize(width, height) * ratio);
        canvas.setDevicePixelRatio(ratio);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        paint_preview(painter, QRectF(0, 0, width, height), entry->shot, 8);
        painter.end();
        preview_->setPixmap(canvas);
    }

    void update_details()
    {
        const Entry *entry = current();
        details_->setVisible(entry != nullptr);
        if (!entry)
            return;
        name_->setText(entry->title);
        kind_->setText(entry->series + QStringLiteral("  ·  ") + entry->type +
                       (entry->loops ? QStringLiteral("  ·  ") + fxm_tr("OBSTitles.Loop")
                                     : QString()));
        description_->setText(entry->description);
        description_->setVisible(!entry->description.isEmpty());
        scenes_->setVisible(entry->scene_windows > 0);
        scenes_->setText(fxm_tr("OBSTitles.TemplateSceneHintFormat").arg(entry->scene_windows));
        QStringList fields = entry->fields.mid(0, 10);
        if (entry->fields.size() > fields.size())
            fields << QStringLiteral("…");
        fields_->setVisible(!fields.isEmpty());
        fields_->setText(fxm_tr("OBSTitles.TemplateEditableFields") + QStringLiteral("\n•  ") +
                         fields.join(QStringLiteral("\n•  ")));
        QStringList info;
        if (!entry->creator.isEmpty())
            info << fxm_tr("OBSTitles.TemplateCreatorLabel") + QLatin1Char(' ') + entry->creator;
        if (!entry->created.isEmpty())
            info << fxm_tr("OBSTitles.TemplateCreationDateLabel") + QLatin1Char(' ') + entry->created;
        info_->setText(info.join(QLatin1Char('\n')));
        const bool favorite = favorites_.contains(entry->key);
        favorite_->setIcon(favorite ? fxm_icon("star-filled.svg", QColor(255, 202, 74))
                                    : fxm_icon("star.svg"));
        /* Built-ins are restored on the next opening, so deleting them is not offered. */
        delete_->setEnabled(!entry->built_in);
        delete_->setToolTip(fxm_tr(entry->built_in ? "OBSTitles.TemplateBuiltInDelete"
                                                   : "OBSTitles.DeleteTemplate"));
        update_preview();
    }

    void toggle_favorite()
    {
        const Entry *entry = current();
        if (!entry)
            return;
        if (!favorites_.remove(entry->key))
            favorites_.insert(entry->key);
        library_settings().setValue(QStringLiteral("favorites"), QStringList(favorites_.values()));
        const QString keep = entry->path;
        fill_sidebar();
        fill_grid(keep);
    }

    void use_current()
    {
        const Entry *entry = current();
        if (entry && host_.use && host_.use(this, QString(entry->path)))
            close();
    }

    void edit_current()
    {
        const Entry *entry = current();
        if (entry && host_.edit && host_.edit(this, QString(entry->path)))
            reload();
    }

    void delete_current()
    {
        const Entry *entry = current();
        if (!entry || entry->built_in)
            return;
        const QString path = entry->path;
        if (QMessageBox::question(this, fxm_tr("OBSTitles.DeleteTemplate"),
                fxm_tr("OBSTitles.DeleteTemplateQuestionFormat").arg(entry->title),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
            return;
        if (!QFile::remove(path)) {
            QMessageBox::warning(this, fxm_tr("OBSTitles.DeleteTemplate"),
                                 fxm_tr("OBSTitles.DeleteTemplateFailed"));
            return;
        }
        reload();
    }

    void show_menu(const QPoint &position)
    {
        QListWidgetItem *item = grid_->itemAt(position);
        if (!item)
            return;
        grid_->setCurrentItem(item);
        const Entry *entry = current();
        if (!entry)
            return;
        QMenu menu(this);
        menu.addAction(fxm_icon("add.svg"), host_.use_label, this, [this]() { use_current(); });
        menu.addAction(fxm_icon("star.svg"), fxm_tr("OBSTitles.TemplateFavorite"), this,
                       [this]() { toggle_favorite(); });
        menu.addSeparator();
        if (host_.edit)
            menu.addAction(fxm_icon("edit.svg"), fxm_tr("OBSTitles.EditTemplateMetadata"), this,
                           [this]() { edit_current(); });
        const QString folder = QFileInfo(entry->path).absolutePath();
        menu.addAction(fxm_icon("folder-open.svg"), fxm_tr("OBSTitles.TemplateOpenFolder"), this,
                       [folder]() { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
        QAction *remove = menu.addAction(fxm_icon("delete.svg"), fxm_tr("OBSTitles.DeleteTemplate"),
                                         this, [this]() { delete_current(); });
        remove->setEnabled(!entry->built_in);
        menu.exec(grid_->viewport()->mapToGlobal(position));
    }

    QString root_;
    LibraryHost host_;
    QList<Entry> entries_;
    QHash<QString, QPixmap> shots_;
    QSet<QString> favorites_;
    QString section_;

    QLineEdit *search_ = nullptr;
    QSlider *size_ = nullptr;
    QWidget *size_row_ = nullptr;
    QToolButton *list_toggle_ = nullptr;
    QSplitter *splitter_ = nullptr;
    QListWidget *sidebar_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    CardList *grid_ = nullptr;
    CardDelegate *delegate_ = nullptr;
    QLabel *empty_ = nullptr;
    QLabel *count_ = nullptr;
    QWidget *details_ = nullptr;
    QLabel *preview_ = nullptr;
    QLabel *name_ = nullptr;
    QLabel *kind_ = nullptr;
    QLabel *description_ = nullptr;
    QLabel *scenes_ = nullptr;
    QLabel *fields_ = nullptr;
    QLabel *info_ = nullptr;
    QPushButton *use_ = nullptr;
    QToolButton *favorite_ = nullptr;
    QToolButton *edit_ = nullptr;
    QToolButton *delete_ = nullptr;
};

std::string built_in_screenshot(const Title &title)
{
    const double time = title.playback_mode == 2 ? title.pause_time
        : (title.playback_mode == 1 ? title.loop_start : title.duration * 0.5);
    const QImage image = render_title_to_image(
        title, std::clamp(time, 0.0, std::max(0.0, title.duration)));
    if (image.isNull())
        return {};
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!image.scaledToWidth(std::min(image.width(), 1920), Qt::SmoothTransformation)
             .save(&buffer, "PNG"))
        return {};
    return png.toBase64().toStdString();
}

} // namespace

void show_template_library(QWidget *parent, const QString &root_path, LibraryHost host)
{
    if (parent) {
        if (auto *open = parent->findChild<QDialog *>(
                QStringLiteral("FluxMotionTemplateLibrary"), Qt::FindDirectChildrenOnly)) {
            open->raise();
            open->activateWindow();
            return;
        }
    }
    /* The first opening writes every built-in template with its preview, which
     * takes a while: show a progress window only when there is work to do. */
    QPointer<QProgressDialog> progress_dialog;
    const auto report = [&progress_dialog, parent](int done, int total, const QString &what) {
        if (total <= 0)
            return;
        if (!progress_dialog) {
            progress_dialog = new QProgressDialog(parent);
            progress_dialog->setWindowTitle(QObject::tr("Template Library"));
            progress_dialog->setCancelButton(nullptr);
            progress_dialog->setWindowModality(Qt::ApplicationModal);
            progress_dialog->setMinimumDuration(0);
            progress_dialog->setAutoClose(false);
            progress_dialog->setAutoReset(false);
            progress_dialog->setMinimumWidth(420);
            progress_dialog->setRange(0, total);
            progress_dialog->show();
        }
        progress_dialog->setMaximum(total);
        progress_dialog->setLabelText(
            what.isEmpty()
                ? QObject::tr("Finishing the built-in templates...")
                : QObject::tr("Preparing built-in templates (first time only)...\n%1 of %2: %3")
                      .arg(std::min(done + 1, total)).arg(total).arg(what));
        progress_dialog->setValue(std::min(done, total));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    };
    fxm::templates::install_builtin_templates(root_path, built_in_screenshot, report);
    if (progress_dialog) {
        progress_dialog->close();
        progress_dialog->deleteLater();
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    auto *window = new LibraryDialog(parent, root_path, std::move(host));
    QApplication::restoreOverrideCursor();
    window->show();
    window->raise();
    window->activateWindow();
}

} // namespace fxm::templates_ui
