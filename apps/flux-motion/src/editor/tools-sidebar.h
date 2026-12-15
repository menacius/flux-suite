#pragma once

#include "title-data.h"
#include "title-rich-text.h"

#include <QWidget>
#include <QGroupBox>
#include <QScrollArea>
#include <QListWidget>
#include <QToolButton>
#include <QActionGroup>
#include <QButtonGroup>
#include <QMenu>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QTextEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QComboBox>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QSlider>
#include <QPointF>
#include <QPoint>
#include <QRectF>
#include <QBrush>
#include <QColor>
#include <QPixmap>
#include <QLinearGradient>
#include <QElapsedTimer>
#include <memory>
#include <string>
#include <vector>
#include <set>

class QEvent;
class QMouseEvent;
class QWheelEvent;
class QKeyEvent;
class QContextMenuEvent;
class QResizeEvent;
class QPaintEvent;
class QPainter;
class QScrollBar;

class ForegroundBackgroundSwatch : public QWidget {
    Q_OBJECT
public:
    explicit ForegroundBackgroundSwatch(QWidget *parent = nullptr);
    void set_foreground_color(const QColor &color);
    void set_background_color(const QColor &color);
    void set_foreground_gradient(const QBrush &gradient);
    void set_background_gradient(const QBrush &gradient);
    void set_foreground_mixed(bool mixed);
    void set_background_mixed(bool mixed);
    QColor foreground_color() const { return foreground_color_; }
    QColor background_color() const { return background_color_; }

signals:
    void foreground_requested();
    void background_requested();
    void swap_requested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QRect foreground_rect() const;
    QRect background_rect() const;
    struct SwatchFill {
        int type = 0; // 0=solid, 1=gradient
        QColor color = QColor(34, 34, 34);
        QBrush gradient;
    };
    SwatchFill foreground_fill_;
    SwatchFill background_fill_;
    QColor foreground_color_ = QColor(34, 34, 34);
    QColor background_color_ = QColor(255, 255, 255);
    bool foreground_mixed_ = false;
    bool background_mixed_ = false;
};
/* ══════════════════════════════════════════════════════════════════
 *  ToolsSidebar – Photoshop-style icon-only tool palette
 * ══════════════════════════════════════════════════════════════════ */
class ToolsSidebar : public QWidget {
    Q_OBJECT

public:
    explicit ToolsSidebar(QWidget *parent = nullptr);
    void set_selected_shape(ShapeType shape_type);
    ShapeType selected_shape() const { return selected_shape_; }
    void set_selected_text_layer_type(LayerType type);
    QMenu *light_menu() const { return light_menu_; }
    LayerType selected_text_layer_type() const { return selected_text_layer_type_; }
    void set_foreground_color(const QColor &color);
    void set_background_color(const QColor &color);
    void set_foreground_gradient(const QBrush &gradient);
    void set_background_gradient(const QBrush &gradient);
    void set_foreground_mixed(bool mixed);
    void set_background_mixed(bool mixed);

    void activate_selection_tool();
    void activate_direct_selection_tool();
    void activate_free_transform_tool(int mode = 0);
    void activate_shape_tool(ShapeType shape_type);
    void activate_pen_tool();
    void activate_text_tool(LayerType type = LayerType::Text);
    void activate_image_tool();
    void activate_color_picker_tool();
    void activate_gradient_tool();
    /* Table and Chart are drawn on the canvas, like shapes. */
    void activate_table_tool();
    void activate_chart_tool();
    ChartType selected_chart_type() const { return selected_chart_type_; }
    /* 3D Objects are drawn on the canvas: a base, then pulled to a height. */
    void activate_object3d_tool();
    void set_selected_object3d_primitive(Object3DPrimitive primitive);
    Object3DPrimitive selected_object3d_primitive() const { return selected_object3d_primitive_; }
    int table_rows() const { return table_rows_; }
    int table_columns() const { return table_columns_; }

signals:
    void selection_tool_requested();
    void direct_selection_tool_requested();
    void free_transform_tool_requested(int mode);
    void shape_tool_requested(ShapeType shape_type);
    void pen_tool_requested();
    void text_tool_requested(LayerType type);
    void image_tool_requested();
    void color_picker_tool_requested();
    void gradient_tool_requested();
    void table_tool_requested();
    void chart_tool_requested();
    void object3d_tool_requested(Object3DPrimitive primitive);
    /* Custom model: the editor asks for an OBJ or .blend file (and a scene
     * object), then starts the tool. */
    void object3d_model_requested();
    void add_layer_requested(LayerType type);
    void insert_light_requested();
    void insert_camera_requested();
    void foreground_color_requested();
    void background_color_requested();
    void foreground_background_swap_requested();

private:
    void rebuild_shape_menu();
    void rebuild_text_menu();
    void rebuild_table_menu();
    void rebuild_chart_menu();
    void rebuild_object3d_menu();
    void set_selected_table_size(int rows, int columns);
    void set_selected_chart_type(ChartType type);
    void set_selected_canvas_layer_type(LayerType type);
    QToolButton *selection_button_ = nullptr;
    QToolButton *direct_selection_button_ = nullptr;
    QToolButton *free_transform_button_ = nullptr;
    QToolButton *shape_button_ = nullptr;
    QToolButton *pen_button_ = nullptr;
    QToolButton *text_button_ = nullptr;
    QToolButton *image_button_ = nullptr;
    QToolButton *color_picker_button_ = nullptr;
    QToolButton *gradient_button_ = nullptr;
    QActionGroup *tool_group_ = nullptr;
    QMenu *shape_menu_ = nullptr;
    QMenu *free_transform_menu_ = nullptr;
    int free_transform_mode_ = 0;
    QMenu *text_menu_ = nullptr;
    QMenu *table_menu_ = nullptr;
    QMenu *chart_menu_ = nullptr;
    QMenu *canvas_layer_menu_ = nullptr;
    QToolButton *table_button_ = nullptr;
    QToolButton *chart_button_ = nullptr;
    QToolButton *object3d_button_ = nullptr;
    QMenu *object3d_menu_ = nullptr;
    Object3DPrimitive selected_object3d_primitive_ = Object3DPrimitive::Cube;
    QToolButton *canvas_layer_button_ = nullptr;
    int table_rows_ = 3;
    int table_columns_ = 3;
    ChartType selected_chart_type_ = ChartType::Bar;
    LayerType selected_canvas_layer_type_ = LayerType::ColorSolid;
    QMenu *light_menu_ = nullptr;
    ForegroundBackgroundSwatch *foreground_background_swatch_ = nullptr;
    ShapeType selected_shape_ = ShapeType::Rectangle;
    LayerType selected_text_layer_type_ = LayerType::Text;
};


