#include "fxm-inspector-widgets.h"
#include "title-localization.h"

#include "environment-map.h"
#include "fxm-modern-controls.h"
#include "title-assets.h"

#include <QAbstractSpinBox>
#include <QVBoxLayout>
#include <QToolButton>
#include <QSettings>
#include <QListWidget>
#include <QLabel>
#include <QHBoxLayout>
#include <QButtonGroup>
#include <QAbstractButton>
#include <QCache>
#include <QComboBox>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QFileInfo>
#include <QFloat16>
#include <QFormLayout>
#include <QGridLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QSvgRenderer>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int kPreviewMinHeight = 84;
constexpr int kPreviewMaxHeight = 176;
constexpr int kCaptionHeight = 34;
constexpr int kThumbnailEdge = 640;
constexpr int kPairTwoColumnSlack = 8;
constexpr int kPairFieldMinimum = 104;
constexpr int kFormFieldMinimum = 104;
constexpr int kFormFieldFloor = 40;
constexpr int kFormLabelCeiling = 140;
constexpr int kAxisFieldMinimum = 46;
constexpr int kShapeFieldMinimum = 46;
constexpr int kSliderMinimum = 56;

struct Thumbnail {
    QImage image;
    QSize source_size;
};

QImage hdr_thumbnail(const QString &path, QSize *source_size)
{
    QString error;
    const auto environment = fxm::environment::load_environment_image(path, &error);
    if (!environment || environment->radiance.empty())
        return {};
    const auto &levels = environment->radiance;
    std::size_t chosen = 0;
    while (chosen + 1 < levels.size() && levels[chosen + 1].width >= kThumbnailEdge / 2)
        ++chosen;
    const auto &level = levels[chosen];
    QImage image(level.width, level.height, QImage::Format_RGB32);
    for (int y = 0; y < level.height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < level.width; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * level.width + x) * 4;
            int channel[3];
            for (int c = 0; c < 3; ++c) {
                qfloat16 half;
                std::memcpy(&half, &level.texels[at + c], sizeof(half));
                const float linear = std::max(0.0f, static_cast<float>(half));
                /* Reinhard tone map, then display gamma. */
                const float mapped = std::pow(linear / (1.0f + linear), 1.0f / 2.2f);
                channel[c] = std::clamp(static_cast<int>(mapped * 255.0f + 0.5f), 0, 255);
            }
            line[x] = qRgb(channel[0], channel[1], channel[2]);
        }
    }
    if (source_size)
        *source_size = QSize(levels.front().width, levels.front().height);
    return image;
}

/* Selection changes reload the inspector often, so decoded thumbnails are kept
 * until the file's size or modification time changes. */
Thumbnail load_thumbnail(const QString &path)
{
    static QCache<QString, Thumbnail> cache(32);
    const QFileInfo info(path);
    const QString key = QStringLiteral("%1|%2|%3")
                            .arg(path)
                            .arg(info.size())
                            .arg(info.lastModified().toMSecsSinceEpoch());
    if (const Thumbnail *hit = cache.object(key))
        return *hit;

    Thumbnail result;
    const QString suffix = info.suffix().toLower();
    if (suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz")) {
        QSvgRenderer renderer(path);
        if (renderer.isValid()) {
            QSize size = renderer.defaultSize();
            if (size.isEmpty())
                size = QSize(256, 256);
            result.source_size = size;
            QImage image(size.scaled(kThumbnailEdge, kThumbnailEdge, Qt::KeepAspectRatio),
                         QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            renderer.render(&painter);
            painter.end();
            result.image = image;
        }
    } else if (suffix == QStringLiteral("hdr")) {
        result.image = hdr_thumbnail(path, &result.source_size);
    } else {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        result.source_size = size;
        if (size.isValid() && std::max(size.width(), size.height()) > kThumbnailEdge)
            reader.setScaledSize(size.scaled(kThumbnailEdge, kThumbnailEdge,
                                             Qt::KeepAspectRatio));
        result.image = reader.read();
        if (!result.source_size.isValid())
            result.source_size = result.image.size();
    }
    cache.insert(key, new Thumbnail(result));
    return result;
}

void paint_checkerboard(QPainter &painter, const QRect &area, bool dark)
{
    const QColor a = dark ? QColor(58, 58, 62) : QColor(228, 228, 230);
    const QColor b = dark ? QColor(44, 44, 48) : QColor(204, 204, 208);
    painter.fillRect(area, a);
    constexpr int cell = 8;
    for (int y = area.top(), row = 0; y <= area.bottom(); y += cell, ++row)
        for (int x = area.left() + (row % 2) * cell; x <= area.right(); x += 2 * cell)
            painter.fillRect(QRect(x, y, cell, cell).intersected(area), b);
}
} // namespace

/* ── FxmFlowLayout ─────────────────────────────────────────────── */

FxmFlowLayout::FxmFlowLayout(QWidget *parent, int horizontal_spacing,
                             int vertical_spacing)
    : QLayout(parent), horizontal_spacing_(horizontal_spacing),
      vertical_spacing_(vertical_spacing)
{
    setContentsMargins(0, 0, 0, 0);
}

FxmFlowLayout::~FxmFlowLayout()
{
    while (QLayoutItem *item = takeAt(0))
        delete item;
}

void FxmFlowLayout::addItem(QLayoutItem *item)
{
    items_.append(item);
    invalidate();
}

int FxmFlowLayout::count() const { return items_.size(); }

QLayoutItem *FxmFlowLayout::itemAt(int index) const
{
    return index >= 0 && index < items_.size() ? items_.at(index) : nullptr;
}

QLayoutItem *FxmFlowLayout::takeAt(int index)
{
    return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
}

int FxmFlowLayout::heightForWidth(int width) const
{
    return arrange(QRect(0, 0, width, 0), false);
}

void FxmFlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

QSize FxmFlowLayout::sizeHint() const { return minimumSize(); }

QSize FxmFlowLayout::minimumSize() const
{
    QSize size;
    for (const QLayoutItem *item : items_)
        if (!item->isEmpty())
            size = size.expandedTo(item->minimumSize());
    const QMargins margins = contentsMargins();
    return size + QSize(margins.left() + margins.right(),
                        margins.top() + margins.bottom());
}

int FxmFlowLayout::arrange(const QRect &rect, bool apply) const
{
    const QMargins margins = contentsMargins();
    const QRect area = rect.marginsRemoved(margins);
    int x = area.x();
    int y = area.y();
    int line_height = 0;
    for (QLayoutItem *item : items_) {
        if (item->isEmpty())
            continue;
        QSize size = item->sizeHint();
        size.setWidth(std::min(size.width(), std::max(1, area.width())));
        if (x > area.x() && x + size.width() > area.x() + area.width()) {
            x = area.x();
            y += line_height + vertical_spacing_;
            line_height = 0;
        }
        if (apply)
            item->setGeometry(QRect(QPoint(x, y), size));
        x += size.width() + horizontal_spacing_;
        line_height = std::max(line_height, size.height());
    }
    return y + line_height - rect.y() + margins.bottom();
}

/* ── FxmPairGrid ───────────────────────────────────────────────── */

FxmPairGrid::FxmPairGrid(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("FxmPairGrid"));
    setStyleSheet(QStringLiteral("QWidget#FxmPairGrid{background:transparent;}"));
    grid_ = new QGridLayout(this);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(5);
    grid_->setVerticalSpacing(6);
}

void FxmPairGrid::addPair(QWidget *label, QWidget *field)
{
    pairs_.append(Pair{label, field});
    arrange(columns_ > 0 ? columns_ : 2);
}

int FxmPairGrid::pairMinimumWidth() const
{
    int widest = 0;
    for (const Pair &pair : pairs_) {
        const int field = std::max(pair.field->minimumSizeHint().width(),
                                   pair.field->minimumWidth());
        widest = std::max(widest, pair.label->sizeHint().width() + grid_->horizontalSpacing() +
                                      std::max(field, kPairFieldMinimum));
    }
    return widest;
}

int FxmPairGrid::columnsForWidth(int width) const
{
    return width >= pairMinimumWidth() * 2 + kPairTwoColumnSlack ? 2 : 1;
}

void FxmPairGrid::arrange(int columns)
{
    columns_ = columns;
    for (const Pair &pair : pairs_) {
        grid_->removeWidget(pair.label);
        grid_->removeWidget(pair.field);
    }
    for (int i = 0; i < pairs_.size(); ++i) {
        const int row = i / columns;
        const int column = (i % columns) * 2;
        grid_->addWidget(pairs_[i].label, row, column);
        grid_->addWidget(pairs_[i].field, row, column + 1);
    }
    grid_->setColumnStretch(1, 1);
    grid_->setColumnStretch(3, columns > 1 ? 1 : 0);
    /* The grid must not pin the widget to its two-column minimum, otherwise it
     * could never become narrow enough to switch to one column. */
    grid_->setSizeConstraint(QLayout::SetNoConstraint);
    setMinimumWidth(pairMinimumWidth());
    updateGeometry();
}

QSize FxmPairGrid::minimumSizeHint() const
{
    return QSize(pairMinimumWidth(), grid_->minimumSize().height());
}

void FxmPairGrid::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int columns = columnsForWidth(width());
    if (columns != columns_)
        arrange(columns);
}

/* ── FxmMediaPreview ───────────────────────────────────────────── */

FxmMediaPreview::FxmMediaPreview(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("FxmMediaPreview"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    empty_text_ = fxm_tr("OBSTitles.ClickToChooseAFile");
    applyHeight();
}

void FxmMediaPreview::setImageFile(const QString &path)
{
    path_ = path.trimmed();
    picture_ = QImage();
    detail_.clear();
    placeholder_.clear();
    missing_ = false;
    if (!path_.isEmpty()) {
        const QFileInfo info(path_);
        if (!info.isFile()) {
            missing_ = true;
            placeholder_ = fxm_tr("OBSTitles.FileNotFound");
        } else {
            const Thumbnail thumbnail = load_thumbnail(path_);
            picture_ = thumbnail.image;
            QStringList parts;
            if (thumbnail.source_size.isValid())
                parts << QStringLiteral("%1 × %2").arg(thumbnail.source_size.width())
                             .arg(thumbnail.source_size.height());
            parts << info.suffix().toUpper() << QLocale().formattedDataSize(info.size());
            detail_ = parts.join(QStringLiteral("  ·  "));
            if (picture_.isNull())
                placeholder_ = fxm_tr("OBSTitles.NoPreviewAvailable");
        }
    }
    setToolTip(path_);
    applyHeight();
    update();
}

void FxmMediaPreview::setPicture(const QString &path, const QImage &picture,
                                 const QString &detail, const QString &placeholder)
{
    path_ = path.trimmed();
    missing_ = !path_.isEmpty() && !QFileInfo(path_).isFile();
    picture_ = picture;
    detail_ = detail;
    placeholder_ = missing_ ? fxm_tr("OBSTitles.FileNotFound") : placeholder;
    setToolTip(path_);
    applyHeight();
    update();
}

void FxmMediaPreview::setEmptyText(const QString &text)
{
    empty_text_ = text;
    update();
}

void FxmMediaPreview::setAcceptedSuffixes(const QStringList &suffixes)
{
    suffixes_ = suffixes;
    setAcceptDrops(!suffixes_.isEmpty());
    update();
}

int FxmMediaPreview::heightForWidth(int width) const
{
    if (path_.isEmpty())
        return kPreviewMinHeight;
    int picture_height = kPreviewMinHeight;
    if (!picture_.isNull() && picture_.width() > 0)
        picture_height = std::clamp(width * picture_.height() / picture_.width(),
                                    kPreviewMinHeight, kPreviewMaxHeight);
    return picture_height + kCaptionHeight;
}

/* The card sits several layouts deep, where height-for-width is not honored
 * reliably, so it fixes its own height from its current width. */
void FxmMediaPreview::applyHeight()
{
    const int wanted = heightForWidth(std::max(80, width()));
    if (minimumHeight() != wanted || maximumHeight() != wanted)
        setFixedHeight(wanted);
}

void FxmMediaPreview::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    applyHeight();
}

QSize FxmMediaPreview::sizeHint() const
{
    return QSize(220, heightForWidth(width() > 0 ? width() : 220));
}

QSize FxmMediaPreview::minimumSizeHint() const { return QSize(80, kPreviewMinHeight); }

void FxmMediaPreview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QPalette pal = palette();
    const bool dark = pal.color(QPalette::Window).lightness() < 128;
    const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath clip;
    clip.addRoundedRect(card, 6, 6);
    painter.save();
    painter.setClipPath(clip);
    painter.fillRect(rect(), pal.color(QPalette::Base));

    QRect picture_area = rect();
    if (!path_.isEmpty())
        picture_area.setBottom(rect().bottom() - kCaptionHeight);
    if (!picture_.isNull() && !missing_) {
        paint_checkerboard(painter, picture_area, dark);
        const QSize fitted = picture_.size().scaled(picture_area.size() - QSize(8, 8),
                                                    Qt::KeepAspectRatio);
        QRect target(QPoint(0, 0), fitted);
        target.moveCenter(picture_area.center());
        painter.drawImage(target, picture_);
    } else {
        painter.setPen(missing_ ? QColor(232, 104, 104)
                                : pal.color(QPalette::PlaceholderText));
        const QString text = path_.isEmpty()
            ? empty_text_ + (suffixes_.isEmpty() ? QString()
                                                 : QStringLiteral("\n") + fxm_tr("OBSTitles.OrDropItHere"))
            : placeholder_;
        painter.drawText(picture_area.adjusted(8, 4, -8, -4),
                         Qt::AlignCenter | Qt::TextWordWrap, text);
    }

    if (!path_.isEmpty()) {
        const QRect caption(0, rect().height() - kCaptionHeight, width(), kCaptionHeight);
        painter.fillRect(caption, pal.color(QPalette::Base));
        const QRect text = caption.adjusted(8, 3, -8, -3);
        QFont small = font();
        small.setPixelSize(11);
        painter.setFont(small);
        painter.setPen(pal.color(QPalette::Text));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignTop,
                         painter.fontMetrics().elidedText(QFileInfo(path_).fileName(),
                                                          Qt::ElideMiddle, text.width()));
        painter.setPen(pal.color(QPalette::PlaceholderText));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignBottom,
                         painter.fontMetrics().elidedText(
                             detail_.isEmpty() ? placeholder_ : detail_,
                             Qt::ElideRight, text.width()));
    }
    painter.restore();

    const bool accent = drop_active_ || hovered_ || hasFocus();
    QPen border(pal.color(accent ? QPalette::Highlight : QPalette::Mid),
                drop_active_ ? 2.0 : 1.0);
    if (path_.isEmpty())
        border.setStyle(Qt::DashLine);
    painter.setPen(border);
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(card, 6, 6);
}

void FxmMediaPreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->pos()))
        emit clicked();
}

void FxmMediaPreview::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return) {
        emit clicked();
        return;
    }
    QWidget::keyPressEvent(event);
}

void FxmMediaPreview::enterEvent(QEnterEvent *event)
{
    hovered_ = true;
    update();
    QWidget::enterEvent(event);
}

void FxmMediaPreview::leaveEvent(QEvent *event)
{
    hovered_ = false;
    update();
    QWidget::leaveEvent(event);
}

QString FxmMediaPreview::acceptedFile(const QMimeData *mime) const
{
    if (!mime || !mime->hasUrls())
        return {};
    for (const QUrl &url : mime->urls()) {
        const QString file = url.toLocalFile();
        if (!file.isEmpty() &&
            suffixes_.contains(QFileInfo(file).suffix(), Qt::CaseInsensitive))
            return file;
    }
    return {};
}

void FxmMediaPreview::dragEnterEvent(QDragEnterEvent *event)
{
    if (!isEnabled() || acceptedFile(event->mimeData()).isEmpty())
        return;
    drop_active_ = true;
    update();
    event->acceptProposedAction();
}

void FxmMediaPreview::dragLeaveEvent(QDragLeaveEvent *)
{
    drop_active_ = false;
    update();
}

void FxmMediaPreview::dropEvent(QDropEvent *event)
{
    const QString file = acceptedFile(event->mimeData());
    drop_active_ = false;
    update();
    if (file.isEmpty())
        return;
    event->acceptProposedAction();
    emit fileDropped(file);
}

/* ── Inspector building blocks ─────────────────────────────────── */

namespace {
constexpr int kInspectorLabelWidth = 78;

QString color_css(const QColor &color)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}
} // namespace

FxmSegmentedControl::FxmSegmentedControl(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("FxmSegmentedControl"));
    const QPalette pal = palette();
    QColor hover = pal.color(QPalette::Highlight);
    hover.setAlpha(60);
    setStyleSheet(QStringLiteral(
        "QFrame#FxmSegmentedControl{background:%1;border:1px solid %2;border-radius:6px;}"
        "QToolButton{color:%3;background:transparent;border:none;border-radius:4px;"
        "font-size:11px;padding:0 4px;}"
        "QToolButton:hover{background:%4;}"
        "QToolButton:checked{background:%5;color:%6;}"
        "QToolButton:disabled{color:%7;}"
        "QToolButton:checked:disabled{background:%2;color:%7;}")
        .arg(pal.color(QPalette::Base).name(), pal.color(QPalette::Mid).name(),
             pal.color(QPalette::ButtonText).name(), color_css(hover),
             pal.color(QPalette::Highlight).name(),
             pal.color(QPalette::HighlightedText).name(),
             pal.color(QPalette::Disabled, QPalette::ButtonText).name()));
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(2, 2, 2, 2);
    layout_->setSpacing(1);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this,
            [this](int id) { emit selected(id); });
    setFixedHeight(26);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

int FxmSegmentedControl::addOption(const QString &text, const char *icon_name,
                                   const QString &tooltip)
{
    auto *button = new QToolButton(this);
    button->setCheckable(true);
    button->setProperty("fxmPreserveButtonMetrics", true);
    button->setFixedHeight(20);
    button->setMinimumWidth(icon_name ? 20 : 28);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setText(text);
    if (icon_name) {
        button->setIcon(fxm_icon(icon_name));
        button->setIconSize(QSize(14, 14));
        if (!text.isEmpty())
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip.isEmpty() ? text : tooltip);
    const int id = group_->buttons().size();
    group_->addButton(button, id);
    layout_->addWidget(button, 1);
    if (id == 0)
        button->setChecked(true);
    return id;
}

void FxmSegmentedControl::setOption(int index, const char *icon_name,
                                    const QString &tooltip)
{
    if (QAbstractButton *button = group_->button(index)) {
        button->setIcon(fxm_icon(icon_name));
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
    }
}

int FxmSegmentedControl::currentIndex() const { return group_->checkedId(); }

void FxmSegmentedControl::setCurrentIndex(int index)
{
    if (QAbstractButton *button = group_->button(index))
        button->setChecked(true);
}

FxmSubsection::FxmSubsection(const QString &title, const QString &persistence_key,
                             QWidget *parent, bool expanded_by_default)
    : QWidget(parent), persistence_key_(QStringLiteral("subsections/") + persistence_key)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(5);

    auto *divider = new QFrame(this);
    divider->setFixedHeight(1);
    divider->setStyleSheet(QStringLiteral("background:%1;border:none;")
                               .arg(palette().color(QPalette::Mid).name()));
    root->addWidget(divider);

    auto *header = new QHBoxLayout();
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(2);
    toggle_ = new QToolButton(this);
    toggle_->setProperty("fxmPreserveButtonMetrics", true);
    toggle_->setCheckable(true);
    toggle_->setText(title);
    toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle_->setIconSize(QSize(12, 12));
    toggle_->setFixedHeight(24);
    toggle_->setCursor(Qt::PointingHandCursor);
    toggle_->setStyleSheet(QStringLiteral(
        "QToolButton{color:%1;background:transparent;border:none;font-size:11px;"
        "font-weight:600;padding:0 2px;}")
        .arg(palette().color(QPalette::WindowText).name()));
    header->addWidget(toggle_);
    header->addStretch(1);
    actions_ = new QHBoxLayout();
    actions_->setSpacing(2);
    header->addLayout(actions_);
    root->addLayout(header);

    body_ = new QWidget(this);
    body_layout_ = new QVBoxLayout(body_);
    body_layout_->setContentsMargins(0, 0, 0, 2);
    body_layout_->setSpacing(6);
    root->addWidget(body_);

    const QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("EditorPanels"));
    const bool expanded = settings.value(persistence_key_, expanded_by_default).toBool();
    toggle_->setChecked(expanded);
    body_->setVisible(expanded);
    toggle_->setIcon(fxm_icon(expanded ? "chevron-down.svg" : "chevron-right.svg"));
    connect(toggle_, &QToolButton::clicked, this, [this](bool open) {
        setExpanded(open);
        QSettings store(QStringLiteral("FluxMotion"), QStringLiteral("EditorPanels"));
        store.setValue(persistence_key_, open);
    });
}

void FxmSubsection::addHeaderWidget(QWidget *widget) { actions_->addWidget(widget); }

void FxmSubsection::setTitle(const QString &title) { toggle_->setText(title); }

void FxmSubsection::setExpanded(bool expanded)
{
    toggle_->setChecked(expanded);
    toggle_->setIcon(fxm_icon(expanded ? "chevron-down.svg" : "chevron-right.svg"));
    body_->setVisible(expanded);
}

QToolButton *fxm_make_tool_button(const char *icon_name, const QString &text,
                                  const QString &tooltip, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setProperty("fxmPreserveButtonMetrics", true);
    button->setText(text);
    button->setToolTip(tooltip);
    button->setAccessibleName(text.isEmpty() ? tooltip : text);
    button->setStyleSheet(fxm_transform_panel_button_style(button->palette()) +
                          QStringLiteral("QToolButton::menu-indicator{image:none;width:0;}"));
    button->setFixedHeight(24);
    if (icon_name) {
        button->setIcon(fxm_icon(icon_name));
        button->setIconSize(QSize(14, 14));
        button->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly
                                                  : Qt::ToolButtonTextBesideIcon);
    }
    if (text.isEmpty()) {
        button->setFixedWidth(26);
    } else {
        button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }
    return button;
}

void fxm_style_primary_button(QAbstractButton *button)
{
    if (!button)
        return;
    const QPalette pal = button->palette();
    const QColor highlight = pal.color(QPalette::Highlight);
    button->setProperty("fxmPreserveButtonMetrics", true);
    button->setFixedHeight(28);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setStyleSheet(QStringLiteral(
        "QPushButton,QToolButton{color:%1;background:%2;border:1px solid %2;"
        "border-radius:6px;font-size:11px;font-weight:600;padding:0 8px;}"
        "QPushButton:hover,QToolButton:hover{background:%3;border-color:%3;}"
        "QPushButton:disabled,QToolButton:disabled{color:%4;background:%5;border-color:%6;}"
        "QPushButton::menu-indicator,QToolButton::menu-indicator{image:none;width:0;}")
        .arg(pal.color(QPalette::HighlightedText).name(), highlight.name(),
             highlight.lighter(112).name(),
             pal.color(QPalette::Disabled, QPalette::ButtonText).name(),
             pal.color(QPalette::Button).name(), pal.color(QPalette::Mid).name()));
}

QLabel *fxm_make_inspector_hint(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setMinimumWidth(0);
    label->setStyleSheet(QStringLiteral("color:%1;font-size:11px;background:transparent;")
                             .arg(label->palette().color(QPalette::PlaceholderText).name()));
    return label;
}

QFormLayout *fxm_make_inspector_form(QWidget *host)
{
    auto *form = new QFormLayout(host);
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(5);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

void fxm_add_inspector_row(QFormLayout *form, const QString &label, QWidget *field)
{
    QWidget *host = form->parentWidget();
    QAbstractSpinBox *spin = qobject_cast<QAbstractSpinBox *>(field);
    QLabel *caption = spin ? new NumericDragLabel(label, field, host)
                           : new QLabel(label, host);
    caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    caption->setMinimumWidth(kInspectorLabelWidth);
    caption->setMinimumHeight(24);
    caption->setStyleSheet(QStringLiteral("font-size:11px;background:transparent;"));
    form->addRow(caption, field);
}

void fxm_style_inspector_list(QListWidget *list)
{
    if (!list)
        return;
    const QPalette pal = list->palette();
    QColor selection = pal.color(QPalette::Highlight);
    selection.setAlpha(85);
    QColor hover = selection;
    hover.setAlpha(40);
    list->setStyleSheet(QStringLiteral(
        "QListWidget{color:%1;background:%2;border:1px solid %3;border-radius:6px;"
        "padding:2px;outline:0;font-size:11px;}"
        "QListWidget::item{padding:4px;border-radius:4px;}"
        "QListWidget::item:hover{background:%4;}"
        "QListWidget::item:selected{background:%5;color:%1;}")
        .arg(pal.color(QPalette::Text).name(), pal.color(QPalette::Base).name(),
             pal.color(QPalette::Mid).name(), color_css(hover), color_css(selection)));
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
}

void fxm_fit_list_height(QListWidget *list, int minimum_rows, int maximum_rows)
{
    if (!list)
        return;
    list->ensurePolished();
    const int row = list->count() > 0 ? std::max(22, list->sizeHintForRow(0)) : 24;
    const int rows = std::clamp(list->count(), minimum_rows, maximum_rows);
    list->setFixedHeight(rows * row + 8);
}

/* ── Responsive pass ───────────────────────────────────────────── */

namespace {

/* Narrow panels put every field below its label. The choice is made here from
 * the width instead of QFormLayout::WrapLongRows: that policy sizes the form by
 * height-for-width, which also counts hidden rows, so inspector sections came
 * out stretched or squashed after switching layers. */
class FormRowWrapper final : public QObject {
public:
    explicit FormRowWrapper(QFormLayout *form) : QObject(form), form_(form)
    {
        form_->setRowWrapPolicy(QFormLayout::DontWrapRows);
        form_->parentWidget()->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
            event->type() == QEvent::LayoutRequest)
            apply();
        return QObject::eventFilter(watched, event);
    }

private:
    void apply()
    {
        const QWidget *host = form_->parentWidget();
        int available = host->contentsRect().width();
        if (host->layout() && host->layout() != form_) {
            const QMargins outer = host->layout()->contentsMargins();
            available -= outer.left() + outer.right();
        }
        int label_width = 0;
        int field_width = kFormFieldMinimum;
        for (int row = 0; row < form_->rowCount(); ++row) {
            const QLayoutItem *label = form_->itemAt(row, QFormLayout::LabelRole);
            const QLayoutItem *field = form_->itemAt(row, QFormLayout::FieldRole);
            const QWidget *caption = label ? label->widget() : nullptr;
            if (!caption || caption->isHidden())
                continue;
            label_width = std::max(label_width, std::min(kFormLabelCeiling,
                std::max(caption->minimumWidth(), caption->sizeHint().width())));
            if (field && field->widget())
                field_width = std::max(field_width,
                                       field->widget()->minimumSizeHint().width());
        }
        const QMargins margins = form_->contentsMargins();
        const int needed = margins.left() + margins.right() + label_width +
                           std::max(0, form_->horizontalSpacing()) + field_width;
        const auto policy = label_width > 0 && available < needed
            ? QFormLayout::WrapAllRows : QFormLayout::DontWrapRows;
        if (form_->rowWrapPolicy() != policy)
            form_->setRowWrapPolicy(policy);
    }

    QFormLayout *form_;
};

/* Word-wrapped texts still make a section height-for-width, and Qt caches that
 * height per widget. Showing or hiding something deeper does not drop the cache
 * of the widgets above it, so sections kept the height of the previous layer.
 * This drops the cache of every ancestor whenever a row appears or goes. */
class GeometryRelay final : public QObject {
public:
    explicit GeometryRelay(QWidget *root) : QObject(root), root_(root) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        const QEvent::Type type = event->type();
        if (type == QEvent::ShowToParent || type == QEvent::HideToParent ||
            type == QEvent::LayoutRequest) {
            for (auto *widget = qobject_cast<QWidget *>(watched);
                 widget && widget != root_; widget = widget->parentWidget())
                widget->updateGeometry();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget *root_;
};

} // namespace

void fxm_make_inspector_responsive(QWidget *root)
{
    if (!root)
        return;
    for (QComboBox *combo : root->findChildren<QComboBox *>()) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(3);
    }
    for (QAbstractSpinBox *spin : root->findChildren<QAbstractSpinBox *>())
        if (spin->minimumWidth() == 0)
            spin->setMinimumWidth(40);
    /* "X [value]" wrappers ignore their size hint so the axes share a row
     * evenly; without a floor they can collapse to nothing. */
    for (QWidget *field : root->findChildren<QWidget *>())
        if (field->objectName().endsWith(QStringLiteral("NumericField"))) {
            field->setMinimumWidth(
                field->objectName().contains(QStringLiteral("Shape"))
                    ? kShapeFieldMinimum : kAxisFieldMinimum);
            /* As in the Transform panel: the value gets the room the arrow
             * buttons would take; dragging the label and the wheel still step. */
            for (QAbstractSpinBox *spin : field->findChildren<QAbstractSpinBox *>()) {
                spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
                if (field->objectName().contains(QStringLiteral("Shape")))
                    spin->setStyleSheet(spin->styleSheet() +
                        QStringLiteral("QDoubleSpinBox,QSpinBox{padding:0 0 0 2px;}"));
            }
        }
    for (QSlider *slider : root->findChildren<QSlider *>())
        if (slider->orientation() == Qt::Horizontal)
            slider->setMinimumWidth(kSliderMinimum);
    for (QFormLayout *form : root->findChildren<QFormLayout *>()) {
        if (!form->parentWidget())
            continue;
        for (int row = 0; row < form->rowCount(); ++row) {
            const QLayoutItem *item = form->itemAt(row, QFormLayout::FieldRole);
            QWidget *field = item ? item->widget() : nullptr;
            if (field && field->maximumWidth() == QWIDGETSIZE_MAX &&
                (qobject_cast<QComboBox *>(field) || qobject_cast<QLineEdit *>(field) ||
                 qobject_cast<QAbstractSpinBox *>(field)))
                field->setMinimumWidth(kFormFieldFloor);
        }
        new FormRowWrapper(form);
    }
    auto *relay = new GeometryRelay(root);
    for (QWidget *widget : root->findChildren<QWidget *>())
        widget->installEventFilter(relay);
}
