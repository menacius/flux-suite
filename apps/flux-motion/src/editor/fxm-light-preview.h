#pragma once

#include "layer-model.h"

#include <QImage>
#include <QString>
#include <QWidget>

#include <array>

class QToolButton;

namespace fxm::ui {

/* The light alone on a flat, matt plane: straight in front of it, or along a
 * wall beside it, where the shape of an IES profile shows best. The falloff is
 * relative to what the light gives at its target, so a distant light is not
 * dark here. Drag the grip under the picture to change its height. */
class LightPreview final : public QWidget {
public:
    enum View { Facing = 0, Wall = 1 };

    explicit LightPreview(QWidget *parent = nullptr);

    /* The light as it is at a time of the title. */
    void set_light(const TitleLight &light, double title_time);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    struct State {
        bool enabled = true;
        TitleLightType type = TitleLightType::Ambient;
        TitleLightFalloff falloff = TitleLightFalloff::None;
        uint32_t color = 0xFFFFFFFFu;
        double intensity = 1.0;
        double source_size = 0.0;
        double falloff_distance = 1.0;
        double distance = 1000.0; /* to the target */
        double cone = 45.0, feather = 0.25, rotation = 0.0;
        std::shared_ptr<const flux::render::IesProfile> ies;
        bool operator==(const State &other) const;
    };

    QRect picture_rect() const;
    QRect grip_rect() const;
    void invalidate();
    QImage render(const QSize &size) const;

    State state_;
    QImage rendered_;
    std::array<QToolButton *, 2> buttons_ {};
    View view_ = Facing;
    int picture_height_ = 150;
    int drag_origin_y_ = 0;
    int drag_origin_height_ = 0;
    bool resizing_ = false;
};

} // namespace fxm::ui
