#pragma once

/* A rotary control beside an angle field. It only drives the field, so undo,
 * keyframing and ranges stay exactly those of the field. */

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QWidget>

#include <algorithm>
#include <cmath>

class FxmAngleDial final : public QWidget {
public:
    explicit FxmAngleDial(QDoubleSpinBox *field, QWidget *parent = nullptr)
        : QWidget(parent), field_(field)
    {
        setObjectName(QStringLiteral("FluxMotionAngleDial"));
        setFixedSize(18, 18);
        setCursor(Qt::PointingHandCursor);
        setToolTip(field->toolTip());
        /* Values are often loaded with signals blocked, so follow repaints. */
        field->installEventFilter(this);
        compact_field();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == field_) {
            switch (event->type()) {
            case QEvent::StyleChange: compact_field(); break;
            case QEvent::Paint:
                if (field_->value() != shown_)
                    update();
                break;
            case QEvent::EnabledChange: setEnabled(field_->isEnabled()); break;
            case QEvent::ShowToParent: show(); break;
            case QEvent::HideToParent: hide(); break;
            default: break;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (!field_)
            return;
        shown_ = field_->value();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPalette::ColorGroup group = isEnabled() ? QPalette::Active : QPalette::Disabled;
        const QPointF center(width() / 2.0, height() / 2.0);
        const double radius = std::min(width(), height()) / 2.0 - 1.0;
        painter.setPen(QPen(palette().color(group, QPalette::Mid), 1.5));
        painter.setBrush(palette().color(group, QPalette::Base));
        painter.drawEllipse(center, radius, radius);
        /* Zero points up and positive angles turn clockwise. */
        const double radians = shown_ * 3.14159265358979323846 / 180.0;
        const QPointF tip = center + QPointF(std::sin(radians), -std::cos(radians)) * (radius - 1.0);
        painter.setPen(QPen(palette().color(group, QPalette::WindowText), 2.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(center, tip);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (!field_ || event->button() != Qt::LeftButton)
            return;
        last_pointer_angle_ = pointer_angle(event->position());
        dragged_ = field_->value();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!field_ || !(event->buttons() & Qt::LeftButton))
            return;
        /* Accumulate deltas so several turns are possible. */
        const double angle = pointer_angle(event->position());
        dragged_ += std::remainder(angle - last_pointer_angle_, 360.0);
        last_pointer_angle_ = angle;
        const double value = (event->modifiers() & Qt::ShiftModifier)
            ? std::round(dragged_ / 15.0) * 15.0 : std::round(dragged_);
        field_->setValue(std::clamp(value, field_->minimum(), field_->maximum()));
        update();
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (!field_ || event->angleDelta().y() == 0)
            return;
        field_->setValue(field_->value() + (event->angleDelta().y() > 0 ? 1.0 : -1.0));
        update();
        event->accept();
    }

private:
    /* The dial takes part of the field's width, so drop the themed padding to
     * keep signed values readable. Inspectors restyle their fields later. */
    void compact_field()
    {
        const QString rule = QStringLiteral(
            "QDoubleSpinBox{padding:0;}QDoubleSpinBox QLineEdit{padding:0;}");
        if (field_ && !field_->styleSheet().endsWith(rule))
            field_->setStyleSheet(field_->styleSheet() + rule);
    }

    double pointer_angle(const QPointF &position) const
    {
        const QPointF offset = position - QPointF(width() / 2.0, height() / 2.0);
        return std::atan2(offset.x(), -offset.y()) * 180.0 / 3.14159265358979323846;
    }

    QPointer<QDoubleSpinBox> field_;
    double shown_ = 0.0;
    double dragged_ = 0.0;
    double last_pointer_angle_ = 0.0;
};

/* Call once the field already sits in a layout: the dial and the field take its
 * place together. */
inline void fxm_attach_angle_dial(QDoubleSpinBox *field)
{
    if (!field || !field->parentWidget() || !field->parentWidget()->layout() ||
        field->property("fxmAngleDial").toBool())
        return;
    QWidget *parent = field->parentWidget();
    auto *row = new QWidget(parent);
    delete parent->layout()->replaceWidget(field, row, Qt::FindChildrenRecursively);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto *dial = new FxmAngleDial(field, row);
    layout->addWidget(dial);
    layout->addWidget(field, 1);
    field->setProperty("fxmAngleDial", true);
    dial->setEnabled(field->isEnabled());
    row->show();
    field->show();
}
