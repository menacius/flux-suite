#pragma once

#include <QColor>
#include <QImage>
#include <QString>
#include <QWidget>

#include <array>

class QToolButton;

namespace fxm::ui {

/* Everything the preview shades, evaluated at the playhead. */
struct MaterialPreviewState {
    /* Artwork colour of the layer. An image path, when set, wins. */
    QImage albedo;
    QString albedo_path;
    bool lit = false;
    bool casts_shadows = true;
    double ambient = 0.15;
    double diffuse = 1.0;
    double specular = 0.25;
    double metallic = 0.0;
    double roughness = 0.5;
    double reflection = 0.0;
    QColor emissive = Qt::white;
    double emissive_intensity = 0.0;
    /* Diffuse, specular, metallic, roughness, normal. */
    std::array<QString, 5> maps;
    double normal_strength = 1.0;
};

/* Studio preview of a layer material on a sphere, a cube or a flat card,
 * standing on a floor in the canvas background colours. The shading follows
 * the lit layer effect; the lights are a fixed studio rig, not the scene's.
 * Drag the grip under the picture to change its height. */
class MaterialPreview final : public QWidget {
public:
    enum Shape { Sphere = 0, Cube = 1, Flat = 2 };

    explicit MaterialPreview(QWidget *parent = nullptr);

    void set_state(const MaterialPreviewState &state);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QRect picture_rect() const;
    QRect grip_rect() const;
    void invalidate();
    void place_buttons();
    QImage render(const QSize &size) const;

    MaterialPreviewState state_;
    QString state_key_;
    QImage albedo_;
    std::array<QImage, 5> maps_;
    QImage rendered_;
    std::array<QToolButton *, 3> buttons_ {};
    Shape shape_ = Sphere;
    int picture_height_ = 170;
    int drag_origin_y_ = 0;
    int drag_origin_height_ = 0;
    bool resizing_ = false;
};

} // namespace fxm::ui
