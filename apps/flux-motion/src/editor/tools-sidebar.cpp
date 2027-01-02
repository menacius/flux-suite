#include "tools-sidebar.h"

#include "fxm-paint-swatch.h"

#include "editor-tool-icons.h"
#include "hold-menu-tool-button.h"
#include "title-assets.h"
#include "title-localization.h"

#include <QAction>
#include <QFrame>
#include <QInputDialog>
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QPen>

#include <algorithm>
#include "fxm-theme-style.h"

using fxm::editor::tool_icons::cursor_tool_icon;
using fxm::editor::tool_icons::direct_selection_tool_icon;
using fxm::editor::tool_icons::free_transform_tool_icon;
using fxm::editor::tool_icons::gradient_tool_icon;
using fxm::editor::tool_icons::pen_tool_icon;
using fxm::editor::tool_icons::shape_display_name;
using fxm::editor::tool_icons::shape_tool_icon;
using fxm::editor::tool_icons::text_tool_display_name;
using fxm::editor::tool_icons::text_tool_icon;


ForegroundBackgroundSwatch::ForegroundBackgroundSwatch(QWidget *parent) : QWidget(parent)
{
    setFixedSize(40, 66);
    setCursor(Qt::PointingHandCursor);
    setToolTip(fxm_tr("OBSTitles.ForegroundBackgroundTooltip"));

    auto *swap = new QToolButton(this);
    swap->setIcon(fxm_icon("swap.svg"));
    swap->setIconSize(QSize(18, 18));
    swap->setToolTip(fxm_tr("OBSTitles.SwapForegroundBackground"));
    swap->setAccessibleName(swap->toolTip());
    swap->setCursor(Qt::PointingHandCursor);
    swap->setProperty("fxmSwatchSwap", true);
    swap->setGeometry(0, 43, 40, 22);
    connect(swap, &QToolButton::clicked, this,
            &ForegroundBackgroundSwatch::swap_requested);
    foreground_fill_.type = 0;
    foreground_fill_.color = foreground_color_;
    background_fill_.type = 0;
    background_fill_.color = background_color_;
}

void ForegroundBackgroundSwatch::set_foreground_color(const QColor &color)
{
    if (!color.isValid()) return;
    if (!foreground_mixed_ && foreground_fill_.type == 0 &&
        foreground_color_ == color && foreground_fill_.color == color)
        return;
    foreground_mixed_ = false;
    foreground_color_ = color;
    foreground_fill_.type = 0;
    foreground_fill_.color = color;
    update();
}

void ForegroundBackgroundSwatch::set_background_color(const QColor &color)
{
    if (!color.isValid()) return;
    if (!background_mixed_ && background_fill_.type == 0 &&
        background_color_ == color && background_fill_.color == color)
        return;
    background_mixed_ = false;
    background_color_ = color;
    background_fill_.type = 0;
    background_fill_.color = color;
    update();
}

void ForegroundBackgroundSwatch::set_foreground_gradient(const QBrush &gradient)
{
    if (!gradient.gradient() || gradient.gradient()->stops().isEmpty()) return;
    if (!foreground_mixed_ && foreground_fill_.type == 1 && foreground_fill_.gradient == gradient)
        return;
    foreground_mixed_ = false;
    foreground_color_ = gradient.gradient()->stops().first().second;
    foreground_fill_.type = 1;
    foreground_fill_.gradient = gradient;
    update();
}

void ForegroundBackgroundSwatch::set_background_gradient(const QBrush &gradient)
{
    if (!gradient.gradient() || gradient.gradient()->stops().isEmpty()) return;
    if (!background_mixed_ && background_fill_.type == 1 && background_fill_.gradient == gradient)
        return;
    background_mixed_ = false;
    background_color_ = gradient.gradient()->stops().first().second;
    background_fill_.type = 1;
    background_fill_.gradient = gradient;
    update();
}

void ForegroundBackgroundSwatch::set_foreground_mixed(bool mixed)
{
    if (foreground_mixed_ == mixed) return;
    foreground_mixed_ = mixed;
    update();
}

void ForegroundBackgroundSwatch::set_background_mixed(bool mixed)
{
    if (background_mixed_ == mixed) return;
    background_mixed_ = mixed;
    update();
}

QRect ForegroundBackgroundSwatch::foreground_rect() const
{
    return QRect(1, 1, 26, 26);
}

QRect ForegroundBackgroundSwatch::background_rect() const
{
    return QRect(13, 13, 26, 26);
}

void ForegroundBackgroundSwatch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    auto draw_swatch = [&](const QRect &r, const SwatchFill &fill, bool mixed) {
        const QRectF outer = QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5);
        const QRectF inner = outer.adjusted(2.0, 2.0, -2.0, -2.0);
        /* A ring in the panel color separates the two overlapping chips. */
        p.setPen(QPen(QColor(235, 235, 240, 215), 1.0));
        p.setBrush(qApp->palette().color(QPalette::Window));
        p.drawRoundedRect(outer, 6.0, 6.0);

        QPainterPath clip;
        clip.addRoundedRect(inner, 4.0, 4.0);
        p.save();
        p.setClipPath(clip);
        fxm::ui::paint_swatch_chip(p, inner, 4.0,
                                   fill.type == 1 ? fill.gradient : QBrush(fill.color));
        if (mixed) {
            p.fillRect(inner, QColor(24, 24, 24, 215));
            QFont mixed_font = p.font();
            mixed_font.setPixelSize(13);
            mixed_font.setBold(true);
            p.setFont(mixed_font);
            p.setPen(fxm_theme_color("@mixed"));
            p.drawText(inner, Qt::AlignCenter, fxm_tr("OBSTitles.M"));
        }
        p.restore();
    };

    draw_swatch(background_rect(), background_fill_, background_mixed_);
    draw_swatch(foreground_rect(), foreground_fill_, foreground_mixed_);
}

void ForegroundBackgroundSwatch::mousePressEvent(QMouseEvent *event)
{
    const QPoint pos = event->pos();
    if (foreground_rect().contains(pos))
        emit foreground_requested();
    else if (background_rect().contains(pos))
        emit background_requested();
    QWidget::mousePressEvent(event);
}

ToolsSidebar::ToolsSidebar(QWidget *parent) : QWidget(parent)
{
    constexpr int kSidebarIconSize = 20;
    constexpr int kSidebarButtonSize = 30;
    /* Chrome comes from the Editor theme, which keys off this name. */
    setObjectName(QStringLiteral("FluxMotionToolsSidebarPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(kSidebarButtonSize + 17);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 6);
    layout->setSpacing(4);
    auto *tools_section = new QWidget(this);
    auto *tools_layout = new QVBoxLayout(tools_section);
    tools_layout->setContentsMargins(0, 0, 0, 0);
    tools_layout->setSpacing(1);
    auto *swatch_section = new QWidget(this);
    auto *swatch_layout = new QVBoxLayout(swatch_section);
    swatch_layout->setContentsMargins(0, 0, 0, 0);
    swatch_layout->setSpacing(0);
    /* Only the tools scroll on a short window; the swatches stay in reach. */
    auto *tools_scroll = new QScrollArea(this);
    tools_scroll->setFrameShape(QFrame::NoFrame);
    tools_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tools_scroll->setWidgetResizable(true);
    tools_scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    tools_scroll->setMinimumHeight(kSidebarButtonSize * 3);
    tools_scroll->setWidget(tools_section);
    layout->addWidget(tools_scroll, 1000);
    layout->addSpacing(6);
    layout->addWidget(swatch_section, 0, Qt::AlignHCenter);
    layout->addStretch(1);

    tool_group_ = new QActionGroup(this);
    tool_group_->setExclusive(true);

    auto make_tool_button = [this, tools_layout](const QString &text, const QIcon &icon, const QString &tip) {
        auto *button = new HoldMenuToolButton(this);
        button->setText(text);
        button->setAccessibleName(text);
        button->setToolTip(tip);
        button->setIcon(icon);
        button->setIconSize(QSize(kSidebarIconSize, kSidebarIconSize));
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setCheckable(true);
        button->setAutoRaise(false);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setFixedSize(kSidebarButtonSize, kSidebarButtonSize);
        tools_layout->addWidget(button, 0, Qt::AlignHCenter);
        return button;
    };

    const auto add_tool_separator = [tools_section, tools_layout]() {
        auto *line = new QFrame(tools_section);
        line->setObjectName(QStringLiteral("FluxMotionToolSeparator"));
        line->setFixedSize(kSidebarButtonSize - 10, 1);
        tools_layout->addSpacing(3);
        tools_layout->addWidget(line, 0, Qt::AlignHCenter);
        tools_layout->addSpacing(3);
    };

    selection_button_ = make_tool_button(fxm_tr("OBSTitles.SelectionTool"), cursor_tool_icon(),
                                         fxm_tr("OBSTitles.SelectionToolTooltip") + QStringLiteral(" (V)"));
    direct_selection_button_ = make_tool_button(fxm_tr("OBSTitles.DirectSelectionTool"), direct_selection_tool_icon(),
                                                fxm_tr("OBSTitles.DirectSelectionToolTooltip") + QStringLiteral(" (A)"));
    free_transform_button_ = make_tool_button(fxm_tr("OBSTitles.FreeTransformTool"), free_transform_tool_icon(),
                                              fxm_tr("OBSTitles.FreeTransformToolTooltip") + QStringLiteral(" (E)"));
    add_tool_separator();
    shape_button_ = make_tool_button(fxm_tr("OBSTitles.ShapeTool"), shape_tool_icon(selected_shape_),
                                     fxm_tr("OBSTitles.ShapeToolTooltip") + QStringLiteral(" (M)"));
    pen_button_ = make_tool_button(fxm_tr("OBSTitles.PenTool"), pen_tool_icon(),
                                   fxm_tr("OBSTitles.PenToolTooltip") + QStringLiteral(" (P)"));
    text_button_ = make_tool_button(fxm_tr("OBSTitles.TextTool"), text_tool_icon(selected_text_layer_type_),
                                    fxm_tr("OBSTitles.TextToolTooltip") + QStringLiteral(" (T)"));
    image_button_ = make_tool_button(fxm_tr("OBSTitles.ImageTool"), fxm_icon("image.svg"),
                                     fxm_tr("OBSTitles.ImageToolTooltip"));
    chart_button_ = make_tool_button(fxm_tr("OBSTitles.Chart"), fxm_icon("chart-type-bar.svg"),
                                     QString());
    table_button_ = make_tool_button(QStringLiteral("Table"), fxm_icon("table.svg"), QString());
    object3d_button_ = make_tool_button(fxm_tr("OBSTitles.Object3D"),
                                        fxm_icon("object3d-cube.svg"), QString());
    /* Insert buttons act at once; they are not canvas tools, so they never
     * stay checked. */
    add_tool_separator();
    const auto make_insert_button = [&make_tool_button](const char *icon_name,
                                                        const QString &name,
                                                        const QString &tip) {
        HoldMenuToolButton *button = make_tool_button(name, fxm_icon(icon_name), tip);
        button->setCheckable(false);
        return button;
    };
    auto *video_button = make_insert_button("layer-type-video.svg", fxm_tr("OBSTitles.Video"),
        fxm_tr("OBSTitles.AddAVideoLayerFromAFile"));
    connect(video_button, &QToolButton::clicked, this,
            [this]() { emit add_layer_requested(LayerType::Video); });
    auto *audio_button = make_insert_button("layer-type-audio.svg", fxm_tr("OBSTitles.Audio"),
        fxm_tr("OBSTitles.AddAnAudioLayerFromAFile"));
    connect(audio_button, &QToolButton::clicked, this,
            [this]() { emit add_layer_requested(LayerType::Audio); });
    canvas_layer_button_ = make_insert_button("layer-type-color-solid.svg",
                                              fxm_tr("OBSTitles.ColorSolid"), QString());
    canvas_layer_menu_ = new QMenu(canvas_layer_button_);
    canvas_layer_button_->setMenu(canvas_layer_menu_);
    connect(canvas_layer_button_, &QToolButton::clicked, this,
            [this]() { emit add_layer_requested(selected_canvas_layer_type_); });
    for (const LayerType type : {LayerType::ColorSolid, LayerType::Adjustment, LayerType::Empty}) {
        const char *icon = type == LayerType::ColorSolid ? "layer-type-color-solid.svg" :
                           type == LayerType::Adjustment ? "layer-type-adjustment.svg"
                                                         : "layer-type-empty.svg";
        const QString name = fxm_tr(type == LayerType::ColorSolid ? "OBSTitles.ColorSolid" :
                                    type == LayerType::Adjustment ? "OBSTitles.AdjustmentLayer"
                                                                  : "OBSTitles.Empty");
        connect(canvas_layer_menu_->addAction(fxm_icon(icon), name), &QAction::triggered,
                this, [this, type]() {
                    set_selected_canvas_layer_type(type);
                    emit add_layer_requested(type);
                });
    }
    set_selected_canvas_layer_type(selected_canvas_layer_type_);
    auto *light_button = make_insert_button("layer-type-light.svg", fxm_tr("OBSTitles.InsertLight"),
                                            fxm_tr("OBSTitles.InsertLightTooltip"));
    light_menu_ = new QMenu(light_button);
    light_button->setMenu(light_menu_);
    connect(light_button, &QToolButton::clicked, this,
            [this]() { emit insert_light_requested(); });
    auto *camera_button = make_insert_button("layer-type-camera.svg", fxm_tr("OBSTitles.InsertCamera"),
                                             fxm_tr("OBSTitles.InsertCameraTooltip"));
    connect(camera_button, &QToolButton::clicked, this,
            [this]() { emit insert_camera_requested(); });

    add_tool_separator();
    color_picker_button_ = make_tool_button(fxm_tr("OBSTitles.ColorPickerTool"), fxm_icon("eyedropper.svg"),
                                            fxm_tr("OBSTitles.ColorPickerToolTooltip") + QStringLiteral(" (I)"));
    gradient_button_ = make_tool_button(fxm_tr("OBSTitles.GradientTool"), gradient_tool_icon(),
                                        fxm_tr("OBSTitles.GradientToolTooltip") + QStringLiteral(" (G)"));

    auto *selection_action = new QAction(cursor_tool_icon(), fxm_tr("OBSTitles.SelectionTool"), this);
    selection_action->setCheckable(true);
    selection_action->setChecked(true);
    auto *direct_selection_action = new QAction(direct_selection_tool_icon(), fxm_tr("OBSTitles.DirectSelectionTool"), this);
    direct_selection_action->setCheckable(true);
    auto *free_transform_action = new QAction(free_transform_tool_icon(), fxm_tr("OBSTitles.FreeTransformTool"), this);
    free_transform_action->setCheckable(true);
    auto *shape_action = new QAction(shape_tool_icon(selected_shape_), fxm_tr("OBSTitles.ShapeTool"), this);
    shape_action->setCheckable(true);
    auto *pen_action = new QAction(pen_tool_icon(), fxm_tr("OBSTitles.PenTool"), this);
    pen_action->setCheckable(true);
    auto *text_action = new QAction(text_tool_icon(selected_text_layer_type_), fxm_tr("OBSTitles.TextTool"), this);
    text_action->setCheckable(true);
    auto *image_action = new QAction(fxm_icon("image.svg"), fxm_tr("OBSTitles.ImageTool"), this);
    image_action->setCheckable(true);
    auto *color_picker_action = new QAction(fxm_icon("eyedropper.svg"), fxm_tr("OBSTitles.ColorPickerTool"), this);
    color_picker_action->setCheckable(true);
    auto *gradient_action = new QAction(gradient_tool_icon(), fxm_tr("OBSTitles.GradientTool"), this);
    gradient_action->setCheckable(true);
    auto *chart_action = new QAction(fxm_icon("chart-type-bar.svg"), fxm_tr("OBSTitles.Chart"), this);
    chart_action->setCheckable(true);
    auto *table_action = new QAction(fxm_icon("table.svg"), fxm_tr("OBSTitles.ChartTable"), this);
    table_action->setCheckable(true);
    auto *object3d_action = new QAction(fxm_icon("object3d-cube.svg"),
                                        fxm_tr("OBSTitles.Object3D"), this);
    object3d_action->setCheckable(true);
    tool_group_->addAction(selection_action);
    tool_group_->addAction(direct_selection_action);
    tool_group_->addAction(free_transform_action);
    tool_group_->addAction(shape_action);
    tool_group_->addAction(pen_action);
    tool_group_->addAction(text_action);
    tool_group_->addAction(image_action);
    tool_group_->addAction(color_picker_action);
    tool_group_->addAction(gradient_action);
    tool_group_->addAction(chart_action);
    tool_group_->addAction(table_action);
    tool_group_->addAction(object3d_action);
    selection_button_->setDefaultAction(selection_action);
    direct_selection_button_->setDefaultAction(direct_selection_action);
    free_transform_button_->setDefaultAction(free_transform_action);
    shape_button_->setDefaultAction(shape_action);
    pen_button_->setDefaultAction(pen_action);
    text_button_->setDefaultAction(text_action);
    image_button_->setDefaultAction(image_action);
    color_picker_button_->setDefaultAction(color_picker_action);
    gradient_button_->setDefaultAction(gradient_action);
    chart_button_->setDefaultAction(chart_action);
    table_button_->setDefaultAction(table_action);
    object3d_button_->setDefaultAction(object3d_action);
    object3d_menu_ = new QMenu(object3d_button_);
    object3d_button_->setMenu(object3d_menu_);
    rebuild_object3d_menu();
    set_selected_object3d_primitive(selected_object3d_primitive_);
    object3d_action->setChecked(false);
    connect(object3d_action, &QAction::triggered, this, [this]() {
        if (selected_object3d_primitive_ == Object3DPrimitive::Custom)
            emit object3d_model_requested();
        else
            emit object3d_tool_requested(selected_object3d_primitive_);
    });
    chart_menu_ = new QMenu(chart_button_);
    chart_button_->setMenu(chart_menu_);
    rebuild_chart_menu();
    table_menu_ = new QMenu(table_button_);
    table_button_->setMenu(table_menu_);
    rebuild_table_menu();
    set_selected_chart_type(selected_chart_type_);
    set_selected_table_size(table_rows_, table_columns_);
    chart_action->setChecked(false);
    table_action->setChecked(false);
    selection_action->setChecked(true);
    connect(chart_action, &QAction::triggered, this, [this]() { emit chart_tool_requested(); });
    connect(table_action, &QAction::triggered, this, [this]() { emit table_tool_requested(); });

    free_transform_menu_ = new QMenu(free_transform_button_);
    free_transform_button_->setMenu(free_transform_menu_);
    const QStringList transform_modes = {
        fxm_tr("OBSTitles.FreeTransformMode"),
        fxm_tr("OBSTitles.PerspectiveDistortMode"),
        fxm_tr("OBSTitles.FreeDistortMode")
    };
    for (int mode = 0; mode < transform_modes.size(); ++mode) {
        QAction *mode_action = free_transform_menu_->addAction(transform_modes[mode]);
        connect(mode_action, &QAction::triggered, this, [this, mode]() {
            free_transform_mode_ = mode;
            if (free_transform_button_ && free_transform_button_->defaultAction())
                free_transform_button_->defaultAction()->setChecked(true);
            emit free_transform_tool_requested(mode);
        });
    }
    shape_menu_ = new QMenu(shape_button_);
    shape_button_->setMenu(shape_menu_);
    rebuild_shape_menu();
    text_menu_ = new QMenu(text_button_);
    text_button_->setMenu(text_menu_);
    rebuild_text_menu();

    connect(selection_action, &QAction::triggered, this, [this]() {
        emit selection_tool_requested();
    });
    connect(direct_selection_action, &QAction::triggered, this, [this]() {
        emit direct_selection_tool_requested();
    });
    connect(free_transform_action, &QAction::triggered, this, [this]() {
        emit free_transform_tool_requested(free_transform_mode_);
    });
    connect(shape_action, &QAction::triggered, this, [this]() {
        emit shape_tool_requested(selected_shape_);
    });
    connect(pen_action, &QAction::triggered, this, [this]() {
        emit pen_tool_requested();
    });
    connect(text_action, &QAction::triggered, this, [this]() {
        emit text_tool_requested(selected_text_layer_type_);
    });
    connect(image_action, &QAction::triggered, this, [this]() {
        emit image_tool_requested();
    });
    connect(color_picker_action, &QAction::triggered, this, [this]() {
        emit color_picker_tool_requested();
    });
    connect(gradient_action, &QAction::triggered, this, [this]() {
        emit gradient_tool_requested();
    });

    /* No taller than the tools themselves, so the swatches follow them. */
    tools_scroll->setMaximumHeight(tools_layout->sizeHint().height());

    foreground_background_swatch_ = new ForegroundBackgroundSwatch(this);
    swatch_layout->addWidget(foreground_background_swatch_, 0, Qt::AlignHCenter);
    connect(foreground_background_swatch_, &ForegroundBackgroundSwatch::foreground_requested,
            this, &ToolsSidebar::foreground_color_requested);
    connect(foreground_background_swatch_, &ForegroundBackgroundSwatch::background_requested,
            this, &ToolsSidebar::background_color_requested);
    connect(foreground_background_swatch_, &ForegroundBackgroundSwatch::swap_requested,
            this, &ToolsSidebar::foreground_background_swap_requested);
}

void ToolsSidebar::set_selected_shape(ShapeType shape_type)
{
    /* The old line-shaped primitive is intentionally not a selectable shape.
     * Keep a defensive normalization for stale shortcuts/settings until the
     * dedicated line tool is introduced. */
    if (shape_type == ShapeType::Line || shape_type == ShapeType::Path)
        shape_type = ShapeType::Rectangle;
    selected_shape_ = shape_type;
    const QIcon icon = shape_tool_icon(shape_type);
    if (shape_button_) {
        shape_button_->setIcon(icon);
        if (auto *action = shape_button_->defaultAction()) {
            action->setIcon(icon);
            action->setText(shape_display_name(shape_type));
            action->setChecked(true);
        }
        shape_button_->setToolTip(fxm_tr("OBSTitles.ShapeToolSelectedTooltip").arg(shape_display_name(shape_type)) +
                                  (shape_type == ShapeType::Ellipse ? QStringLiteral(" (L)") : QStringLiteral(" (M)")));
        shape_button_->setChecked(true);
    }
}

void ToolsSidebar::rebuild_shape_menu()
{
    if (!shape_menu_) return;
    shape_menu_->clear();
    const std::vector<ShapeType> shapes = {
        ShapeType::Rectangle,
        ShapeType::RoundedRectangle,
        ShapeType::Ellipse,
        ShapeType::Triangle,
        ShapeType::Star,
        ShapeType::Polygon,
        ShapeType::Diamond,
    };
    for (ShapeType shape : shapes) {
        QAction *action = shape_menu_->addAction(shape_tool_icon(shape), shape_display_name(shape));
        connect(action, &QAction::triggered, this, [this, shape]() {
            set_selected_shape(shape);
            emit shape_tool_requested(shape);
        });
    }
}


void ToolsSidebar::set_selected_text_layer_type(LayerType type)
{
    if (type != LayerType::Text && type != LayerType::Clock && type != LayerType::Ticker)
        type = LayerType::Text;
    selected_text_layer_type_ = type;
    const QIcon icon = text_tool_icon(type);
    const QString name = text_tool_display_name(type);
    if (text_button_) {
        text_button_->setIcon(icon);
        if (auto *action = text_button_->defaultAction()) {
            action->setIcon(icon);
            action->setText(name);
            action->setChecked(true);
        }
        text_button_->setToolTip(fxm_tr("OBSTitles.TextToolSelectedTooltip").arg(name) + QStringLiteral(" (T)"));
        text_button_->setChecked(true);
    }
}

void ToolsSidebar::rebuild_text_menu()
{
    if (!text_menu_) return;
    text_menu_->clear();
    const std::vector<LayerType> types = {LayerType::Text, LayerType::Clock, LayerType::Ticker};
    for (LayerType type : types) {
        QAction *action = text_menu_->addAction(text_tool_icon(type), text_tool_display_name(type));
        connect(action, &QAction::triggered, this, [this, type]() {
            set_selected_text_layer_type(type);
            emit text_tool_requested(type);
        });
    }
}



void ToolsSidebar::set_selected_chart_type(ChartType type)
{
    selected_chart_type_ = type;
    if (!chart_button_ || !chart_button_->defaultAction())
        return;
    const QIcon icon = fxm_icon(
        type == ChartType::HorizontalBar ? "chart-type-hbar.svg" :
        type == ChartType::Line ? "chart-type-line.svg" :
        type == ChartType::Area ? "chart-type-area.svg" :
        type == ChartType::Pie ? "chart-type-pie.svg" :
        type == ChartType::Donut ? "chart-type-donut.svg" :
        type == ChartType::Scatter ? "chart-type-scatter.svg" : "chart-type-bar.svg");
    chart_button_->defaultAction()->setIcon(icon);
    chart_button_->setIcon(icon);
    chart_button_->setToolTip(QStringLiteral(
        "Chart: drag on the canvas to draw it, or click for the default size. "
        "Hold for other chart types."));
}

static const char *object3d_icon_name(Object3DPrimitive primitive)
{
    switch (primitive) {
    case Object3DPrimitive::Cube: return "object3d-cube.svg";
    case Object3DPrimitive::Sphere: return "object3d-sphere.svg";
    case Object3DPrimitive::Cylinder: return "object3d-cylinder.svg";
    case Object3DPrimitive::Cone: return "object3d-cone.svg";
    case Object3DPrimitive::Torus: return "object3d-torus.svg";
    case Object3DPrimitive::Pyramid: return "object3d-pyramid.svg";
    case Object3DPrimitive::Plane: return "object3d-plane.svg";
    case Object3DPrimitive::CurvedScreen: return "object3d-curved-screen.svg";
    case Object3DPrimitive::Custom: return "object3d-model.svg";
    }
    return "object3d-cube.svg";
}

static QString object3d_display_name(Object3DPrimitive primitive)
{
    switch (primitive) {
    case Object3DPrimitive::Cube: return fxm_tr("OBSTitles.Object3DCube");
    case Object3DPrimitive::Sphere: return fxm_tr("OBSTitles.Object3DSphere");
    case Object3DPrimitive::Cylinder: return fxm_tr("OBSTitles.Object3DCylinder");
    case Object3DPrimitive::Cone: return fxm_tr("OBSTitles.Object3DCone");
    case Object3DPrimitive::Torus: return fxm_tr("OBSTitles.Object3DTorus");
    case Object3DPrimitive::Pyramid: return fxm_tr("OBSTitles.Object3DPyramid");
    case Object3DPrimitive::Plane: return fxm_tr("OBSTitles.Object3DPlane");
    case Object3DPrimitive::CurvedScreen: return fxm_tr("OBSTitles.Object3DCurvedScreen");
    case Object3DPrimitive::Custom: return fxm_tr("OBSTitles.Object3DCustomModel");
    }
    return fxm_tr("OBSTitles.Object3D");
}

void ToolsSidebar::set_selected_object3d_primitive(Object3DPrimitive primitive)
{
    selected_object3d_primitive_ = primitive;
    if (!object3d_button_ || !object3d_button_->defaultAction())
        return;
    const QIcon icon = fxm_icon(object3d_icon_name(primitive));
    object3d_button_->defaultAction()->setIcon(icon);
    object3d_button_->setIcon(icon);
    object3d_button_->setToolTip(fxm_tr("OBSTitles.Object3DToolTooltip")
                                     .arg(object3d_display_name(primitive)));
}

void ToolsSidebar::rebuild_object3d_menu()
{
    object3d_menu_->clear();
    for (const Object3DPrimitive primitive :
         {Object3DPrimitive::Cube, Object3DPrimitive::Sphere,
          Object3DPrimitive::Cylinder, Object3DPrimitive::Cone,
          Object3DPrimitive::Torus, Object3DPrimitive::Pyramid,
          Object3DPrimitive::Plane, Object3DPrimitive::CurvedScreen}) {
        connect(object3d_menu_->addAction(fxm_icon(object3d_icon_name(primitive)),
                                          object3d_display_name(primitive)),
                &QAction::triggered, this, [this, primitive]() {
                    set_selected_object3d_primitive(primitive);
                    activate_object3d_tool();
                });
    }
    object3d_menu_->addSeparator();
    connect(object3d_menu_->addAction(fxm_icon("object3d-model.svg"),
                                      fxm_tr("OBSTitles.Object3DCustomModelMenu")),
            &QAction::triggered, this, [this]() {
                set_selected_object3d_primitive(Object3DPrimitive::Custom);
                activate_object3d_tool();
            });
}

void ToolsSidebar::activate_object3d_tool()
{
    if (object3d_button_ && object3d_button_->defaultAction())
        object3d_button_->defaultAction()->trigger();
}

void ToolsSidebar::rebuild_chart_menu()
{
    const struct { ChartType type; const char *icon; QString name; } entries[] = {
        {ChartType::Bar, "chart-type-bar.svg", fxm_tr("OBSTitles.ChartBar")},
        {ChartType::HorizontalBar, "chart-type-hbar.svg", fxm_tr("OBSTitles.HorizontalBar")},
        {ChartType::Line, "chart-type-line.svg", fxm_tr("OBSTitles.Line")},
        {ChartType::Area, "chart-type-area.svg", fxm_tr("OBSTitles.ChartArea")},
        {ChartType::Pie, "chart-type-pie.svg", fxm_tr("OBSTitles.ChartPie")},
        {ChartType::Donut, "chart-type-donut.svg", fxm_tr("OBSTitles.ChartDonut")},
        {ChartType::Scatter, "chart-type-scatter.svg", fxm_tr("OBSTitles.ChartScatter")},
    };
    chart_menu_->clear();
    for (const auto &entry : entries) {
        const ChartType type = entry.type;
        connect(chart_menu_->addAction(fxm_icon(entry.icon), entry.name),
                &QAction::triggered, this, [this, type]() {
                    set_selected_chart_type(type);
                    activate_chart_tool();
                });
    }
}

void ToolsSidebar::set_selected_table_size(int rows, int columns)
{
    table_rows_ = std::clamp(rows, 1, 64);
    table_columns_ = std::clamp(columns, 1, 16);
    if (table_button_)
        table_button_->setToolTip(QStringLiteral(
            "Table %1 × %2: drag on the canvas to draw it, or click for the "
            "automatic size. Hold for other sizes.").arg(table_rows_).arg(table_columns_));
}

void ToolsSidebar::rebuild_table_menu()
{
    table_menu_->clear();
    const std::pair<int, int> presets[] = {{2, 2}, {3, 3}, {4, 3}, {6, 2}, {8, 4}};
    for (const auto &preset : presets) {
        const int rows = preset.first;
        const int columns = preset.second;
        connect(table_menu_->addAction(
                    QStringLiteral("%1 rows × %2 columns").arg(rows).arg(columns)),
                &QAction::triggered, this, [this, rows, columns]() {
                    set_selected_table_size(rows, columns);
                    activate_table_tool();
                });
    }
    table_menu_->addSeparator();
    connect(table_menu_->addAction(fxm_tr("OBSTitles.Custom2")), &QAction::triggered,
            this, [this]() {
                bool ok = false;
                const int rows = QInputDialog::getInt(this, fxm_tr("OBSTitles.ChartTable"),
                    QStringLiteral("Rows"), table_rows_, 1, 64, 1, &ok);
                if (!ok) return;
                const int columns = QInputDialog::getInt(this, fxm_tr("OBSTitles.ChartTable"),
                    QStringLiteral("Columns"), table_columns_, 1, 16, 1, &ok);
                if (!ok) return;
                set_selected_table_size(rows, columns);
                activate_table_tool();
            });
}

void ToolsSidebar::set_selected_canvas_layer_type(LayerType type)
{
    selected_canvas_layer_type_ = type;
    if (!canvas_layer_button_)
        return;
    const bool adjustment = type == LayerType::Adjustment;
    const bool empty = type == LayerType::Empty;
    canvas_layer_button_->setIcon(fxm_icon(adjustment ? "layer-type-adjustment.svg" :
        empty ? "layer-type-empty.svg" : "layer-type-color-solid.svg"));
    canvas_layer_button_->setToolTip(fxm_tr("OBSTitles.AddHoldForColorSolidAdjustmentOrTooltip")
        .arg(fxm_tr(adjustment ? "OBSTitles.AdjustmentLayer" :
                    empty ? "OBSTitles.Empty" : "OBSTitles.ColorSolid")));
}

void ToolsSidebar::activate_chart_tool()
{
    if (chart_button_ && chart_button_->defaultAction())
        chart_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_table_tool()
{
    if (table_button_ && table_button_->defaultAction())
        table_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_selection_tool()
{
    if (selection_button_ && selection_button_->defaultAction())
        selection_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_direct_selection_tool()
{
    if (direct_selection_button_ && direct_selection_button_->defaultAction())
        direct_selection_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_free_transform_tool(int mode)
{
    free_transform_mode_ = std::clamp(mode, 0, 2);
    if (free_transform_button_ && free_transform_button_->defaultAction())
        free_transform_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_shape_tool(ShapeType shape_type)
{
    set_selected_shape(shape_type);
    if (shape_button_ && shape_button_->defaultAction())
        shape_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_pen_tool()
{
    if (pen_button_ && pen_button_->defaultAction())
        pen_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_text_tool(LayerType type)
{
    set_selected_text_layer_type(type);
    if (text_button_ && text_button_->defaultAction())
        text_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_image_tool()
{
    if (image_button_ && image_button_->defaultAction())
        image_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_color_picker_tool()
{
    if (color_picker_button_ && color_picker_button_->defaultAction())
        color_picker_button_->defaultAction()->trigger();
}

void ToolsSidebar::activate_gradient_tool()
{
    if (gradient_button_ && gradient_button_->defaultAction())
        gradient_button_->defaultAction()->trigger();
}


void ToolsSidebar::set_foreground_color(const QColor &color)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_foreground_color(color);
}

void ToolsSidebar::set_background_color(const QColor &color)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_background_color(color);
}


void ToolsSidebar::set_foreground_gradient(const QBrush &gradient)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_foreground_gradient(gradient);
}

void ToolsSidebar::set_background_gradient(const QBrush &gradient)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_background_gradient(gradient);
}

void ToolsSidebar::set_foreground_mixed(bool mixed)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_foreground_mixed(mixed);
}

void ToolsSidebar::set_background_mixed(bool mixed)
{
    if (foreground_background_swatch_) foreground_background_swatch_->set_background_mixed(mixed);
}
