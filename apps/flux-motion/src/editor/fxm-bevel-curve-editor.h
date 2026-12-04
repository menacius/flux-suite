#pragma once

#include "bevel-curve.h"

#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QToolButton;
class FxmSwitch;

namespace fxm::ui {

class BevelGraph;

/* Editor of a hand-drawn bevel profile: a preset list, a graph whose points
 * can be added, dragged and made sharp or smooth, and the sampling switches.
 * Presets saved by the user are shared by all titles. */
class BevelCurveEditor final : public QWidget {
public:
    explicit BevelCurveEditor(QWidget *parent = nullptr);

    /* Shows the layer's profile. Ignored while a point is being dragged. */
    void set_profile(const std::vector<BevelCurvePoint> &points,
                     bool sample_straight, bool sample_even);
    const std::vector<BevelCurvePoint> &points() const { return points_; }
    bool sample_straight() const;
    bool sample_even() const;

    /* Called for user edits only. */
    std::function<void()> on_changed;
    /* True when a point drag starts, false when it ends. */
    std::function<void(bool)> on_drag;

private:
    friend class BevelGraph;

    struct Preset {
        QString name;
        std::vector<BevelCurvePoint> points;
    };

    void apply(std::vector<BevelCurvePoint> points);
    void edited();
    void refresh_controls();
    void refresh_presets();
    void save_preset();
    void store_presets();
    void show_menu();
    std::vector<Preset> presets() const;

    std::vector<BevelCurvePoint> points_ = fxm::bevel_curve::straight();
    std::vector<Preset> user_presets_;
    BevelGraph *graph_ = nullptr;
    QComboBox *presets_box_ = nullptr;
    QToolButton *zoom_in_ = nullptr;
    QToolButton *zoom_out_ = nullptr;
    QToolButton *smooth_ = nullptr;
    FxmSwitch *straight_ = nullptr;
    FxmSwitch *even_ = nullptr;
};

} // namespace fxm::ui
