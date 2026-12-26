#include "scene-mask-dock.h"
#include "title-localization.h"
#include "title-assets.h"
#include "scene-mask-panel.h"
#include "obs-dock-style.h"

#include "object3d-mesh.h"
#include "title-data.h"
#include "title-snapshot.h"
#include "title-source.h"
#include "cache/cache-manager.h"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QApplication>
#include <QBoxLayout>
#include <QByteArray>
#include <QCheckBox>
#include <QDial>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace {

constexpr const char *kTitleSourceId = "flux_motion_source";
constexpr uint8_t kPreviewFlag = 1;
constexpr uint8_t kProgramFlag = 2;

QString scene_mask_key(const std::string &layer_id, const char *suffix)
{
    const QByteArray encoded = QByteArray(layer_id.data(),
                                          static_cast<int>(layer_id.size()))
                                   .toBase64(QByteArray::Base64UrlEncoding |
                                             QByteArray::OmitTrailingEquals);
    return QStringLiteral(PROP_SCENE_MASK_PREFIX) +
           QString::fromLatin1(encoded.constData(), encoded.size()) + QLatin1Char('_') +
           QString::fromLatin1(suffix);
}

class SceneMaskJoystick final : public QWidget {
public:
    explicit SceneMaskJoystick(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(76, 76);
        setMaximumSize(92, 92);
        setCursor(Qt::CrossCursor);
        setToolTip(QStringLiteral(
            "Drag to move the scene. Hold Shift for fine movement; double-click to reset."));
    }

    void set_position(double x, double y)
    {
        x_ = x;
        y_ = y;
        update();
    }

    std::function<void(double, double)> position_changed;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF pad = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.setPen(QPen(fxm::ui::obs_border_color(), 1.0));
        painter.setBrush(palette().color(QPalette::Base));
        painter.drawRoundedRect(pad, 8.0, 8.0);

        const QPointF center = pad.center();
        const double puck_radius = std::clamp(pad.width() * 0.09, 4.0, 7.0);
        painter.setPen(QPen(fxm::ui::obs_border_color(), 1.0));
        painter.drawLine(QPointF(pad.left() + 7.0, center.y()),
                         QPointF(pad.right() - 7.0, center.y()));
        painter.drawLine(QPointF(center.x(), pad.top() + 7.0),
                         QPointF(center.x(), pad.bottom() - 7.0));

        QPointF puck = center;
        if (dragging_) {
            const double inset = puck_radius + 4.0;
            const QRectF inner = pad.adjusted(inset, inset, -inset, -inset);
            puck.setX(std::clamp(last_pointer_.x(), inner.left(), inner.right()));
            puck.setY(std::clamp(last_pointer_.y(), inner.top(), inner.bottom()));
        }
        QColor halo = palette().color(QPalette::Highlight);
        halo.setAlpha(dragging_ ? 90 : 55);
        painter.setPen(Qt::NoPen);
        painter.setBrush(halo);
        painter.drawEllipse(puck, puck_radius + 4.0, puck_radius + 4.0);
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.drawEllipse(puck, puck_radius, puck_radius);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        dragging_ = true;
        press_pointer_ = event->position();
        last_pointer_ = press_pointer_;
        press_x_ = x_;
        press_y_ = y_;
        event->accept();
        update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!dragging_ || !(event->buttons() & Qt::LeftButton))
            return;
        last_pointer_ = event->position();
        const double sensitivity = event->modifiers().testFlag(Qt::ShiftModifier)
            ? 0.25 : 2.0;
        x_ = std::clamp(press_x_ + (last_pointer_.x() - press_pointer_.x()) * sensitivity,
                        -9999.0, 9999.0);
        y_ = std::clamp(press_y_ + (last_pointer_.y() - press_pointer_.y()) * sensitivity,
                        -9999.0, 9999.0);
        if (position_changed)
            position_changed(x_, y_);
        event->accept();
        update();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && dragging_) {
            dragging_ = false;
            event->accept();
            update();
        }
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        x_ = 0.0;
        y_ = 0.0;
        if (position_changed)
            position_changed(x_, y_);
        event->accept();
        update();
    }

private:
    bool dragging_ = false;
    QPointF press_pointer_;
    QPointF last_pointer_;
    double press_x_ = 0.0;
    double press_y_ = 0.0;
    double x_ = 0.0;
    double y_ = 0.0;
};

struct VisibleSourceCollection {
    std::map<QString, uint8_t> sources;
    std::set<obs_source_t *> visited_scenes;
    uint8_t flag = 0;
};

bool collect_scene_item(obs_scene_t *, obs_sceneitem_t *item, void *opaque)
{
    auto *collection = static_cast<VisibleSourceCollection *>(opaque);
    if (!collection || !item || !obs_sceneitem_visible(item))
        return true;

    obs_source_t *source = obs_sceneitem_get_source(item);
    if (!source)
        return true;

    const char *id = obs_source_get_id(source);
    if (id && std::strcmp(id, kTitleSourceId) == 0) {
        const char *name = obs_source_get_name(source);
        if (name && *name)
            collection->sources[QString::fromUtf8(name)] |= collection->flag;
    }

    if (obs_sceneitem_is_group(item)) {
        obs_sceneitem_group_enum_items(item, collect_scene_item, opaque);
        return true;
    }

    obs_scene_t *nested = obs_scene_from_source(source);
    if (nested && collection->visited_scenes.insert(source).second)
        obs_scene_enum_items(nested, collect_scene_item, opaque);
    return true;
}

void collect_scene_sources(obs_source_t *scene_source, uint8_t flag,
                           std::map<QString, uint8_t> &sources)
{
    if (!scene_source)
        return;
    obs_scene_t *scene = obs_scene_from_source(scene_source);
    if (!scene)
        return;
    VisibleSourceCollection collection;
    collection.sources = sources;
    collection.flag = flag;
    collection.visited_scenes.insert(scene_source);
    obs_scene_enum_items(scene, collect_scene_item, &collection);
    sources = std::move(collection.sources);
}

bool collect_active_source(void *opaque, obs_source_t *source)
{
    auto *sources = static_cast<std::map<QString, uint8_t> *>(opaque);
    if (!sources || !source || !obs_source_active(source))
        return true;
    const char *id = obs_source_get_id(source);
    const char *name = obs_source_get_name(source);
    if (id && name && *name && std::strcmp(id, kTitleSourceId) == 0)
        (*sources)[QString::fromUtf8(name)] |= kProgramFlag;
    return true;
}

std::shared_ptr<Title> resolve_title(obs_data_t *settings)
{
    if (!settings)
        return {};
    const std::string title_id = obs_data_get_string(settings, PROP_TITLE_ID);
    if (title_id.empty())
        return {};
    const std::string project_path =
        obs_data_get_string(settings, PROP_PROJECT_PATH);
    if (project_path.empty())
        return TitleDataStore::instance().get_title_snapshot(title_id);

    struct CachedProject {
        qint64 modified_msecs = -1;
        TitleProject project;
    };
    static std::map<std::string, CachedProject> cache;
    const QFileInfo info(QString::fromStdString(project_path));
    const qint64 modified_msecs = info.exists()
        ? info.lastModified().toMSecsSinceEpoch() : -1;
    auto cache_it = cache.find(project_path);
    if (cache_it == cache.end() ||
        cache_it->second.modified_msecs != modified_msecs) {
        TitleProject project;
        if (!TitleDataStore::instance().read_project(project_path, &project))
            return {};
        cache_it = cache.insert_or_assign(
            project_path, CachedProject{modified_msecs, std::move(project)}).first;
    }
    const TitleProject &project = cache_it->second.project;
    const auto it = std::find_if(
        project.titles.begin(), project.titles.end(),
        [&title_id](const std::shared_ptr<Title> &title) {
            return title && title->id == title_id;
        });
    return it == project.titles.end() ? std::shared_ptr<Title>{} : *it;
}

struct SourceTransformValues {
    double x = 0.0;
    double y = 0.0;
    double zoom = 100.0;
    bool valid = false;
};

SourceTransformValues update_source_transform(const QString &source_name,
                                              const std::string &layer_id,
                                              double x, double y, double zoom)
{
    SourceTransformValues result;
    obs_source_t *source = obs_get_source_by_name(source_name.toUtf8().constData());
    if (!source)
        return result;
    const char *id = obs_source_get_id(source);
    if (!id || std::strcmp(id, kTitleSourceId) != 0) {
        obs_source_release(source);
        return result;
    }
    obs_data_t *settings = obs_source_get_settings(source);
    const QString x_key = scene_mask_key(layer_id, "x");
    const QString y_key = scene_mask_key(layer_id, "y");
    const QString zoom_key = scene_mask_key(layer_id, "zoom_percent");
    obs_data_set_double(settings, x_key.toUtf8().constData(), x);
    obs_data_set_double(settings, y_key.toUtf8().constData(), y);
    obs_data_set_double(settings, zoom_key.toUtf8().constData(), zoom);
    obs_source_update(source, settings);
    obs_data_release(settings);

    settings = obs_source_get_settings(source);
    result.x = obs_data_get_double(settings, x_key.toUtf8().constData());
    result.y = obs_data_get_double(settings, y_key.toUtf8().constData());
    const double stored_zoom =
        obs_data_get_double(settings, zoom_key.toUtf8().constData());
    result.zoom = std::clamp(stored_zoom > 0.0 ? stored_zoom : 100.0,
                             1.0, 800.0);
    result.valid = true;
    obs_data_release(settings);
    obs_source_release(source);
    return result;
}

void update_source_bool_setting(const QString &source_name,
                                const QString &key, bool value)
{
    obs_source_t *source = obs_get_source_by_name(source_name.toUtf8().constData());
    if (!source)
        return;
    const char *id = obs_source_get_id(source);
    if (!id || std::strcmp(id, kTitleSourceId) != 0) {
        obs_source_release(source);
        return;
    }
    obs_data_t *settings = obs_source_get_settings(source);
    obs_data_set_bool(settings, key.toUtf8().constData(), value);
    obs_source_update(source, settings);
    obs_data_release(settings);
    obs_source_release(source);
}

void update_source_int_setting(const QString &source_name,
                               const QString &key, long long value)
{
    obs_source_t *source = obs_get_source_by_name(source_name.toUtf8().constData());
    if (!source)
        return;
    const char *id = obs_source_get_id(source);
    if (!id || std::strcmp(id, kTitleSourceId) != 0) {
        obs_source_release(source);
        return;
    }
    obs_data_t *settings = obs_source_get_settings(source);
    obs_data_set_int(settings, key.toUtf8().constData(), value);
    obs_source_update(source, settings);
    obs_data_release(settings);
    obs_source_release(source);
}

/* What a scene can be chosen for, id and name: the scene masks and the
 * surfaces that show a scene. */
std::vector<std::pair<std::string, std::string>> scene_target_names(const Title &title)
{
    std::vector<std::pair<std::string, std::string>> targets;
    for (const auto &layer : title.layers)
        if (layer && layer->use_as_scene_mask && layer_type_can_be_scene_mask(layer->type))
            targets.emplace_back(layer->id, layer->name.empty() ? layer->id : layer->name);
    for (const auto &layer : title.layers)
        if (layer && layer_has_scene_surface(*layer))
            for (const fxm::object3d::SceneSurface &surface : fxm::object3d::scene_surfaces(*layer))
                targets.emplace_back(surface.id, surface.name);
    return targets;
}

QString position_text(double x, double y)
{
    return QStringLiteral("X %1\nY %2")
        .arg(x, 0, 'f', 1)
        .arg(y, 0, 'f', 1);
}

QString zoom_text(double zoom)
{
    return QStringLiteral("%1%").arg(zoom, 0, 'f', 0);
}

/* The card's zoom slider is logarithmic so 100% is easy to hit and fine
 * adjustment stays possible over the whole 1-800% range. */
constexpr int kZoomSliderSteps = 1000;

int zoom_to_slider(double zoom)
{
    return static_cast<int>(std::lround(
        std::log(std::clamp(zoom, 1.0, 800.0)) / std::log(800.0) * kZoomSliderSteps));
}

double slider_to_zoom(int position)
{
    return std::round(std::exp(
        static_cast<double>(position) / kZoomSliderSteps * std::log(800.0)));
}

QString control_card_style(const QString &selector)
{
    return QStringLiteral(
        "QFrame%1{background:%2;border:1px solid %3;border-radius:8px;}"
        "%1 QLabel,%1 QCheckBox{background:transparent;border:none;}"
        "%1 QCheckBox{spacing:4px;}"
        "%1 QCheckBox::indicator{width:11px;height:11px;}"
        "%1 QSlider{background:transparent;min-height:14px;max-height:14px;}"
        "%1 QSlider::groove:horizontal{height:3px;border:none;border-radius:1px;background:%3;}"
        "%1 QSlider::sub-page:horizontal{border-radius:1px;background:palette(highlight);}"
        "%1 QSlider::handle:horizontal{width:9px;height:9px;margin:-3px 0px;border:none;"
        "border-radius:4px;background:palette(button-text);}"
        "%1 QSlider::sub-page:horizontal:disabled{background:%4;}"
        "%1 QSlider::handle:horizontal:disabled{background:%4;}"
        "%1 QToolButton#sceneMaskPill{background:%3;border:none;border-radius:4px;"
        "padding:2px 3px;margin:0px;min-width:0px;}"
        "%1 QToolButton#sceneMaskPill:hover{background:%4;}"
        "%1 QToolButton#sceneMaskPill:pressed{background:palette(highlight);}")
        .arg(selector, fxm::ui::obs_shade(118, 103).name(),
             fxm::ui::obs_border_color().name(),
             fxm::ui::obs_hover_border_color().name());
}

void make_muted(QLabel *label)
{
    QColor color = label->palette().color(QPalette::WindowText);
    color.setAlpha(150);
    QPalette palette = label->palette();
    palette.setColor(QPalette::WindowText, color);
    label->setPalette(palette);
}

/* Sliders and the drag pad share a row, and stack when the dock is too
 * narrow to hold both. */
class SceneMaskSplitRow final : public QWidget {
public:
    SceneMaskSplitRow(QWidget *left, QWidget *right, QWidget *parent)
        : QWidget(parent), left_(left), right_(right)
    {
        row_ = new QBoxLayout(QBoxLayout::TopToBottom, this);
        row_->setContentsMargins(0, 0, 0, 0);
        row_->setSpacing(kGap);
        row_->addWidget(left_, 1);
        row_->addWidget(right_, 0);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(std::max(left_->minimumSizeHint().width(),
                              right_->minimumSizeHint().width()),
                     row_->minimumSize().height());
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const bool side_by_side =
            width() >= left_->minimumSizeHint().width() +
                           right_->minimumSizeHint().width() + kGap;
        const auto direction = side_by_side ? QBoxLayout::LeftToRight
                                            : QBoxLayout::TopToBottom;
        if (row_->direction() != direction) {
            row_->setDirection(direction);
            updateGeometry();
        }
    }

private:
    static constexpr int kGap = 8;
    QWidget *left_;
    QWidget *right_;
    QBoxLayout *row_ = nullptr;
};

QToolButton *icon_button(const char *icon, const QString &tooltip, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("sceneMaskPill"));
    button->setIcon(fxm_icon(icon));
    button->setIconSize(QSize(14, 14));
    button->setFixedSize(22, 20);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    return button;
}

QFont compact_font(const QWidget *reference, double delta = -1.0)
{
    QFont font = reference->font();
    if (font.pointSizeF() > 0.0)
        font.setPointSizeF(std::max(7.0, font.pointSizeF() + delta));
    return font;
}

/* Camera-style zoom rocker: W widens (zoom out), T goes tele (zoom in).
 * Holding a button keeps zooming. */
QToolButton *zoom_rocker_button(const QString &text, const QString &tooltip,
                                QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("sceneMaskPill"));
    button->setText(text);
    button->setFont(compact_font(parent));
    button->setFixedSize(20, 18);
    button->setAutoRepeat(true);
    button->setAutoRepeatDelay(300);
    button->setAutoRepeatInterval(50);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    return button;
}

void update_source_string_setting(const QString &source_name,
                                  const char *key, const QString &value)
{
    obs_source_t *source = obs_get_source_by_name(source_name.toUtf8().constData());
    if (!source)
        return;
    const char *id = obs_source_get_id(source);
    if (!id || std::strcmp(id, kTitleSourceId) != 0) {
        obs_source_release(source);
        return;
    }
    obs_data_t *settings = obs_source_get_settings(source);
    obs_data_set_string(settings, key, value.toUtf8().constData());
    obs_source_update(source, settings);
    obs_data_release(settings);
    obs_source_release(source);
}


QToolButton *compact_button(const QString &text, const QString &tooltip,
                            QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setFont(compact_font(parent));
    return button;
}

/* Camera previews are static frames: the authored hold frame (or the middle
 * of the timeline) seen through each camera. */
double camera_preview_time(const Title &title)
{
    const double t = title.playback_mode == 2 ? title.pause_time
                                              : title.duration * 0.5;
    return std::clamp(t, 0.0, std::max(0.0, title.duration));
}

const QSize kCameraPreviewSize(88, 50);

QPixmap camera_preview_placeholder()
{
    QPixmap pixmap(kCameraPreviewSize);
    pixmap.fill(QColor(28, 28, 32));
    return pixmap;
}

QPixmap render_camera_preview(const Title &title, const QString &camera_id)
{
    Title copy = clone_title_snapshot(title);
    copy.render_camera_override_id = camera_id.toStdString();
    const double scale = std::clamp(
        2.0 * kCameraPreviewSize.width() / std::max(1, copy.width), 0.125, 1.0);
    const QImage image =
        render_title_to_image_scaled(copy, camera_preview_time(copy), scale);
    QPixmap pixmap = camera_preview_placeholder();
    if (image.isNull())
        return pixmap;
    const QImage fitted = image.scaled(kCameraPreviewSize, Qt::KeepAspectRatio,
                                       Qt::SmoothTransformation);
    QPainter painter(&pixmap);
    painter.drawImage(QPoint((pixmap.width() - fitted.width()) / 2,
                             (pixmap.height() - fitted.height()) / 2),
                      fitted);
    return pixmap;
}

std::map<QString, QPixmap> &camera_preview_cache()
{
    static std::map<QString, QPixmap> cache;
    return cache;
}

/* Rendered previews also live on disk, so reopening OBS shows them at once
 * instead of rendering every camera of every graphic again. The key already
 * carries the content hash of the graphic. */
QString camera_preview_disk_path(const QString &key)
{
    const QString base = QStandardPaths::writableLocation(
        QStandardPaths::CacheLocation);
    if (base.isEmpty())
        return QString();
    const QString name = QString::fromLatin1(
        QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1)
            .toHex());
    return QDir(base).filePath(QStringLiteral("camera-previews/") + name +
                               QStringLiteral(".png"));
}

QPixmap load_camera_preview_from_disk(const QString &key)
{
    const QString path = camera_preview_disk_path(key);
    QPixmap pixmap;
    if (!path.isEmpty() && QFileInfo::exists(path))
        pixmap.load(path, "PNG");
    return pixmap;
}

void save_camera_preview_to_disk(const QString &key, const QPixmap &pixmap)
{
    const QString path = camera_preview_disk_path(key);
    if (path.isEmpty() || pixmap.isNull())
        return;
    const QDir dir = QFileInfo(path).dir();
    QDir().mkpath(dir.absolutePath());
    pixmap.save(path, "PNG");
    /* Keep the folder bounded: drop the oldest files past a few hundred. */
    static int saves = 0;
    if (++saves % 32 != 0)
        return;
    QFileInfoList files = dir.entryInfoList(
        {QStringLiteral("*.png")}, QDir::Files, QDir::Time);
    for (int i = 400; i < files.size(); ++i)
        QFile::remove(files[i].absoluteFilePath());
}

} // namespace

/* Icon-mode list that grows to show every camera tile instead of scrolling
 * inside the dock's own scroll area. */
class CameraTileList final : public QListWidget {
public:
    explicit CameraTileList(QWidget *parent) : QListWidget(parent)
    {
        setViewMode(QListView::IconMode);
        setFlow(QListView::LeftToRight);
        setWrapping(true);
        setResizeMode(QListView::Adjust);
        setMovement(QListView::Static);
        setUniformItemSizes(true);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setIconSize(kCameraPreviewSize);
        setGridSize(QSize(kCameraPreviewSize.width() + 8,
                          kCameraPreviewSize.height() + 22));
        setWordWrap(false);
        setTextElideMode(Qt::ElideRight);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFont(compact_font(this));
        fit_height();
    }

    void fit_height()
    {
        const int cell_w = gridSize().width();
        const int width = std::max(cell_w, viewport()->width());
        const int columns = std::max(1, width / cell_w);
        const int rows = std::max(1, (count() + columns - 1) / columns);
        const int target = rows * gridSize().height() + 2 * frameWidth() + 2;
        if (height() != target)
            setFixedHeight(target);
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QListWidget::resizeEvent(event);
        fit_height();
    }
};

namespace {

} // namespace

void open_scene_mask_source_controls(obs_source_t *source,
                                     const char *layer_id_text)
{
    if (!source || !layer_id_text || !*layer_id_text)
        return;
    const char *source_id = obs_source_get_id(source);
    if (!source_id || std::strcmp(source_id, kTitleSourceId) != 0)
        return;

    const std::string layer_id(layer_id_text);
    const QString source_name = QString::fromUtf8(obs_source_get_name(source));
    obs_data_t *settings = obs_source_get_settings(source);
    if (!settings)
        return;
    const auto title = resolve_title(settings);
    QString layer_name = QString::fromStdString(layer_id);
    if (title) {
        for (const auto &[id, name] : scene_target_names(*title))
            if (id == layer_id)
                layer_name = QString::fromStdString(name);
    }
    const QString x_key = scene_mask_key(layer_id, "x");
    const QString y_key = scene_mask_key(layer_id, "y");
    const QString zoom_key = scene_mask_key(layer_id, "zoom_percent");
    const double initial_x = obs_data_get_double(settings, x_key.toUtf8().constData());
    const double initial_y = obs_data_get_double(settings, y_key.toUtf8().constData());
    const double stored_zoom =
        obs_data_get_double(settings, zoom_key.toUtf8().constData());
    const double initial_zoom = std::clamp(
        stored_zoom > 0.0 ? stored_zoom : 100.0, 1.0, 800.0);
    obs_data_release(settings);

    auto *parent = static_cast<QWidget *>(obs_frontend_get_main_window());
    QDialog dialog(parent);
    dialog.setWindowTitle(fxm_tr("OBSTitles.SceneMaskControls")
                              .arg(layer_name));
    dialog.setModal(true);
    dialog.setMinimumWidth(390);

    auto *outer = new QVBoxLayout(&dialog);
    auto *heading = new QLabel(
        QStringLiteral("%1 — %2").arg(source_name, layer_name), &dialog);
    QFont heading_font = heading->font();
    heading_font.setBold(true);
    heading->setFont(heading_font);
    outer->addWidget(heading);

    auto *controls = new QHBoxLayout();
    auto *position_column = new QVBoxLayout();
    auto *position_label = new QLabel(fxm_tr("OBSTitles.Position").toUpper(), &dialog);
    position_label->setAlignment(Qt::AlignCenter);
    auto *joystick = new SceneMaskJoystick(&dialog);
    auto *center = new QPushButton(fxm_tr("OBSTitles.Center"), &dialog);
    position_column->addWidget(position_label);
    position_column->addWidget(joystick, 0, Qt::AlignCenter);
    position_column->addWidget(center);

    auto *zoom_column = new QVBoxLayout();
    auto *zoom_label = new QLabel(fxm_tr("OBSTitles.Zoom").toUpper(), &dialog);
    zoom_label->setAlignment(Qt::AlignCenter);
    auto *dial = new QDial(&dialog);
    dial->setRange(1, 800);
    dial->setNotchesVisible(true);
    dial->setFixedSize(92, 92);
    auto *wide_tele = new QHBoxLayout();
    wide_tele->addWidget(new QLabel(QStringLiteral("W"), &dialog));
    wide_tele->addStretch(1);
    wide_tele->addWidget(new QLabel(QStringLiteral("T"), &dialog));
    auto *reset_zoom = new QPushButton(fxm_tr("OBSTitles.Reset100"), &dialog);
    zoom_column->addWidget(zoom_label);
    zoom_column->addWidget(dial, 0, Qt::AlignCenter);
    zoom_column->addLayout(wide_tele);
    zoom_column->addWidget(reset_zoom);
    controls->addLayout(position_column, 1);
    controls->addLayout(zoom_column, 1);
    outer->addLayout(controls);

    auto *numeric = new QGridLayout();
    auto make_spin = [&dialog](double minimum, double maximum,
                               const QString &suffix = {}) {
        auto *spin = new QDoubleSpinBox(&dialog);
        spin->setRange(minimum, maximum);
        spin->setDecimals(1);
        spin->setSingleStep(0.1);
        spin->setKeyboardTracking(false);
        spin->setSuffix(suffix);
        return spin;
    };
    auto *x_spin = make_spin(-9999.0, 9999.0);
    auto *y_spin = make_spin(-9999.0, 9999.0);
    auto *zoom_spin = make_spin(1.0, 800.0, QStringLiteral(" %"));
    numeric->addWidget(new QLabel(QStringLiteral("X"), &dialog), 0, 0);
    numeric->addWidget(x_spin, 0, 1);
    numeric->addWidget(new QLabel(QStringLiteral("Y"), &dialog), 0, 2);
    numeric->addWidget(y_spin, 0, 3);
    numeric->addWidget(new QLabel(fxm_tr("OBSTitles.Zoom"), &dialog), 1, 0);
    numeric->addWidget(zoom_spin, 1, 1, 1, 3);
    outer->addLayout(numeric);

    joystick->set_position(initial_x, initial_y);
    x_spin->setValue(initial_x);
    y_spin->setValue(initial_y);
    zoom_spin->setValue(initial_zoom);
    dial->setValue(static_cast<int>(std::lround(initial_zoom)));

    auto sync_transform_controls = [=](const SourceTransformValues &values) {
        if (!values.valid)
            return;
        const QSignalBlocker block_x(x_spin);
        const QSignalBlocker block_y(y_spin);
        const QSignalBlocker block_zoom(zoom_spin);
        const QSignalBlocker block_dial(dial);
        x_spin->setValue(values.x);
        y_spin->setValue(values.y);
        zoom_spin->setValue(values.zoom);
        dial->setValue(static_cast<int>(std::lround(values.zoom)));
        joystick->set_position(values.x, values.y);
    };
    auto apply_transform = [=]() {
        const SourceTransformValues effective = update_source_transform(
            source_name, layer_id, x_spin->value(), y_spin->value(),
            zoom_spin->value());
        sync_transform_controls(effective);
    };
    joystick->position_changed = [=](double x, double y) {
        {
            const QSignalBlocker block_x(x_spin);
            const QSignalBlocker block_y(y_spin);
            x_spin->setValue(x);
            y_spin->setValue(y);
        }
        apply_transform();
    };
    QObject::connect(x_spin, qOverload<double>(&QDoubleSpinBox::valueChanged),
                     &dialog, [=](double) {
                         joystick->set_position(x_spin->value(), y_spin->value());
                         apply_transform();
                     });
    QObject::connect(y_spin, qOverload<double>(&QDoubleSpinBox::valueChanged),
                     &dialog, [=](double) {
                         joystick->set_position(x_spin->value(), y_spin->value());
                         apply_transform();
                     });
    QObject::connect(dial, &QDial::valueChanged, &dialog, [=](int value) {
        const QSignalBlocker blocker(zoom_spin);
        zoom_spin->setValue(static_cast<double>(value));
        apply_transform();
    });
    QObject::connect(
        zoom_spin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
        [=](double value) {
            {
                const QSignalBlocker blocker(dial);
                dial->setValue(static_cast<int>(std::lround(value)));
            }
            apply_transform();
        });
    QObject::connect(center, &QPushButton::clicked, &dialog, [=]() {
        {
            const QSignalBlocker block_x(x_spin);
            const QSignalBlocker block_y(y_spin);
            x_spin->setValue(0.0);
            y_spin->setValue(0.0);
        }
        apply_transform();
    });
    QObject::connect(reset_zoom, &QPushButton::clicked, &dialog, [=]() {
        zoom_spin->setValue(100.0);
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected,
                     &dialog, &QDialog::accept);
    outer->addWidget(buttons);
    dialog.exec();
}

struct SceneMaskDock::MaskEntry {
    enum class Kind { Camera, Mask };
    Kind kind = Kind::Mask;
    QString source_name;
    QString title_name;
    QString layer_id;
    QString layer_name;
    QString collapse_key;
    QString target_scene;
    double x = 0.0;
    double y = 0.0;
    double zoom = 100.0;
    bool smooth_motion = false;
    int smoothness = 35;
    bool preview = false;
    bool program = false;
    /* Camera cards */
    std::shared_ptr<Title> title;
    bool project_backed = false;
    QString selected_camera;
    std::vector<std::pair<QString, QString>> cameras; /* id, name */

    QString identity() const
    {
        QString value = (program ? QStringLiteral("M") : QStringLiteral("P")) +
            (kind == Kind::Camera ? QStringLiteral("C") : QStringLiteral("K")) +
            QChar(0x1f) + source_name + QChar(0x1f) + layer_id;
        for (const auto &[id, name] : cameras)
            value += QChar(0x1e) + id + QChar(0x1d) + name;
        return value;
    }
};

struct SceneMaskDock::MaskCard {
    QString identity;
    MaskEntry::Kind kind = MaskEntry::Kind::Mask;
    QWidget *root = nullptr;
    QLabel *status = nullptr; /* "PVW" badge for cards also in Preview */
    SceneMaskElidedLabel *target = nullptr;
    QLabel *position = nullptr;
    QLabel *zoom_value = nullptr;
    SceneMaskJoystick *joystick = nullptr;
    QSlider *zoom = nullptr;
    QCheckBox *smooth = nullptr;
    QSlider *smoothness = nullptr;
    QLabel *smoothness_value = nullptr;
    QTimer *motion_timer = nullptr;
    QString source_name;
    std::string layer_id;
    double current_x = 0.0;
    double current_y = 0.0;
    double current_zoom = 100.0;
    double target_x = 0.0;
    double target_y = 0.0;
    double target_zoom = 100.0;
    int smoothness_amount = 35;
    /* Camera cards */
    CameraTileList *camera_tiles = nullptr;
    std::vector<QString> camera_ids; /* row order; "" = follow timeline */
    std::shared_ptr<Title> title;
    bool project_backed = false;
    uint64_t seen_store_revision = std::numeric_limits<uint64_t>::max();
    QString preview_hash;
};

struct SceneMaskDock::PreviewJob {
    QPointer<QListWidget> tiles;
    int row = -1;
    std::shared_ptr<Title> title;
    QString camera_id;
    QString key;
};

static void publish_card_transform(SceneMaskDock::MaskCard *card)
{
    if (!card)
        return;
    card->current_x = std::clamp(card->current_x, -9999.0, 9999.0);
    card->current_y = std::clamp(card->current_y, -9999.0, 9999.0);
    card->current_zoom = std::clamp(card->current_zoom, 1.0, 800.0);
    const double requested_x = card->current_x;
    const double requested_y = card->current_y;
    const double requested_zoom = card->current_zoom;
    const SourceTransformValues effective = update_source_transform(
        card->source_name, card->layer_id, requested_x, requested_y,
        requested_zoom);
    if (effective.valid) {
        card->current_x = effective.x;
        card->current_y = effective.y;
        card->current_zoom = effective.zoom;
        if (std::abs(effective.x - requested_x) > 0.000001 ||
            std::abs(effective.y - requested_y) > 0.000001 ||
            std::abs(effective.zoom - requested_zoom) > 0.000001) {
            card->target_x = effective.x;
            card->target_y = effective.y;
            card->target_zoom = effective.zoom;
            if (card->motion_timer)
                card->motion_timer->stop();
        }
    }
    card->position->setText(position_text(card->current_x, card->current_y));
    card->zoom_value->setText(zoom_text(card->current_zoom));
    card->joystick->set_position(card->current_x, card->current_y);
    if (!card->zoom->isSliderDown()) {
        const QSignalBlocker blocker(card->zoom);
        card->zoom->setValue(zoom_to_slider(card->current_zoom));
    }
}
static void finish_card_motion(SceneMaskDock::MaskCard *card)
{
    if (!card)
        return;
    card->current_x = card->target_x;
    card->current_y = card->target_y;
    card->current_zoom = card->target_zoom;
    if (card->motion_timer)
        card->motion_timer->stop();
    publish_card_transform(card);
}

static void set_card_motion_target(SceneMaskDock::MaskCard *card,
                                   double x, double y, double zoom)
{
    if (!card)
        return;
    card->target_x = std::clamp(x, -9999.0, 9999.0);
    card->target_y = std::clamp(y, -9999.0, 9999.0);
    card->target_zoom = std::clamp(zoom, 1.0, 800.0);
    if (!card->smooth || !card->smooth->isChecked()) {
        finish_card_motion(card);
        return;
    }
    if (card->motion_timer && !card->motion_timer->isActive())
        card->motion_timer->start();
}

static void advance_card_motion(SceneMaskDock::MaskCard *card)
{
    if (!card)
        return;
    /* Exponential interpolation is stable with uneven UI cadence. Higher
     * smoothness values lengthen the response while preserving an exact final
     * target for joystick, dial, Center and Reset operations alike. */
    const double normalized =
        static_cast<double>(std::clamp(card->smoothness_amount, 1, 100)) /
        100.0;
    const double tau_ms = 20.0 + 480.0 * normalized * normalized;
    const double alpha = 1.0 - std::exp(-16.0 / tau_ms);
    card->current_x += (card->target_x - card->current_x) * alpha;
    card->current_y += (card->target_y - card->current_y) * alpha;
    card->current_zoom += (card->target_zoom - card->current_zoom) * alpha;
    const bool settled =
        std::abs(card->target_x - card->current_x) < 0.05 &&
        std::abs(card->target_y - card->current_y) < 0.05 &&
        std::abs(card->target_zoom - card->current_zoom) < 0.05;
    if (settled) {
        finish_card_motion(card);
        return;
    }
    publish_card_transform(card);
}

static QString entry_collapse_key(const QString &kind, const Title &title,
                                  const QString &source_name,
                                  const QString &item_id)
{
    // A logical card keeps its fold state when it moves between Preview and
    // Monitor or the cards are rebuilt after editing. Mask keys keep their
    // historical form so saved fold states survive the update.
    const QByteArray identity = (kind + QString::fromStdString(title.id) +
        QChar(0x1f) + source_name + QChar(0x1f) + item_id).toUtf8();
    return QStringLiteral("Masks/") + QString::fromLatin1(
        identity.toBase64(QByteArray::Base64UrlEncoding |
                          QByteArray::OmitTrailingEquals));
}

static std::vector<SceneMaskDock::MaskEntry> collect_mask_entries()
{
    std::map<QString, uint8_t> visible_sources;
    obs_enum_sources(collect_active_source, &visible_sources);
    obs_source_t *program_scene = obs_frontend_get_current_scene();
    collect_scene_sources(program_scene, kProgramFlag, visible_sources);
    if (program_scene)
        obs_source_release(program_scene);

    if (obs_frontend_preview_program_mode_active()) {
        obs_source_t *preview_scene = obs_frontend_get_current_preview_scene();
        collect_scene_sources(preview_scene, kPreviewFlag, visible_sources);
        if (preview_scene)
            obs_source_release(preview_scene);
    }

    std::vector<SceneMaskDock::MaskEntry> entries;
    for (const auto &[source_name, flags] : visible_sources) {
        obs_source_t *source =
            obs_get_source_by_name(source_name.toUtf8().constData());
        if (!source)
            continue;
        obs_data_t *settings = obs_source_get_settings(source);
        const auto title = resolve_title(settings);
        if (title && title_source_selectable_camera_count(*title) >= 2) {
            SceneMaskDock::MaskEntry entry;
            entry.kind = SceneMaskDock::MaskEntry::Kind::Camera;
            entry.source_name = source_name;
            entry.title_name = QString::fromStdString(title->name);
            entry.collapse_key = entry_collapse_key(
                QStringLiteral("camera"), *title, source_name, {});
            entry.title = title;
            entry.project_backed =
                *obs_data_get_string(settings, PROP_PROJECT_PATH) != '\0';
            entry.selected_camera = QString::fromUtf8(
                obs_data_get_string(settings, PROP_CAMERA_OVERRIDE));
            for (const auto &camera : title->cameras) {
                if (!camera.asset_space_owner_id.empty())
                    continue;
                entry.cameras.emplace_back(
                    QString::fromStdString(camera.id),
                    QString::fromStdString(camera.name.empty() ? camera.id
                                                               : camera.name));
            }
            entry.preview = (flags & kPreviewFlag) != 0;
            entry.program = (flags & kProgramFlag) != 0;
            entries.push_back(std::move(entry));
        }
        if (title) {
            for (const auto &[id, name] : scene_target_names(*title)) {
                SceneMaskDock::MaskEntry entry;
                entry.source_name = source_name;
                entry.title_name = QString::fromStdString(title->name);
                entry.layer_id = QString::fromStdString(id);
                entry.layer_name = QString::fromStdString(name);
                entry.collapse_key = entry_collapse_key(
                    {}, *title, source_name, entry.layer_id);
                const QString scene_key = scene_mask_key(id, "scene");
                const QString x_key = scene_mask_key(id, "x");
                const QString y_key = scene_mask_key(id, "y");
                const QString zoom_key = scene_mask_key(id, "zoom_percent");
                const QString smooth_key = scene_mask_key(id, "smooth_motion");
                const QString smoothness_key = scene_mask_key(id, "smoothness");
                entry.target_scene = QString::fromUtf8(
                    obs_data_get_string(settings, scene_key.toUtf8().constData()));
                entry.x = obs_data_get_double(settings, x_key.toUtf8().constData());
                entry.y = obs_data_get_double(settings, y_key.toUtf8().constData());
                const double stored_zoom =
                    obs_data_get_double(settings, zoom_key.toUtf8().constData());
                entry.zoom = std::clamp(stored_zoom > 0.0 ? stored_zoom : 100.0,
                                        1.0, 800.0);
                entry.smooth_motion = obs_data_get_bool(
                    settings, smooth_key.toUtf8().constData());
                entry.smoothness = std::clamp(
                    static_cast<int>(obs_data_get_int(
                        settings, smoothness_key.toUtf8().constData())),
                    1, 100);
                entry.preview = (flags & kPreviewFlag) != 0;
                entry.program = (flags & kProgramFlag) != 0;
                entries.push_back(std::move(entry));
            }
        }
        obs_data_release(settings);
        obs_source_release(source);
    }
    std::sort(entries.begin(), entries.end(),
              [](const SceneMaskDock::MaskEntry &a,
                 const SceneMaskDock::MaskEntry &b) {
                  if (a.program != b.program)
                      return a.program > b.program;
                  return a.identity() < b.identity();
              });
    return entries;
}

SceneMaskDock::SceneMaskDock(QWidget *parent) : QDockWidget(parent)
{
    // Object name kept from the Scene Masks dock so saved OBS layouts and the
    // Docks menu entry continue to restore it.
    setObjectName(QStringLiteral("FluxMotionSceneMasksDock"));
    setWindowTitle(fxm_tr("OBSTitles.FluxMotionSceneMasks"));
    setAllowedAreas(Qt::AllDockWidgetAreas);

    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    // Cards reflow to the dock width; camera tiles wrap into columns.
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    container_ = new QWidget(scroll_);
    cards_layout_ = new QVBoxLayout(container_);
    cards_layout_->setContentsMargins(4, 2, 4, 4);
    cards_layout_->setSpacing(3);
    empty_label_ = new QLabel(
        fxm_tr("OBSTitles.NoSceneMasksAreVisibleInPreview"),
        container_);
    empty_label_->setAlignment(Qt::AlignCenter);
    empty_label_->setWordWrap(true);
    cards_layout_->addWidget(empty_label_);
    cards_layout_->addStretch(1);
    scroll_->setWidget(container_);
    scroll_->setObjectName(QStringLiteral("fxmSceneMaskDockBody"));
    fxm::ui::apply_obs_dock_body_style(scroll_);
    setWidget(scroll_);

    refresh_timer_ = new QTimer(this);
    refresh_timer_->setInterval(500);
    connect(refresh_timer_, &QTimer::timeout, this, [this]() { refresh(); });
    connect(this, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) {
            refresh();
            refresh_timer_->start();
        } else {
            refresh_timer_->stop();
        }
    });
    refresh_timer_->start();
    QTimer::singleShot(0, this, [this]() { refresh(); });
}

SceneMaskDock::~SceneMaskDock() = default;

void SceneMaskDock::refresh()
{
    const auto entries = collect_mask_entries();
    bool same_identity = entries.size() == cards_.size();
    if (same_identity) {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].identity() != cards_[i]->identity) {
                same_identity = false;
                break;
            }
        }
    }
    if (!same_identity)
        rebuild_cards(entries);
    else
        update_cards(entries);
}

void SceneMaskDock::build_camera_card(MaskCard &card, const MaskEntry &entry,
                                      QVBoxLayout *outer)
{
    auto *refresh_previews = compact_button(
        fxm_tr("OBSTitles.Refresh"),
        fxm_tr("OBSTitles.CameraPreviewRefresh"), card.root);
    refresh_previews->setObjectName(QStringLiteral("sceneMaskPill"));
    refresh_previews->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *source_line = new SceneMaskElidedLabel(card.root);
    source_line->setFont(compact_font(card.root));
    source_line->set_full_text(entry.source_name);
    make_muted(source_line);
    auto *meta = new QHBoxLayout();
    meta->setSpacing(4);
    meta->addWidget(source_line, 1);
    meta->addWidget(refresh_previews);
    outer->addLayout(meta);

    card.camera_tiles = new CameraTileList(card.root);
    card.camera_ids.clear();
    const QPixmap placeholder = camera_preview_placeholder();
    auto add_tile = [&](const QString &id, const QString &name) {
        auto *item = new QListWidgetItem(QIcon(placeholder), name);
        item->setToolTip(name);
        card.camera_tiles->addItem(item);
        card.camera_ids.push_back(id);
    };
    add_tile(QString(), fxm_tr("OBSTitles.CameraFollowTimeline"));
    for (const auto &[id, name] : entry.cameras)
        add_tile(id, name);
    card.camera_tiles->fit_height();
    outer->addWidget(card.camera_tiles);

    MaskCard *card_ptr = &card;
    // Selection (not the current item) so mouse, keyboard and accessibility
    // tools all switch the camera.
    connect(card.camera_tiles, &QListWidget::itemSelectionChanged, card.root,
            [card_ptr]() {
                const auto selected = card_ptr->camera_tiles->selectedItems();
                if (selected.isEmpty())
                    return;
                const int row = card_ptr->camera_tiles->row(selected.front());
                if (row < 0 || row >= static_cast<int>(card_ptr->camera_ids.size()))
                    return;
                update_source_string_setting(card_ptr->source_name,
                                             PROP_CAMERA_OVERRIDE,
                                             card_ptr->camera_ids[row]);
            });
    connect(refresh_previews, &QToolButton::clicked, card.root,
            [this, card_ptr]() {
                // Drop this graphic's cached frames and render them again.
                auto &cache = camera_preview_cache();
                for (const QString &id : card_ptr->camera_ids) {
                    const QString key =
                        card_ptr->preview_hash + QChar(0x1f) + id;
                    cache.erase(key);
                    const QString path = camera_preview_disk_path(key);
                    if (!path.isEmpty())
                        QFile::remove(path);
                }
                card_ptr->preview_hash.clear();
                refresh();
            });
}

void SceneMaskDock::build_mask_card(MaskCard &card, const MaskEntry &entry,
                                    QVBoxLayout *outer)
{
    const QFont small = compact_font(card.root);
    card.target = new SceneMaskElidedLabel(card.root);
    card.target->setFont(small);
    make_muted(card.target);
    auto *reset = icon_button("scene-mask-center.svg",
                              fxm_tr("OBSTitles.Center"), card.root);
    auto *zoom_reset = icon_button("scene-mask-zoom-reset.svg",
                                   fxm_tr("OBSTitles.Reset100"), card.root);
    auto *top = new QHBoxLayout();
    top->setSpacing(3);
    top->addWidget(card.target, 1);
    top->addWidget(reset);
    top->addWidget(zoom_reset);
    outer->addLayout(top);

    // Drag pad with its readout; sits to the right of the sliders.
    auto *pad = new QWidget(card.root);
    card.joystick = new SceneMaskJoystick(pad);
    card.joystick->setFixedSize(46, 46);
    card.position = new QLabel(pad);
    card.position->setFont(small);
    card.position->setMinimumWidth(
        card.position->fontMetrics().horizontalAdvance(QStringLiteral("X -999.9")));
    auto *pad_row = new QHBoxLayout(pad);
    pad_row->setContentsMargins(0, 0, 0, 0);
    pad_row->setSpacing(5);
    pad_row->addWidget(card.joystick, 0, Qt::AlignTop);
    pad_row->addWidget(card.position, 0, Qt::AlignVCenter);
    pad_row->addStretch(1);

    // Zoom and smoothing share one grid so their sliders line up.
    auto *wide = zoom_rocker_button(
        QStringLiteral("W"), QStringLiteral("Zoom out (wide)"), card.root);
    auto *tele = zoom_rocker_button(
        QStringLiteral("T"), QStringLiteral("Zoom in (tele)"), card.root);
    auto *rocker = new QHBoxLayout();
    rocker->setSpacing(2);
    rocker->addWidget(wide);
    rocker->addWidget(tele);
    rocker->addStretch(1);
    card.zoom = new QSlider(Qt::Horizontal, card.root);
    card.zoom->setRange(0, kZoomSliderSteps);
    card.zoom->setPageStep(25);
    card.zoom->setMinimumWidth(20);
    card.zoom->setToolTip(fxm_tr("OBSTitles.Zoom"));
    card.zoom_value = new QLabel(card.root);
    card.zoom_value->setFont(small);
    card.zoom_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    card.smooth = new QCheckBox(fxm_tr("OBSTitles.Smooth"), card.root);
    card.smooth->setFont(small);
    card.smooth->setChecked(entry.smooth_motion);
    card.smooth->setToolTip(fxm_tr("OBSTitles.SmoothMotion") + QStringLiteral(
        ": ease position and zoom changes, including Center and Reset."));
    card.smoothness = new QSlider(Qt::Horizontal, card.root);
    card.smoothness->setRange(1, 100);
    card.smoothness->setValue(entry.smoothness);
    card.smoothness->setEnabled(entry.smooth_motion);
    card.smoothness->setMinimumWidth(20);
    card.smoothness->setToolTip(QStringLiteral(
        "Higher values produce slower, smoother motion."));
    card.smoothness_value = new QLabel(
        QStringLiteral("%1%").arg(entry.smoothness), card.root);
    card.smoothness_value->setFont(small);
    card.smoothness_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    card.zoom_value->setMinimumWidth(
        card.zoom_value->fontMetrics().horizontalAdvance(QStringLiteral("800%")));

    auto *slider_box = new QWidget(card.root);
    auto *sliders = new QGridLayout(slider_box);
    sliders->setContentsMargins(0, 0, 0, 0);
    sliders->setHorizontalSpacing(5);
    sliders->setVerticalSpacing(4);
    sliders->setColumnStretch(1, 1);
    sliders->addLayout(rocker, 0, 0);
    sliders->addWidget(card.zoom, 0, 1);
    sliders->addWidget(card.zoom_value, 0, 2);
    sliders->addWidget(card.smooth, 1, 0);
    sliders->addWidget(card.smoothness, 1, 1);
    sliders->addWidget(card.smoothness_value, 1, 2);
    sliders->setRowStretch(2, 1);
    outer->addWidget(new SceneMaskSplitRow(slider_box, pad, card.root));

    card.motion_timer = new QTimer(card.root);
    card.motion_timer->setInterval(16);

    MaskCard *card_ptr = &card;
    card.joystick->position_changed =
        [card_ptr](double x, double y) {
            set_card_motion_target(card_ptr, x, y, card_ptr->target_zoom);
        };
    connect(reset, &QToolButton::clicked, card.root,
            [card_ptr]() {
                set_card_motion_target(card_ptr, 0.0, 0.0,
                                       card_ptr->target_zoom);
            });
    const auto step_zoom = [card_ptr](int direction) {
        const double step =
            std::max(1.0, std::round(card_ptr->target_zoom * 0.02));
        set_card_motion_target(card_ptr, card_ptr->target_x,
                               card_ptr->target_y,
                               card_ptr->target_zoom + direction * step);
    };
    connect(wide, &QToolButton::clicked, card.root,
            [step_zoom]() { step_zoom(-1); });
    connect(tele, &QToolButton::clicked, card.root,
            [step_zoom]() { step_zoom(1); });
    connect(card.zoom, &QSlider::valueChanged, card.root,
            [card_ptr](int value) {
                set_card_motion_target(card_ptr, card_ptr->target_x,
                                       card_ptr->target_y,
                                       slider_to_zoom(value));
            });
    connect(zoom_reset, &QToolButton::clicked, card.root,
            [card_ptr]() {
                set_card_motion_target(card_ptr, card_ptr->target_x,
                                       card_ptr->target_y, 100.0);
            });
    connect(card.smooth, &QCheckBox::toggled, card.root,
            [card_ptr](bool enabled) {
                card_ptr->smoothness->setEnabled(enabled);
                update_source_bool_setting(
                    card_ptr->source_name,
                    scene_mask_key(card_ptr->layer_id, "smooth_motion"),
                    enabled);
                if (!enabled && card_ptr->motion_timer &&
                    card_ptr->motion_timer->isActive())
                    finish_card_motion(card_ptr);
            });
    connect(card.smoothness, &QSlider::valueChanged, card.root,
            [card_ptr](int value) {
                card_ptr->smoothness_amount = std::clamp(value, 1, 100);
                card_ptr->smoothness_value->setText(
                    QStringLiteral("%1%").arg(card_ptr->smoothness_amount));
                update_source_int_setting(
                    card_ptr->source_name,
                    scene_mask_key(card_ptr->layer_id, "smoothness"),
                    card_ptr->smoothness_amount);
            });
    connect(card.motion_timer, &QTimer::timeout, card.root,
            [card_ptr]() { advance_card_motion(card_ptr); });
}

void SceneMaskDock::rebuild_cards(const std::vector<MaskEntry> &entries)
{
    preview_jobs_.clear();
    while (QLayoutItem *item = cards_layout_->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }
    cards_.clear();

    empty_label_ = new QLabel(
        fxm_tr("OBSTitles.NoSceneMasksAreVisibleInPreview"),
        container_);
    empty_label_->setAlignment(Qt::AlignCenter);
    empty_label_->setWordWrap(true);
    empty_label_->setVisible(entries.empty());
    cards_layout_->addWidget(empty_label_);

    QString current_section;
    QVBoxLayout *section_layout = nullptr;
    for (const auto &entry : entries) {
        const QString section = entry.program
            ? QStringLiteral("MONITOR") : QStringLiteral("PREVIEW");
        if (section != current_section) {
            current_section = section;
            auto *section_panel = new SceneMaskPanel(section,
                entry.program ? QStringLiteral("Sections/Monitor")
                              : QStringLiteral("Sections/Preview"), container_);
            section_panel->setObjectName(QStringLiteral("sceneMaskSection"));
            section_panel->title_label()->setFont(compact_font(section_panel));
            make_muted(section_panel->title_label());
            section_panel->layout()->setContentsMargins(0, 1, 0, 0);
            fxm::ui::ObsThemedStyle::install(section_panel, [](const QString &selector) {
                return QStringLiteral("QFrame%1{border-top:1px solid %2;}")
                    .arg(selector, fxm::ui::obs_border_color().name());
            });
            cards_layout_->addWidget(section_panel);
            section_layout = section_panel->content_layout();
        }
        auto card = std::make_unique<MaskCard>();
        card->identity = entry.identity();
        card->kind = entry.kind;
        card->source_name = entry.source_name;
        card->layer_id = entry.layer_id.toStdString();
        card->current_x = card->target_x = entry.x;
        card->current_y = card->target_y = entry.y;
        card->current_zoom = card->target_zoom = entry.zoom;
        card->smoothness_amount = entry.smoothness;
        const bool camera_card = entry.kind == MaskEntry::Kind::Camera;
        // The source name is on the muted line below the heading.
        const QString heading = camera_card ? fxm_tr("OBSTitles.Camera")
                                            : entry.layer_name;
        auto *panel = new SceneMaskPanel(heading, entry.collapse_key,
                                         section_layout->parentWidget());
        card->root = panel;
        card->root->setObjectName(QStringLiteral("sceneMaskControlCard"));
        fxm::ui::ObsThemedStyle::install(card->root, control_card_style);
        card->status = new QLabel(QStringLiteral("PVW"), panel);
        card->status->setFont(compact_font(panel, -2.0));
        card->status->setToolTip(QStringLiteral("Also in Preview"));
        card->status->setVisible(false);
        make_muted(card->status);
        panel->add_header_widget(card->status);
        if (camera_card)
            build_camera_card(*card, entry, panel->content_layout());
        else
            build_mask_card(*card, entry, panel->content_layout());

        section_layout->addWidget(card->root);
        cards_.push_back(std::move(card));
    }
    cards_layout_->addStretch(1);
    update_cards(entries);
    // There is no horizontal scrolling, so the dock must not be squeezed
    // narrower than its cards.
    container_->ensurePolished();
    cards_layout_->activate();
    scroll_->setMinimumWidth(
        entries.empty() ? 0
                        : container_->minimumSizeHint().width() +
                              scroll_->verticalScrollBar()->sizeHint().width() +
                              2 * scroll_->frameWidth());
}

void SceneMaskDock::queue_camera_previews(MaskCard &card,
                                          const std::shared_ptr<Title> &title)
{
    if (!card.camera_tiles || !title)
        return;
    const QString hash = CacheManager::instance().contentHashForTitle(*title);
    if (hash == card.preview_hash)
        return;
    card.preview_hash = hash;
    auto &cache = camera_preview_cache();
    if (cache.size() > 96)
        cache.clear();
    const QPointer<QListWidget> tiles = card.camera_tiles;
    for (std::size_t row = 0; row < card.camera_ids.size(); ++row) {
        const QString key = hash + QChar(0x1f) + card.camera_ids[row];
        auto cached = cache.find(key);
        if (cached == cache.end()) {
            const QPixmap stored = load_camera_preview_from_disk(key);
            if (!stored.isNull())
                cached = cache.emplace(key, stored).first;
        }
        if (cached != cache.end()) {
            if (QListWidgetItem *item = tiles->item(static_cast<int>(row)))
                item->setIcon(QIcon(cached->second));
            continue;
        }
        preview_jobs_.push_back(
            PreviewJob{tiles, static_cast<int>(row), title,
                       card.camera_ids[row], key});
    }
    schedule_preview_job();
}

void SceneMaskDock::schedule_preview_job()
{
    if (preview_job_scheduled_ || preview_jobs_.empty())
        return;
    preview_job_scheduled_ = true;
    // One GPU readback per event-loop turn keeps the OBS UI responsive.
    QTimer::singleShot(0, this, [this]() {
        preview_job_scheduled_ = false;
        if (preview_jobs_.empty())
            return;
        PreviewJob job = std::move(preview_jobs_.front());
        preview_jobs_.erase(preview_jobs_.begin());
        if (job.tiles && job.title) {
            const QPixmap pixmap =
                render_camera_preview(*job.title, job.camera_id);
            camera_preview_cache()[job.key] = pixmap;
            save_camera_preview_to_disk(job.key, pixmap);
            if (QListWidgetItem *item = job.tiles->item(job.row))
                item->setIcon(QIcon(pixmap));
        }
        schedule_preview_job();
    });
}

void SceneMaskDock::update_cards(const std::vector<MaskEntry> &entries)
{
    if (empty_label_)
        empty_label_->setVisible(entries.empty());
    const uint64_t store_revision = TitleDataStore::instance().revision();
    for (std::size_t i = 0; i < entries.size() && i < cards_.size(); ++i) {
        const auto &entry = entries[i];
        auto &card = *cards_[i];
        card.status->setVisible(entry.preview && entry.program);
        if (card.kind == MaskEntry::Kind::Camera) {
            if (card.camera_tiles) {
                const auto found = std::find(card.camera_ids.begin(),
                                             card.camera_ids.end(),
                                             entry.selected_camera);
                // An unknown or stale id renders the authored camera.
                const int row = found == card.camera_ids.end()
                    ? 0 : static_cast<int>(found - card.camera_ids.begin());
                QListWidgetItem *wanted = card.camera_tiles->item(row);
                if (wanted && !wanted->isSelected()) {
                    const QSignalBlocker blocker(card.camera_tiles);
                    card.camera_tiles->setCurrentRow(row);
                }
            }
            // Previews are static: re-render only when the graphic changes.
            const bool title_changed = entry.project_backed
                ? entry.title != card.title
                : store_revision != card.seen_store_revision;
            if (title_changed || card.preview_hash.isEmpty()) {
                card.title = entry.title;
                card.project_backed = entry.project_backed;
                card.seen_store_revision = store_revision;
                queue_camera_previews(card, entry.title);
            }
            continue;
        }
        const QString target = entry.target_scene.isEmpty()
            ? fxm_tr("OBSTitles.TargetSceneNotAssigned")
            : fxm_tr("OBSTitles.TargetScene").arg(entry.target_scene);
        card.target->set_full_text(
            QStringLiteral("%1 \u2192 %2").arg(
                entry.source_name,
                entry.target_scene.isEmpty() ? QStringLiteral("\u2014")
                                             : entry.target_scene));
        card.target->setToolTip(entry.source_name + QStringLiteral("\n") + target);
        {
            const QSignalBlocker blocker(card.smooth);
            card.smooth->setChecked(entry.smooth_motion);
            card.smoothness->setEnabled(entry.smooth_motion);
        }
        {
            const QSignalBlocker blocker(card.smoothness);
            card.smoothness_amount = entry.smoothness;
            card.smoothness->setValue(entry.smoothness);
            card.smoothness_value->setText(
                QStringLiteral("%1%").arg(entry.smoothness));
        }
        if (!card.motion_timer->isActive()) {
            card.current_x = card.target_x = entry.x;
            card.current_y = card.target_y = entry.y;
            card.current_zoom = card.target_zoom = entry.zoom;
            card.position->setText(position_text(entry.x, entry.y));
            card.joystick->set_position(entry.x, entry.y);
            if (!card.zoom->isSliderDown()) {
                const QSignalBlocker blocker(card.zoom);
                card.zoom->setValue(zoom_to_slider(entry.zoom));
            }
            card.zoom_value->setText(zoom_text(entry.zoom));
        }
    }
}
