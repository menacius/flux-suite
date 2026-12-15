#include "flux-flare-dialog.h"

#include "title-assets.h"
#include "title-localization.h"
#include "fxm-theme-style.h"
#include "fxm-modern-controls.h"
#include "fxm-color-popup.h"
#include "fxm-paint-swatch.h"
#include "effect-param-controls.h"
#include "title-effect-registry.h"
#include "../ui/fxm-angle-dial.h"

#include <obs-module.h>
#include <graphics/graphics.h>

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fxm::flare {

namespace {

constexpr int kPresetRole = Qt::UserRole;
constexpr double kPiValue = 3.14159265358979323846;
const QSize kPresetThumb(128, 72);
const QSize kStackThumb(64, 36);

QString preset_folder_path()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
           QStringLiteral("/flare-presets");
}

bool read_definition_file(const QString &path, Definition *definition)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 512 * 1024)
        return false;
    return definition_from_json(file.readAll().toStdString(), definition);
}

bool write_definition_file(const QString &path, const Definition &definition)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const std::string json = definition_to_json(definition);
    file.write(json.data(), static_cast<qint64>(json.size()));
    return file.commit();
}

QColor argb_color(uint32_t argb)
{
    return QColor((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
}

/* The same header strip a dock panel wears. */
QLabel *panel_header(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setStyleSheet(fxm_themed(QStringLiteral(
        "background: @window; border-bottom: 1px solid @border; padding: 5px 8px;"
        "font-weight: 600;")));
    return label;
}

QString muted_style()
{
    return fxm_themed(QStringLiteral("color: @muted; font-size: 11px; background: transparent;"));
}

QToolButton *bar_button(const char *icon, const QString &text, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setIcon(fxm_icon(icon));
    button->setText(text);
    button->setToolTip(text);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    return button;
}

/* A selected thumbnail must keep its own colours. */
QIcon thumbnail_icon(const QImage &image)
{
    const QPixmap pixmap = QPixmap::fromImage(image);
    QIcon icon(pixmap);
    icon.addPixmap(pixmap, QIcon::Selected);
    return icon;
}

bool same_globals(const Globals &a, const Globals &b)
{
    return a.brightness == b.brightness && a.scale == b.scale && a.rotation == b.rotation &&
           a.x == b.x && a.y == b.y && a.tint == b.tint;
}

} // namespace

std::vector<Definition> user_presets()
{
    std::vector<Definition> result;
    const QDir dir(preset_folder_path());
    const QStringList files = dir.entryList({QStringLiteral("*.fluxflare")}, QDir::Files, QDir::Name);
    for (const QString &name : files) {
        Definition definition;
        if (!read_definition_file(dir.filePath(name), &definition))
            continue;
        definition.folder = QStringLiteral("My presets");
        result.push_back(std::move(definition));
    }
    return result;
}

/* Renders a stack off screen with the compositor's renderer and shader. */
class FlareDialog::Painter {
public:
    ~Painter()
    {
        obs_enter_graphics();
        renderer_.reset();
        if (target_)
            gs_texrender_destroy(target_);
        if (stage_)
            gs_stagesurface_destroy(stage_);
        if (background_)
            gs_texture_destroy(background_);
        registry_.reset();
        obs_leave_graphics();
    }

    /* `background` is premultiplied ARGB32 of any size; null means black. */
    QImage render(const Definition &definition, Frame frame, const QImage &background,
                  double opacity, int blend_mode)
    {
        if (frame.width == 0 || frame.height == 0)
            return {};
        QImage result;
        obs_enter_graphics();
        gs_effect_t *effect = registry_.compile(LayerEffectType::LensFlare);
        if (!renderer_)
            renderer_ = std::make_unique<Renderer>();
        if (!target_)
            target_ = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
        if (effect && target_ && prepare_background(background) &&
            renderer_->accumulate(effect, definition, frame)) {
            gs_texrender_reset(target_);
            if (gs_texrender_begin(target_, frame.width, frame.height)) {
                vec4 clear;
                vec4_zero(&clear);
                gs_clear(GS_CLEAR_COLOR, &clear, 1.0f, 0);
                gs_ortho(0.0f, static_cast<float>(frame.width), 0.0f,
                         static_cast<float>(frame.height), -100.0f, 100.0f);
                gs_blend_state_push();
                gs_enable_blending(false);
                renderer_->bind_composite(effect, definition, frame);
                if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "image"))
                    gs_effect_set_texture(p, background_);
                if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "opacity"))
                    gs_effect_set_float(p, static_cast<float>(opacity));
                if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "blendMode"))
                    gs_effect_set_int(p, blend_mode);
                while (gs_effect_loop(effect, "Draw"))
                    gs_draw_sprite(background_, 0, frame.width, frame.height);
                gs_blend_state_pop();
                gs_texrender_end(target_);
                result = read_back(frame.width, frame.height);
            }
        }
        obs_leave_graphics();
        return result;
    }

private:
    bool prepare_background(const QImage &image)
    {
        const qint64 key = image.isNull() ? 0 : image.cacheKey();
        if (background_ && key == background_key_)
            return true;
        if (background_)
            gs_texture_destroy(background_);
        QImage source = image.isNull() ? QImage(4, 4, QImage::Format_ARGB32_Premultiplied)
                                       : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (image.isNull())
            source.fill(QColor(11, 12, 16));
        const uint8_t *data = source.constBits();
        background_ = gs_texture_create(static_cast<uint32_t>(source.width()),
                                        static_cast<uint32_t>(source.height()), GS_BGRA, 1,
                                        &data, 0);
        background_key_ = key;
        return background_ != nullptr;
    }

    QImage read_back(uint32_t width, uint32_t height)
    {
        if (stage_ && (gs_stagesurface_get_width(stage_) != width ||
                       gs_stagesurface_get_height(stage_) != height)) {
            gs_stagesurface_destroy(stage_);
            stage_ = nullptr;
        }
        if (!stage_)
            stage_ = gs_stagesurface_create(width, height, GS_BGRA);
        if (!stage_)
            return {};
        gs_stage_texture(stage_, gs_texrender_get_texture(target_));
        uint8_t *data = nullptr;
        uint32_t line = 0;
        if (!gs_stagesurface_map(stage_, &data, &line))
            return {};
        QImage image(static_cast<int>(width), static_cast<int>(height),
                     QImage::Format_ARGB32_Premultiplied);
        for (uint32_t y = 0; y < height; ++y)
            std::memcpy(image.scanLine(static_cast<int>(y)), data + size_t(y) * line,
                        size_t(width) * 4);
        gs_stagesurface_unmap(stage_);
        return image;
    }

    TitleEffectRegistry registry_;
    std::unique_ptr<Renderer> renderer_;
    gs_texrender_t *target_ = nullptr;
    gs_stagesurf_t *stage_ = nullptr;
    gs_texture_t *background_ = nullptr;
    qint64 background_key_ = -1;
};

namespace {

/* A frame for a thumbnail: the whole image is the lens, light up and left. */
Frame thumbnail_frame(const QSize &size, const QPointF &light)
{
    Frame frame;
    frame.width = static_cast<uint32_t>(size.width());
    frame.height = static_cast<uint32_t>(size.height());
    frame.light = QPointF(light.x() * size.width(), light.y() * size.height());
    frame.middle = QPointF(size.width() * 0.5, size.height() * 0.5);
    frame.light_in_frame = light;
    frame.frame_width = size.width();
    return frame;
}

} // namespace

/* The canvas view: shows the render and lets the light be dragged. */
class FlareDialog::Preview final : public QWidget {
public:
    explicit Preview(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(480, 270);
        setCursor(Qt::CrossCursor);
    }

    std::function<void(const QPointF &)> moved; /* canvas coordinates 0..1 */
    std::function<void()> resized;
    QImage image;
    QPointF light;
    QPointF middle;
    QSize canvas;

    QRect view() const
    {
        const QSize fitted = canvas.scaled(size() - QSize(16, 16), Qt::KeepAspectRatio);
        return QRect(QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2),
                     fitted);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), fxm_theme_color("@gutter"));
        const QRect area = view();
        painter.fillRect(area, QColor(11, 12, 16));
        if (!image.isNull()) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(area, image);
        }
        painter.setRenderHint(QPainter::Antialiasing);
        const auto place = [&area](const QPointF &p) {
            return QPointF(area.left() + p.x() * area.width(), area.top() + p.y() * area.height());
        };
        const QPointF at = place(light);
        painter.setClipRect(area);
        painter.setPen(QPen(QColor(255, 255, 255, 70), 1.0, Qt::DashLine));
        painter.drawLine(at, place(middle + (middle - light)));
        painter.setPen(QPen(fxm_theme_color("@accent"), 1.6));
        painter.drawEllipse(at, 7.0, 7.0);
        for (const QPointF &arm : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)})
            painter.drawLine(at + arm * 4.0, at + arm * 12.0);
    }

    void resizeEvent(QResizeEvent *) override
    {
        if (resized)
            resized();
    }

    void mousePressEvent(QMouseEvent *event) override { drag(event); }
    void mouseMoveEvent(QMouseEvent *event) override { drag(event); }

private:
    void drag(QMouseEvent *event)
    {
        const QRect area = view();
        if (!(event->buttons() & Qt::LeftButton) || area.isEmpty() || !moved)
            return;
        moved(QPointF((event->position().x() - area.left()) / area.width(),
                      (event->position().y() - area.top()) / area.height()));
    }
};

/* One parameter: a scrubbable label, a slider and a field, as in the
 * effects inspector. */
struct FlareDialog::Row {
    static void add(FlareDialog *dialog, QFormLayout *form, const QString &name,
                    double minimum, double maximum, double step, double value,
                    double reset_value, bool percent, bool degrees,
                    std::function<void(double)> apply)
    {
        QWidget *host = form->parentWidget();
        auto *field = new QWidget(host);
        auto *layout = new QHBoxLayout(field);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto *slider = new QSlider(Qt::Horizontal, field);
        auto *spin = new fxm::effects::ui::ParamSpinBox(field);
        spin->setRange(minimum, maximum);
        spin->setDecimals(3);
        spin->setSingleStep(step);
        if (percent)
            spin->setPercent();
        if (degrees)
            fxm::effects::ui::set_degrees(spin);
        spin->setValue(value);
        spin->setFixedWidth(78);
        spin->setFixedHeight(24);
        constexpr int kSteps = 1000;
        slider->setRange(0, kSteps);
        const auto position = [minimum, maximum](double v) {
            return static_cast<int>(std::lround((v - minimum) / (maximum - minimum) * 1000.0));
        };
        slider->setValue(position(value));
        layout->addWidget(slider, 1);
        layout->addWidget(spin);

        auto *label = new NumericDragLabel(name, field, host);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setFixedWidth(fxm::effects::ui::kLabelWidth);
        label->setMinimumHeight(24);
        label->setStyleSheet(muted_style());
        label->setToolTip(fxm_tr("OBSTitles.DragToAdjustDoubleClickToResetTooltip"));
        label->installEventFilter(new fxm::effects::ui::DoubleClickFilter(
            [spin, reset_value]() { spin->setValue(reset_value); }, label));
        form->addRow(label, field);
        if (degrees)
            fxm_attach_angle_dial(spin);

        QObject::connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), dialog,
                         [slider, position, apply, dialog](double v) {
            const QSignalBlocker blocker(slider);
            slider->setValue(position(v));
            apply(v);
            dialog->edited();
        });
        QObject::connect(slider, &QSlider::valueChanged, spin,
                         [spin, minimum, maximum](int v) {
            spin->setValue(minimum + (maximum - minimum) * v / 1000.0);
        });
    }

    static void add_color(FlareDialog *dialog, QFormLayout *form, const QString &name,
                          const QColor &value, std::function<void(const QColor &)> apply)
    {
        QWidget *host = form->parentWidget();
        auto *button = new fxm::ui::PaintSwatchButton(host);
        button->setProperty("fxmPreserveButtonMetrics", true);
        button->setFixedHeight(24);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(value.name().toUpper());
        button->setAccessibleName(name);
        fxm::ui::set_swatch_brush(button, QBrush(value));
        auto *label = new QLabel(fxm::effects::ui::clean_label(name), host);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setFixedWidth(fxm::effects::ui::kLabelWidth);
        label->setStyleSheet(muted_style());
        form->addRow(label, button);
        auto current = std::make_shared<QColor>(value);
        QObject::connect(button, &QPushButton::clicked, dialog,
                         [dialog, button, apply, current, name]() {
            const QColor before = *current;
            const auto show = [dialog, button, apply, current](const QColor &color) {
                *current = color;
                fxm::ui::set_swatch_brush(button, QBrush(color));
                button->setToolTip(color.name().toUpper());
                apply(color);
                dialog->edited();
            };
            if (!fxm_edit_color_popup(button, name, before, show) && *current != before)
                show(before);
        });
    }
};

FlareDialog::FlareDialog(const Definition &definition, const Globals &globals,
                         const PreviewContext &context, QWidget *parent)
    : QDialog(parent), state_{definition, globals}, context_(context),
      painter_(std::make_unique<Painter>())
{
    setWindowTitle(fxm_tr("OBSTitles.FlareDesigner"));
    setWindowIcon(fxm_brand_icon());
    resize(1240, 820);

    history_timer_.setSingleShot(true);
    history_timer_.setInterval(400);
    preview_timer_.setSingleShot(true);
    preview_timer_.setInterval(0);
    thumbnail_timer_.setSingleShot(true);
    thumbnail_timer_.setInterval(120);
    animation_timer_.setInterval(40);
    connect(&history_timer_, &QTimer::timeout, this, [this]() { commit_history(); });
    connect(&preview_timer_, &QTimer::timeout, this, [this]() { refresh_preview(); });
    connect(&thumbnail_timer_, &QTimer::timeout, this,
            [this]() { refresh_stack_thumbnail(selected_); });
    connect(&animation_timer_, &QTimer::timeout, this, [this]() {
        if (!state_.definition.animated())
            return;
        animation_time_ += 0.04;
        preview_timer_.start();
    });

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(build_top_bar());

    auto *upper = new QSplitter(Qt::Horizontal, this);
    preview_ = new Preview(upper);
    preview_->canvas = context_.canvas;
    preview_->resized = [this]() { preview_timer_.start(); };
    preview_->moved = [this](const QPointF &canvas_point) {
        /* Back from canvas space to the layer box the position lives in. */
        const QPointF p(canvas_point.x() * context_.canvas.width(),
                        canvas_point.y() * context_.canvas.height());
        const QPointF o(context_.origin.x() * context_.canvas.width(),
                        context_.origin.y() * context_.canvas.height());
        const QPointF a(context_.axis_x.x() * context_.canvas.width(),
                        context_.axis_x.y() * context_.canvas.height());
        const QPointF b(context_.axis_y.x() * context_.canvas.width(),
                        context_.axis_y.y() * context_.canvas.height());
        const double det = a.x() * b.y() - a.y() * b.x();
        if (std::abs(det) < 1e-9)
            return;
        const QPointF d = p - o;
        state_.globals.x = std::clamp((d.x() * b.y() - d.y() * b.x()) / det, -4.0, 4.0);
        state_.globals.y = std::clamp((a.x() * d.y() - a.y() * d.x()) / det, -4.0, 4.0);
        rebuild_global_page();
        edited();
    };
    upper->addWidget(preview_);
    upper->addWidget(build_stack_panel());
    upper->setStretchFactor(0, 1);
    upper->setSizes({900, 340});
    upper->setChildrenCollapsible(false);

    auto *lower = new QSplitter(Qt::Horizontal, this);
    lower->addWidget(build_parameter_panel());
    lower->addWidget(build_browser_panel());
    lower->setStretchFactor(1, 1);
    lower->setSizes({440, 800});
    lower->setChildrenCollapsible(false);

    auto *rows = new QSplitter(Qt::Vertical, this);
    rows->addWidget(upper);
    rows->addWidget(lower);
    rows->setStretchFactor(0, 1);
    rows->setSizes({440, 320});
    rows->setChildrenCollapsible(false);
    root->addWidget(rows, 1);

    auto *footer = new QWidget(this);
    footer->setProperty("fxmBar", QStringLiteral("bottom"));
    footer->setAttribute(Qt::WA_StyledBackground);
    auto *footer_layout = new QHBoxLayout(footer);
    footer_layout->setContentsMargins(12, 8, 12, 8);
    auto *hint = new QLabel(fxm_tr("OBSTitles.FlareDragHint"), footer);
    hint->setStyleSheet(muted_style());
    footer_layout->addWidget(hint);
    footer_layout->addStretch(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, footer);
    buttons->button(QDialogButtonBox::Ok)->setMinimumWidth(96);
    buttons->button(QDialogButtonBox::Cancel)->setMinimumWidth(96);
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    footer_layout->addWidget(buttons);
    root->addWidget(footer);

    history_.push_back(state_);
    refresh_all();
    animation_timer_.start();
}

FlareDialog::~FlareDialog() = default;

QWidget *FlareDialog::build_top_bar()
{
    auto *bar = new QWidget(this);
    bar->setProperty("fxmBar", QStringLiteral("top"));
    bar->setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(8, 5, 8, 5);
    layout->setSpacing(2);

    undo_ = bar_button("undo.svg", fxm_tr("OBSTitles.FlareUndo"), bar);
    redo_ = bar_button("redo.svg", fxm_tr("OBSTitles.FlareRedo"), bar);
    undo_->setShortcut(QKeySequence::Undo);
    redo_->setShortcut(QKeySequence::Redo);
    auto *clear = bar_button("delete.svg", fxm_tr("OBSTitles.FlareClearAll"), bar);
    auto *copy = bar_button("duplicate.svg", fxm_tr("OBSTitles.FlareCopy"), bar);
    auto *paste = bar_button("chart-data-paste.svg", fxm_tr("OBSTitles.FlarePaste"), bar);
    for (QToolButton *button : {undo_, redo_, clear, copy, paste})
        layout->addWidget(button);

    layout->addStretch(1);
    preset_name_ = new QLabel(bar);
    layout->addWidget(preset_name_);
    layout->addStretch(1);

    auto *background = new FxmSwitch(fxm_tr("OBSTitles.FlareShowBackground"), bar);
    background->setChecked(show_background_);
    layout->addWidget(background);
    layout->addSpacing(10);
    auto *save = bar_button("save.svg", fxm_tr("OBSTitles.FlareSavePreset"), bar);
    auto *import = bar_button("import.svg", fxm_tr("OBSTitles.FlareImport"), bar);
    auto *export_button = bar_button("export.svg", fxm_tr("OBSTitles.FlareExport"), bar);
    for (QToolButton *button : {save, import, export_button})
        layout->addWidget(button);

    connect(undo_, &QToolButton::clicked, this, [this]() {
        commit_history();
        restore(history_index_ - 1);
    });
    connect(redo_, &QToolButton::clicked, this, [this]() { restore(history_index_ + 1); });
    connect(clear, &QToolButton::clicked, this, [this]() {
        state_.definition.objects.clear();
        state_.definition.name = fxm_tr("OBSTitles.Custom");
        solo_ = -1;
        selected_ = 0;
        edited();
        refresh_all();
    });
    connect(copy, &QToolButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(
            QString::fromStdString(definition_to_json(state_.definition)));
    });
    connect(paste, &QToolButton::clicked, this, [this]() { paste_preset(); });
    connect(background, &QCheckBox::toggled, this, [this](bool on) {
        show_background_ = on;
        preview_timer_.start();
    });
    connect(save, &QToolButton::clicked, this, [this]() { save_preset(); });
    connect(import, &QToolButton::clicked, this, [this]() { import_preset(); });
    connect(export_button, &QToolButton::clicked, this, [this]() { export_preset(); });
    return bar;
}

QWidget *FlareDialog::build_stack_panel()
{
    auto *panel = new QWidget(this);
    panel->setMinimumWidth(280);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    stack_title_ = panel_header(QString(), panel);
    layout->addWidget(stack_title_);
    stack_ = new QListWidget(panel);
    stack_->setUniformItemSizes(true);
    layout->addWidget(stack_, 1);

    auto *bar = new QToolBar(panel);
    bar->setObjectName(QStringLiteral("FluxMotionDockToolbar"));
    bar->setIconSize(QSize(16, 16));
    QAction *duplicate = bar->addAction(fxm_icon("duplicate.svg"), fxm_tr("OBSTitles.FlareDuplicate"));
    QAction *up = bar->addAction(fxm_icon("move-up.svg"), fxm_tr("OBSTitles.FlareMoveUp"));
    QAction *down = bar->addAction(fxm_icon("move-down.svg"), fxm_tr("OBSTitles.FlareMoveDown"));
    QAction *remove = bar->addAction(fxm_icon("delete.svg"), fxm_tr("OBSTitles.FlareDelete"));
    remove->setShortcut(QKeySequence::Delete);
    layout->addWidget(bar);

    connect(stack_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!loading_ && row >= 0)
            select_object(row);
    });
    connect(stack_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        Object *object = selected_object();
        if (!object)
            return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, fxm_tr("OBSTitles.FlareRename"),
            fxm_tr("OBSTitles.FlareName"), QLineEdit::Normal, object->name, &ok).trimmed();
        if (!ok || name.isEmpty())
            return;
        object->name = name.left(64);
        edited();
        rebuild_stack();
        rebuild_object_page();
    });

    const auto changed = [this]() {
        solo_ = -1;
        edited();
        rebuild_stack();
        rebuild_object_page();
    };
    connect(duplicate, &QAction::triggered, this, [this, changed]() {
        auto &objects = state_.definition.objects;
        if (!selected_object() || objects.size() >= kMaxObjects)
            return;
        const Object copy = *selected_object();
        objects.insert(objects.begin() + selected_ + 1, copy);
        ++selected_;
        changed();
    });
    connect(remove, &QAction::triggered, this, [this, changed]() {
        auto &objects = state_.definition.objects;
        if (!selected_object())
            return;
        objects.erase(objects.begin() + selected_);
        selected_ = std::max(0, std::min(selected_, static_cast<int>(objects.size()) - 1));
        changed();
    });
    const auto move = [this, changed](int direction) {
        auto &objects = state_.definition.objects;
        const int to = selected_ + direction;
        if (!selected_object() || to < 0 || to >= static_cast<int>(objects.size()))
            return;
        std::swap(objects[static_cast<size_t>(selected_)], objects[static_cast<size_t>(to)]);
        selected_ = to;
        changed();
    };
    connect(up, &QAction::triggered, this, [move]() { move(-1); });
    connect(down, &QAction::triggered, this, [move]() { move(1); });
    return panel;
}

QWidget *FlareDialog::build_parameter_panel()
{
    auto *tabs = new QTabWidget(this);
    tabs->setMinimumWidth(360);
    const auto page = [tabs](const QString &title) {
        auto *scroll = new QScrollArea(tabs);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *host = new QWidget(scroll);
        auto *layout = new QVBoxLayout(host);
        layout->setContentsMargins(0, 0, 0, 0);
        scroll->setWidget(host);
        tabs->addTab(scroll, title);
        return host;
    };
    object_host_ = page(fxm_tr("OBSTitles.FlareObject"));
    global_host_ = page(fxm_tr("OBSTitles.FlareGlobal"));
    return tabs;
}

QWidget *FlareDialog::build_browser_panel()
{
    auto *tabs = new QTabWidget(this);
    const auto grid = [](QWidget *parent) {
        auto *list = new QListWidget(parent);
        list->setFont(QApplication::font());
        list->setViewMode(QListView::IconMode);
        list->setIconSize(kPresetThumb);
        list->setGridSize(kPresetThumb + QSize(14, 30));
        list->setResizeMode(QListView::Adjust);
        list->setMovement(QListView::Static);
        list->setWordWrap(true);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        return list;
    };

    auto *presets_page = new QWidget(tabs);
    auto *layout = new QHBoxLayout(presets_page);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);
    folders_ = new QListWidget(presets_page);
    folders_->setFont(QApplication::font());
    folders_->setFixedWidth(136);
    folders_->addItem(fxm_tr("OBSTitles.FlareAllPresets"));
    for (const char *folder : {"Natural", "Anamorphic", "Studio", "Sci-Fi", "My presets"}) {
        folders_->addItem(QString::fromLatin1(folder));
        folders_->item(folders_->count() - 1)->setData(kPresetRole, QString::fromLatin1(folder));
    }
    folders_->setCurrentRow(0);
    presets_ = grid(presets_page);
    layout->addWidget(folders_);
    layout->addWidget(presets_, 1);
    tabs->addTab(presets_page, fxm_tr("OBSTitles.FlarePresets"));

    auto *objects = grid(tabs);
    for (int i = 0; i < kObjectTypeCount; ++i) {
        const auto type = static_cast<ObjectType>(i);
        Definition single;
        single.aberration = 0.2;
        single.objects.push_back(default_object(type));
        const QImage image = painter_->render(single,
            thumbnail_frame(kPresetThumb * 2, QPointF(0.36, 0.42)), QImage(), 1.0, 0);
        auto *item = new QListWidgetItem(thumbnail_icon(image),
                                         QString::fromLatin1(object_type_name(type)), objects);
        item->setData(kPresetRole, i);
        item->setToolTip(fxm_tr("OBSTitles.FlareAddObject"));
    }
    tabs->addTab(objects, fxm_tr("OBSTitles.FlareLensObjects"));

    connect(objects, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        add_object(static_cast<ObjectType>(item->data(kPresetRole).toInt()));
    });
    connect(folders_, &QListWidget::currentRowChanged, this,
            [this](int) { rebuild_preset_grid(); });
    connect(presets_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Definition preset;
        if (definition_from_json(item->data(kPresetRole).toString().toStdString(), &preset))
            apply_preset(preset);
    });
    return tabs;
}

void FlareDialog::rebuild_preset_grid()
{
    const QListWidgetItem *folder_item = folders_->currentItem();
    const QString folder = folder_item ? folder_item->data(kPresetRole).toString() : QString();
    std::vector<Definition> all = builtin_presets();
    for (Definition &preset : user_presets())
        all.push_back(std::move(preset));
    presets_->clear();
    for (const Definition &preset : all) {
        if (!folder.isEmpty() && preset.folder != folder)
            continue;
        const QImage image = painter_->render(preset,
            thumbnail_frame(kPresetThumb * 2, QPointF(0.36, 0.42)), QImage(), 1.0, 0);
        auto *item = new QListWidgetItem(thumbnail_icon(image), preset.name, presets_);
        item->setData(kPresetRole, QString::fromStdString(definition_to_json(preset)));
        if (preset.name == state_.definition.name)
            presets_->setCurrentItem(item);
    }
}

void FlareDialog::rebuild_stack()
{
    loading_ = true;
    stack_->clear();
    const auto &objects = state_.definition.objects;
    stack_title_->setText(fxm_tr("OBSTitles.FlareStack").arg(objects.size()));
    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        const Object &object = objects[static_cast<size_t>(i)];
        auto *item = new QListWidgetItem(stack_);
        item->setSizeHint(QSize(0, kStackThumb.height() + 10));
        auto *row = new QWidget(stack_);
        row->setStyleSheet(QStringLiteral("background: transparent;"));
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(5, 4, 6, 4);
        layout->setSpacing(8);
        auto *thumbnail = new QLabel(row);
        thumbnail->setObjectName(QStringLiteral("thumbnail"));
        thumbnail->setFixedSize(kStackThumb);
        thumbnail->setScaledContents(true);
        layout->addWidget(thumbnail);
        auto *texts = new QVBoxLayout;
        texts->setSpacing(0);
        auto *name = new QLabel(object.name, row);
        auto *type = new QLabel(QString::fromLatin1(object_type_name(object.type)), row);
        type->setStyleSheet(muted_style());
        texts->addWidget(name);
        texts->addWidget(type);
        layout->addLayout(texts, 1);

        auto *visible = new QToolButton(row);
        visible->setIcon(fxm_icon(object.visible ? "layer-visible.svg" : "layer-hidden.svg"));
        visible->setToolTip(fxm_tr("OBSTitles.FlareToggleVisible"));
        visible->setAutoRaise(true);
        visible->setStyleSheet(QStringLiteral("border: none; background: transparent;"));
        auto *solo = new QToolButton(row);
        solo->setText(QStringLiteral("S"));
        solo->setCheckable(true);
        solo->setChecked(solo_ == i);
        solo->setFixedSize(20, 20);
        solo->setToolTip(fxm_tr("OBSTitles.FlareSolo"));
        solo->setStyleSheet(fxm_themed(QStringLiteral(
            "QToolButton { background: @button; border: 1px solid @border; border-radius: 4px; }"
            "QToolButton:checked { background: @accent; border-color: @accent; color: white; }")));
        layout->addWidget(visible);
        layout->addWidget(solo);
        stack_->setItemWidget(item, row);

        connect(visible, &QToolButton::clicked, this, [this, i, visible]() {
            Object &target = state_.definition.objects[static_cast<size_t>(i)];
            target.visible = !target.visible;
            visible->setIcon(fxm_icon(target.visible ? "layer-visible.svg" : "layer-hidden.svg"));
            edited();
        });
        connect(solo, &QToolButton::clicked, this, [this, i](bool checked) {
            solo_ = checked ? i : -1;
            for (int other = 0; other < stack_->count(); ++other) {
                const auto buttons = stack_->itemWidget(stack_->item(other))->findChildren<QToolButton *>();
                for (QToolButton *button : buttons)
                    if (button->isCheckable())
                        button->setChecked(other == solo_);
            }
            preview_timer_.start();
        });
    }
    selected_ = std::clamp(selected_, 0, std::max(0, static_cast<int>(objects.size()) - 1));
    if (!objects.empty())
        stack_->setCurrentRow(selected_);
    loading_ = false;
    for (int i = 0; i < static_cast<int>(objects.size()); ++i)
        refresh_stack_thumbnail(i);
}

void FlareDialog::refresh_stack_thumbnail(int index)
{
    if (index < 0 || index >= static_cast<int>(state_.definition.objects.size()) ||
        index >= stack_->count())
        return;
    QWidget *row = stack_->itemWidget(stack_->item(index));
    auto *thumbnail = row ? row->findChild<QLabel *>(QStringLiteral("thumbnail")) : nullptr;
    if (!thumbnail)
        return;
    Definition single;
    single.aberration = 0.2;
    single.objects.push_back(state_.definition.objects[static_cast<size_t>(index)]);
    single.objects.front().visible = true;
    const QImage image = painter_->render(single,
        thumbnail_frame(kStackThumb * 2, QPointF(0.36, 0.42)), QImage(), 1.0, 0);
    thumbnail->setPixmap(QPixmap::fromImage(image));
}

namespace {

/* Swaps in an empty form, leaving the old one to be deleted safely. */
QFormLayout *reset_page(QWidget *host)
{
    const auto old = host->findChildren<QWidget *>(QStringLiteral("page"), Qt::FindDirectChildrenOnly);
    for (QWidget *widget : old) {
        widget->hide();
        widget->setObjectName(QString());
        widget->deleteLater();
    }
    auto *page = new QWidget(host);
    page->setObjectName(QStringLiteral("page"));
    auto *form = new QFormLayout(page);
    form->setContentsMargins(10, 10, 12, 10);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    host->layout()->addWidget(page);
    return form;
}

} // namespace

void FlareDialog::rebuild_object_page()
{
    QFormLayout *form = reset_page(object_host_);
    Object *object = selected_object();
    if (!object) {
        auto *empty = new QLabel(fxm_tr("OBSTitles.FlareEmptyStack"), form->parentWidget());
        empty->setStyleSheet(muted_style());
        empty->setWordWrap(true);
        form->addRow(empty);
        return;
    }
    const Object defaults = default_object(object->type);
    Row::add_color(this, form, fxm_tr("OBSTitles.ColorLabel"), object->color,
                   [this](const QColor &color) {
        if (Object *o = selected_object())
            o->color = color;
    });
    const auto row = [&](const char *key, double Object::*member, double minimum, double maximum,
                         double step, bool percent, bool degrees = false) {
        Row::add(this, form, fxm_tr(key), minimum, maximum, step, object->*member,
                 defaults.*member, percent, degrees, [this, member](double value) {
            if (Object *o = selected_object())
                o->*member = value;
        });
    };
    row("OBSTitles.FlareBrightness", &Object::brightness, 0.0, 6.0, 0.05, true);
    row("OBSTitles.Scale", &Object::scale, 0.002, 1.2, 0.01, true);
    row("OBSTitles.FlareStretch", &Object::stretch, 0.01, 3.0, 0.05, true);
    row("OBSTitles.FlareDistance", &Object::distance, -1.0, 3.0, 0.05, false);
    row("OBSTitles.FlareRotation", &Object::rotation, -180.0, 180.0, 1.0, false, true);
    row("OBSTitles.FlareSoftness", &Object::softness, 0.0, 1.0, 0.05, true);
    row("OBSTitles.FlareDispersion", &Object::dispersion, 0.0, 1.0, 0.05, true);
    row("OBSTitles.FlareComplexity", &Object::complexity, 0.0, 200.0, 1.0, false);
    row("OBSTitles.FlareRandomness", &Object::randomness, 0.0, 1.0, 0.05, true);

    /* One object of the stack can be the background glow. */
    auto *background = new FxmSwitch(fxm_tr("OBSTitles.FlareBackgroundGlowObject"), form->parentWidget());
    background->setChecked(object->background);
    background->setToolTip(fxm_tr("OBSTitles.FlareBackgroundGlowObjectTooltip"));
    form->addRow(QString(), background);
    connect(background, &QCheckBox::toggled, this, [this](bool on) {
        Object *chosen = selected_object();
        if (!chosen)
            return;
        for (Object &o : state_.definition.objects)
            o.background = false;
        chosen->background = on;
        edited();
        rebuild_stack();
    });
}

void FlareDialog::rebuild_global_page()
{
    /* A drag in the preview only moves two values: update them in place. */
    auto *x_spin = global_host_->findChild<QDoubleSpinBox *>(QStringLiteral("flareX"));
    auto *y_spin = global_host_->findChild<QDoubleSpinBox *>(QStringLiteral("flareY"));
    if (x_spin && y_spin && !loading_) {
        x_spin->setValue(state_.globals.x);
        y_spin->setValue(state_.globals.y);
        return;
    }
    QFormLayout *form = reset_page(global_host_);
    const Globals defaults;
    const auto global = [&](const char *key, double Globals::*member, double minimum,
                            double maximum, double step, bool percent, bool degrees = false) {
        Row::add(this, form, fxm_tr(key), minimum, maximum, step, state_.globals.*member,
                 defaults.*member, percent, degrees,
                 [this, member](double value) { state_.globals.*member = value; });
        return qobject_cast<QWidget *>(form->itemAt(form->rowCount() - 1, QFormLayout::FieldRole)->widget())
            ->findChild<QDoubleSpinBox *>();
    };
    const auto lens = [&](const char *key, double Definition::*member, double maximum,
                          double step, bool percent) {
        const Definition fresh;
        Row::add(this, form, fxm_tr(key), 0.0, maximum, step, state_.definition.*member,
                 fresh.*member, percent, false,
                 [this, member](double value) { state_.definition.*member = value; });
    };
    Row::add_color(this, form, fxm_tr("OBSTitles.FlareTint"), argb_color(state_.globals.tint),
                   [this](const QColor &color) { state_.globals.tint = color.rgb() | 0xFF000000u; });
    global("OBSTitles.FlareBrightness", &Globals::brightness, 0.0, 10.0, 0.05, true);
    global("OBSTitles.Scale", &Globals::scale, 0.01, 4.0, 0.05, true);
    global("OBSTitles.FlareRotation", &Globals::rotation, -180.0, 180.0, 1.0, false, true);
    global("OBSTitles.FlarePositionX", &Globals::x, -0.5, 1.5, 0.01, true)
        ->setObjectName(QStringLiteral("flareX"));
    global("OBSTitles.FlarePositionY", &Globals::y, -0.5, 1.5, 0.01, true)
        ->setObjectName(QStringLiteral("flareY"));
    lens("OBSTitles.FlareAberration", &Definition::aberration, 1.0, 0.05, true);
    lens("OBSTitles.FlareEdgeFlareUp", &Definition::edge_flare_up, 3.0, 0.05, true);
    lens("OBSTitles.FlareFlicker", &Definition::flicker, 1.0, 0.05, true);
    lens("OBSTitles.FlareFlickerSpeed", &Definition::flicker_speed, 30.0, 0.5, false);
    lens("OBSTitles.FlareShimmerSpeed", &Definition::shimmer_speed, 4.0, 0.05, false);
}

void FlareDialog::refresh_all()
{
    preset_name_->setText(fxm_tr("OBSTitles.FlarePresetName").arg(state_.definition.name));
    rebuild_stack();
    rebuild_object_page();
    loading_ = true;
    rebuild_global_page();
    loading_ = false;
    rebuild_preset_grid();
    undo_->setEnabled(history_index_ > 0);
    redo_->setEnabled(history_index_ + 1 < static_cast<int>(history_.size()));
    preview_timer_.start();
}

void FlareDialog::refresh_preview()
{
    if (!preview_)
        return;
    const QSize target = preview_->view().size() * preview_->devicePixelRatioF();
    const QSize size = context_.canvas.scaled(
        target.boundedTo(QSize(1920, 1080)).expandedTo(QSize(160, 90)), Qt::KeepAspectRatio);
    const auto point = [this](double x, double y) {
        return context_.origin + context_.axis_x * x + context_.axis_y * y;
    };
    const auto pixels = [&size](const QPointF &p) {
        return QPointF(p.x() * size.width(), p.y() * size.height());
    };
    const Globals &globals = state_.globals;
    const QPointF axis_x = pixels(context_.axis_x);
    const QPointF axis_y = pixels(context_.axis_y);

    Frame frame;
    frame.width = static_cast<uint32_t>(size.width());
    frame.height = static_cast<uint32_t>(size.height());
    frame.light = pixels(point(globals.x, globals.y));
    frame.middle = pixels(point(0.5, 0.5));
    frame.light_in_frame = QPointF(globals.x, globals.y);
    frame.frame_width = std::max(std::hypot(axis_x.x(), axis_x.y()),
                                 std::hypot(axis_y.x(), axis_y.y()) * 16.0 / 9.0);
    frame.rotation = std::atan2(axis_x.y(), axis_x.x()) + globals.rotation * kPiValue / 180.0;
    frame.brightness = globals.brightness;
    frame.scale = globals.scale;
    frame.tint = argb_color(globals.tint);
    frame.time = context_.time + animation_time_;

    Definition shown = state_.definition;
    if (solo_ >= 0 && solo_ < static_cast<int>(shown.objects.size())) {
        for (int i = 0; i < static_cast<int>(shown.objects.size()); ++i)
            shown.objects[static_cast<size_t>(i)].visible = i == solo_;
    }
    apply_lens(shown, context_.lens);
    preview_->image = painter_->render(shown, frame,
        show_background_ ? context_.background : QImage(), context_.opacity, context_.blend_mode);
    if (show_background_ && !context_.foreground.isNull() && !preview_->image.isNull()) {
        QPainter over(&preview_->image);
        over.setRenderHint(QPainter::SmoothPixmapTransform);
        over.drawImage(preview_->image.rect(), context_.foreground);
    }
    preview_->light = point(globals.x, globals.y);
    preview_->middle = point(0.5, 0.5);
    preview_->update();
}

void FlareDialog::edited()
{
    if (loading_)
        return;
    history_timer_.start();
    preview_timer_.start();
    thumbnail_timer_.start();
}

void FlareDialog::commit_history()
{
    history_timer_.stop();
    const State &last = history_[static_cast<size_t>(history_index_)];
    if (definition_to_json(last.definition) == definition_to_json(state_.definition) &&
        same_globals(last.globals, state_.globals))
        return;
    history_.resize(static_cast<size_t>(history_index_) + 1);
    history_.push_back(state_);
    if (history_.size() > 100)
        history_.erase(history_.begin());
    history_index_ = static_cast<int>(history_.size()) - 1;
    undo_->setEnabled(true);
    redo_->setEnabled(false);
}

void FlareDialog::restore(int history_index)
{
    if (history_index < 0 || history_index >= static_cast<int>(history_.size()))
        return;
    history_index_ = history_index;
    state_ = history_[static_cast<size_t>(history_index)];
    solo_ = -1;
    refresh_all();
}

Object *FlareDialog::selected_object()
{
    auto &objects = state_.definition.objects;
    return selected_ >= 0 && selected_ < static_cast<int>(objects.size())
        ? &objects[static_cast<size_t>(selected_)] : nullptr;
}

void FlareDialog::select_object(int index)
{
    selected_ = index;
    rebuild_object_page();
}

void FlareDialog::add_object(ObjectType type)
{
    auto &objects = state_.definition.objects;
    if (objects.size() >= kMaxObjects)
        return;
    objects.push_back(default_object(type));
    selected_ = static_cast<int>(objects.size()) - 1;
    solo_ = -1;
    edited();
    rebuild_stack();
    rebuild_object_page();
}

void FlareDialog::apply_preset(const Definition &preset)
{
    state_.definition = preset;
    selected_ = 0;
    solo_ = -1;
    edited();
    preset_name_->setText(fxm_tr("OBSTitles.FlarePresetName").arg(preset.name));
    rebuild_stack();
    rebuild_object_page();
    loading_ = true;
    rebuild_global_page();
    loading_ = false;
}

void FlareDialog::save_preset()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, fxm_tr("OBSTitles.FlareSavePreset"),
        fxm_tr("OBSTitles.FlareName"), QLineEdit::Normal, state_.definition.name, &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QString file_name = name.left(64);
    for (QChar &c : file_name)
        if (!c.isLetterOrNumber() && c != QLatin1Char(' ') && c != QLatin1Char('-'))
            c = QLatin1Char('_');
    const QString path = preset_folder_path() + QLatin1Char('/') + file_name +
                         QStringLiteral(".fluxflare");
    if (QFile::exists(path) &&
        QMessageBox::question(this, fxm_tr("OBSTitles.FlareSavePreset"),
                              fxm_tr("OBSTitles.FlareOverwrite").arg(name)) != QMessageBox::Yes)
        return;
    state_.definition.name = name.left(64);
    state_.definition.folder = QStringLiteral("My presets");
    if (!QDir().mkpath(preset_folder_path()) || !write_definition_file(path, state_.definition)) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.FlareSavePreset"),
                             fxm_tr("OBSTitles.FlareWriteFailed"));
        return;
    }
    preset_name_->setText(fxm_tr("OBSTitles.FlarePresetName").arg(state_.definition.name));
    rebuild_preset_grid();
}

void FlareDialog::import_preset()
{
    const QString path = QFileDialog::getOpenFileName(this, fxm_tr("OBSTitles.FlareImport"),
        QString(), QStringLiteral("Flux Flare (*.fluxflare)"));
    if (path.isEmpty())
        return;
    Definition preset;
    if (!read_definition_file(path, &preset)) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.FlareImport"),
                             fxm_tr("OBSTitles.FlareReadFailed"));
        return;
    }
    apply_preset(preset);
}

void FlareDialog::export_preset()
{
    const QString path = QFileDialog::getSaveFileName(this, fxm_tr("OBSTitles.FlareExport"),
        state_.definition.name + QStringLiteral(".fluxflare"),
        QStringLiteral("Flux Flare (*.fluxflare)"));
    if (!path.isEmpty() && !write_definition_file(path, state_.definition))
        QMessageBox::warning(this, fxm_tr("OBSTitles.FlareExport"),
                             fxm_tr("OBSTitles.FlareWriteFailed"));
}

void FlareDialog::paste_preset()
{
    Definition preset;
    if (definition_from_json(QApplication::clipboard()->text().toStdString(), &preset))
        apply_preset(preset);
}

} // namespace fxm::flare
