#pragma once

/* Shared behaviour of effect parameter fields. Every built-in, extension and
 * audio effect goes through these helpers so that units and reset behave the
 * same everywhere. Rows are label | field | keyframes, as in Properties; the
 * label is the drag handle. */

#include "layer-effects.h"

#include <QDoubleSpinBox>
#include <QEvent>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace fxm::effects::ui {

constexpr int kLabelWidth = 96;

/* Spin box that trims insignificant zeros, can present a stored 0..1 value as
 * a percentage and never steals the wheel from the surrounding scroll area. */
class ParamSpinBox : public QDoubleSpinBox {
public:
    explicit ParamSpinBox(QWidget *parent = nullptr) : QDoubleSpinBox(parent)
    {
        setFocusPolicy(Qt::StrongFocus);
        setKeyboardTracking(false);
        setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }

    /* Wide authoring ranges must not dictate the width of a narrow dock. */
    QSize minimumSizeHint() const override
    {
        QSize size = QDoubleSpinBox::minimumSizeHint();
        size.setWidth(std::min(size.width(), 56));
        return size;
    }

    bool isPercent() const { return percent_; }
    void setPercent()
    {
        if (percent_)
            return;
        percent_ = true;
        setDecimals(std::max(decimals(), 4));
        setSingleStep(0.01);
        setSuffix(QStringLiteral(" %"));
    }

    QString textFromValue(double value) const override
    {
        QString text = locale().toString(percent_ ? value * 100.0 : value, 'f',
                                         percent_ ? 1 : decimals());
        const QString point(locale().decimalPoint());
        if (text.contains(point)) {
            while (text.endsWith(locale().zeroDigit()))
                text.chop(1);
            if (text.endsWith(point))
                text.chop(point.size());
        }
        text.remove(locale().groupSeparator());
        return text;
    }

    double valueFromText(const QString &text) const override
    {
        bool ok = false;
        const double parsed = parse(text, &ok);
        if (!ok)
            return value();
        return percent_ ? parsed / 100.0 : parsed;
    }

    QValidator::State validate(QString &text, int &) const override
    {
        bool ok = false;
        const double parsed = parse(text, &ok);
        if (!ok)
            return QValidator::Intermediate;
        const double stored = percent_ ? parsed / 100.0 : parsed;
        return stored >= minimum() && stored <= maximum()
                   ? QValidator::Acceptable
                   : QValidator::Intermediate;
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (!hasFocus()) {
            event->ignore();
            return;
        }
        QDoubleSpinBox::wheelEvent(event);
    }

private:
    double parse(QString text, bool *ok) const
    {
        if (!suffix().isEmpty())
            text.remove(suffix());
        text.remove(suffix().trimmed());
        text = text.trimmed();
        double result = locale().toDouble(text, ok);
        if (!*ok)
            result = text.toDouble(ok);
        return result;
    }

    bool percent_ = false;
};

/* Runs an action on double-click, ahead of the watched widget. */
class DoubleClickFilter : public QObject {
public:
    DoubleClickFilter(std::function<void()> action, QObject *parent)
        : QObject(parent), action_(std::move(action)) {}

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonDblClick &&
            static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            action_();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> action_;
};

inline void set_pixels(QDoubleSpinBox *spin)
{
    spin->setSuffix(QStringLiteral(" px"));
}

inline void set_degrees(QDoubleSpinBox *spin)
{
    spin->setSuffix(QStringLiteral("°"));
}

/* One table decides the unit of every native parameter. */
inline void apply_parameter_unit(LayerEffectType type,
                                 AnimatedProperty LayerEffect::*property,
                                 QDoubleSpinBox *spin)
{
    auto *param = dynamic_cast<ParamSpinBox *>(spin);
    if (!param)
        return;
    using E = LayerEffect;
    using T = LayerEffectType;
    const bool procedural = type == T::Noise || type == T::Grain ||
        type == T::FilmDistortion || type == T::AnalogDistortion ||
        type == T::DigitalDistortion || type == T::RoughenEdges;

    if (property == &E::angle_prop || property == &E::gradient_angle_prop ||
        property == &E::trim_offset_prop) {
        set_degrees(spin);
    } else if (property == &E::saturation_prop || property == &E::contrast_prop) {
        param->setPercent();
    } else if (property == &E::stroke_width_prop ||
               property == &E::padding_left_prop || property == &E::padding_right_prop ||
               property == &E::padding_top_prop || property == &E::padding_bottom_prop ||
               property == &E::corner_radius_tl_prop || property == &E::corner_radius_tr_prop ||
               property == &E::corner_radius_br_prop || property == &E::corner_radius_bl_prop ||
               property == &E::distance_prop) {
        set_pixels(spin);
    } else if (property == &E::size_prop) {
        if (type == T::MotionBlur)
            set_degrees(spin);
        else if (type != T::LensFlare && !procedural)
            set_pixels(spin);
    } else if (property == &E::amount_prop) {
        if (type == T::ChromaticAberration || type == T::Ripple ||
            type == T::WaveWarp || type == T::DisplacementMap)
            set_pixels(spin);
    } else if (property == &E::spread_prop) {
        if (type == T::DropShadow || type == T::LightWrap)
            set_pixels(spin);
    } else if (property == &E::scale_prop) {
        if (type == T::Scanlines)
            set_pixels(spin);
    } else if ((property == &E::center_x_prop || property == &E::center_y_prop) &&
               procedural) {
        set_pixels(spin);
    }
}

/* Ranges that mean "a fraction" are always shown as percentages. */
inline void apply_fraction_unit(QDoubleSpinBox *spin)
{
    auto *param = dynamic_cast<ParamSpinBox *>(spin);
    if (param && param->suffix().isEmpty() && param->maximum() == 1.0 &&
        (param->minimum() == 0.0 || param->minimum() == -1.0))
        param->setPercent();
}

/* Row labels share one column width and carry no punctuation or unit. */
inline QString clean_label(QString text)
{
    text = text.trimmed();
    while (text.endsWith(QLatin1Char(':')))
        text.chop(1);
    if (text.endsWith(QStringLiteral(" (px)")))
        text.chop(5);
    return text;
}

} // namespace fxm::effects::ui
