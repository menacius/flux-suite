#pragma once

#include <QAbstractSpinBox>
#include "title-localization.h"
#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QTimer>
#include <QButtonGroup>
#include <QColor>
#include <QComboBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QList>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>

/* Compact colour picker in the style of current design and motion tools:
 * saturation/brightness field, hue and opacity strips, a before/after chip,
 * eyedropper, hex entry and RGB or HSB numbers. It has no dialog behaviour of
 * its own, so it can be embedded wherever a colour is edited. */
namespace fxm::ui {

namespace color_picker_detail {

inline void paint_transparency(QPainter &p, const QRectF &rect, int cell = 5)
{
    p.fillRect(rect, QColor(214, 214, 214));
    for (int y = 0; y * cell < rect.height(); ++y)
        for (int x = y % 2; x * cell < rect.width(); x += 2)
            p.fillRect(QRectF(rect.left() + x * cell, rect.top() + y * cell, cell, cell)
                           .intersected(rect),
                       QColor(150, 150, 150));
}

inline void paint_handle(QPainter &p, const QPointF &center, const QColor &fill)
{
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(fill);
    p.setPen(QPen(QColor(0, 0, 0, 160), 3.5));
    p.drawEllipse(center, 6.0, 6.0);
    p.setPen(QPen(Qt::white, 1.8));
    p.drawEllipse(center, 6.0, 6.0);
}

/* A draggable area reporting a normalised 0..1 position. */
class DragArea : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void(double, double)> moved;

protected:
    virtual QRectF track() const { return QRectF(rect()); }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            report(event->position());
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton)
            report(event->position());
    }

private:
    void report(const QPointF &pos)
    {
        const QRectF area = track();
        if (!moved || area.width() <= 0.0 || area.height() <= 0.0)
            return;
        moved(std::clamp((pos.x() - area.left()) / area.width(), 0.0, 1.0),
              std::clamp((pos.y() - area.top()) / area.height(), 0.0, 1.0));
    }
};

class SaturationField final : public DragArea {
public:
    using DragArea::DragArea;
    double hue = 0.0, saturation = 0.0, value = 1.0;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 4, 4);
        p.save();
        p.setClipPath(clip);
        QLinearGradient across(rect().topLeft(), rect().topRight());
        across.setColorAt(0.0, Qt::white);
        across.setColorAt(1.0, QColor::fromHsvF(std::min(hue, 0.9999), 1.0, 1.0));
        p.fillRect(rect(), across);
        QLinearGradient down(rect().topLeft(), rect().bottomLeft());
        down.setColorAt(0.0, QColor(0, 0, 0, 0));
        down.setColorAt(1.0, Qt::black);
        p.fillRect(rect(), down);
        p.restore();
        paint_handle(p, QPointF(saturation * width(), (1.0 - value) * height()),
                     QColor::fromHsvF(std::min(hue, 0.9999), saturation, value));
    }
};

class ColorStrip final : public DragArea {
public:
    enum Kind { Hue, Alpha };
    ColorStrip(Kind kind, QWidget *parent) : DragArea(parent), kind_(kind)
    {
        setFixedHeight(16);
        setCursor(Qt::PointingHandCursor);
    }
    double position = 0.0;
    QColor opaque = Qt::white;

protected:
    QRectF track() const override { return QRectF(rect()).adjusted(7, 2, -7, -2); }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF bar = QRectF(rect()).adjusted(0, 2, 0, -2);
        QPainterPath clip;
        clip.addRoundedRect(bar, 6, 6);
        p.save();
        p.setClipPath(clip);
        QLinearGradient gradient(track().topLeft(), track().topRight());
        if (kind_ == Hue) {
            for (int i = 0; i <= 6; ++i)
                gradient.setColorAt(i / 6.0, QColor::fromHsvF((i % 6) / 6.0, 1.0, 1.0));
        } else {
            paint_transparency(p, bar);
            QColor clear = opaque;
            clear.setAlpha(0);
            gradient.setColorAt(0.0, clear);
            gradient.setColorAt(1.0, opaque);
        }
        p.fillRect(bar, gradient);
        p.restore();
        QColor handle = kind_ == Hue
            ? QColor::fromHsvF(std::min(position, 0.9999), 1.0, 1.0) : opaque;
        p.setRenderHint(QPainter::Antialiasing, true);
        paint_handle(p, QPointF(track().left() + position * track().width(),
                                track().center().y()), handle);
    }

private:
    Kind kind_;
};

/* Left half: the colour before editing (click to go back). Right half: now. */
class CompareChip final : public QWidget {
public:
    explicit CompareChip(QWidget *parent) : QWidget(parent)
    {
        setFixedSize(52, 38);
        setCursor(Qt::PointingHandCursor);
        setToolTip(fxm_tr("OBSTitles.PreviousCurrentColourClickTheLeftHalfTooltip"));
    }
    QColor original, current;
    std::function<void()> revert;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath clip;
        clip.addRoundedRect(area, 4, 4);
        p.setClipPath(clip);
        paint_transparency(p, area);
        p.fillRect(QRectF(area.left(), area.top(), area.width() / 2.0, area.height()), original);
        p.fillRect(QRectF(area.center().x(), area.top(), area.width() / 2.0, area.height()), current);
        p.setClipping(false);
        p.setPen(QPen(QColor(0, 0, 0, 140), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(area, 4, 4);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && event->position().x() < width() / 2.0 && revert)
            revert();
    }
};

/* Enter commits the hex value instead of closing the surrounding dialog. */
class HexEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        QLineEdit::keyPressEvent(event);
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            event->accept();
    }
};

} // namespace color_picker_detail

inline QString color_picker_hex(const QColor &color)
{
    QString text = color.name(QColor::HexRgb).mid(1);
    if (color.alpha() < 255)
        text += QStringLiteral("%1").arg(color.alpha(), 2, 16, QLatin1Char('0'));
    return text.toUpper();
}

/* Accepts RGB, RRGGBB and RRGGBBAA, with or without '#'. Six-digit input keeps
 * the current opacity, so pasting a brand colour does not reset it. */
inline bool color_picker_parse_hex(QString text, int current_alpha, QColor &color)
{
    text = text.trimmed();
    if (text.startsWith(QLatin1Char('#')))
        text.remove(0, 1);
    if (text.size() == 3)
        text = QString(2, text[0]) + QString(2, text[1]) + QString(2, text[2]);
    if (text.size() != 6 && text.size() != 8)
        return false;
    bool ok = false;
    const uint value = text.toUInt(&ok, 16);
    if (!ok)
        return false;
    color = text.size() == 6
        ? QColor((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF, current_alpha)
        : QColor((value >> 24) & 0xFF, (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
    return true;
}

/* Row of mutually exclusive buttons; the callback runs only on user clicks. */
inline QWidget *make_segmented(QWidget *parent, const QStringList &labels, int current,
                               std::function<void(int)> chosen,
                               QList<QToolButton *> *created = nullptr)
{
    auto *host = new QWidget(parent);
    auto *row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(1);
    auto *group = new QButtonGroup(host);
    for (int i = 0; i < labels.size(); ++i) {
        auto *button = new QToolButton(host);
        button->setObjectName(QStringLiteral("FxmSegment"));
        button->setText(labels[i]);
        button->setCheckable(true);
        button->setChecked(i == current);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        group->addButton(button, i);
        row->addWidget(button);
        if (created)
            created->append(button);
    }
    QObject::connect(group, &QButtonGroup::idClicked, host,
                     [chosen = std::move(chosen)](int id) { chosen(id); });
    return host;
}

/* Lets a frameless tool popup be moved by its header. */
class WindowDragHandle : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            offset_ = event->globalPosition().toPoint() - window()->pos();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton)
            window()->move(event->globalPosition().toPoint() - offset_);
    }

private:
    QPoint offset_;
};

/* Closes a tool window once it has lost focus completely: neither it nor one
 * of its own child popups (menus, combo lists) is active any more. `keep_open`
 * can veto, for example while the user works on another window on purpose. */
class PopupFocusCloser final : public QObject {
public:
    PopupFocusCloser(QWidget *target, std::function<bool()> keep_open = {})
        : QObject(target), target_(target), keep_open_(std::move(keep_open))
    {
        target->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == target_ && event->type() == QEvent::WindowDeactivate) {
            QTimer::singleShot(60, this, [this]() {
                if (!target_ || !target_->isVisible() || target_->isActiveWindow() ||
                    QApplication::activePopupWidget())
                    return;
                QWidget *active = QApplication::activeWindow();
                if (active && target_->isAncestorOf(active))
                    return;
                if (keep_open_ && keep_open_())
                    return;
                target_->close();
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QWidget> target_;
    std::function<bool()> keep_open_;
};

class ColorPicker : public QWidget {
public:
    /* Called for every user edit; never for set_color(). */
    std::function<void(const QColor &)> changed;

    explicit ColorPicker(QWidget *parent = nullptr, int field_height = 170)
        : QWidget(parent)
    {
        using namespace color_picker_detail;
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(6);

        field_ = new SaturationField(this);
        field_->setFixedHeight(field_height);
        field_->setMinimumWidth(240);
        field_->setCursor(Qt::CrossCursor);
        root->addWidget(field_);

        auto *middle = new QHBoxLayout;
        middle->setSpacing(8);
        eyedropper_ = new QToolButton(this);
        eyedropper_->setFixedSize(32, 32);
        eyedropper_->setIconSize(QSize(18, 18));
        eyedropper_->hide();
        middle->addWidget(eyedropper_);
        auto *strips = new QVBoxLayout;
        strips->setSpacing(4);
        hue_ = new ColorStrip(ColorStrip::Hue, this);
        alpha_ = new ColorStrip(ColorStrip::Alpha, this);
        hue_->setToolTip(fxm_tr("OBSTitles.HueTooltip"));
        alpha_->setToolTip(fxm_tr("OBSTitles.Opacity"));
        strips->addWidget(hue_);
        strips->addWidget(alpha_);
        middle->addLayout(strips, 1);
        chip_ = new CompareChip(this);
        middle->addWidget(chip_);
        root->addLayout(middle);

        auto *numbers = new QHBoxLayout;
        numbers->setSpacing(4);
        auto *hash = new QLabel(QStringLiteral("#"), this);
        numbers->addWidget(hash);
        hex_ = new HexEdit(this);
        hex_->setMaxLength(9);
        hex_->setFixedWidth(68);
        hex_->setToolTip(fxm_tr("OBSTitles.HexRRGGBBOrRRGGBBAATooltip"));
        numbers->addWidget(hex_);
        mode_ = new QComboBox(this);
        mode_->addItems({QStringLiteral("RGB"), QStringLiteral("HSB")});
        mode_->setCurrentIndex(std::clamp(
            QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Color"))
                .value(QStringLiteral("pickerMode"), 0).toInt(), 0, 1));
        numbers->addWidget(mode_);
        for (auto *&spin : channels_) {
            spin = make_spin();
            numbers->addWidget(spin, 1);
        }
        opacity_ = make_spin();
        opacity_->setRange(0, 100);
        opacity_->setSuffix(QStringLiteral("%"));
        opacity_->setToolTip(fxm_tr("OBSTitles.Opacity"));
        opacity_->setMinimumWidth(46);
        numbers->addWidget(opacity_, 1);
        root->addLayout(numbers);

        field_->moved = [this](double x, double y) {
            s_ = x;
            v_ = 1.0 - y;
            make_visible();
            edited();
        };
        hue_->moved = [this](double x, double) {
            h_ = x;
            make_visible();
            edited();
        };
        alpha_->moved = [this](double x, double) {
            a_ = x;
            edited();
        };
        chip_->revert = [this]() {
            load(chip_->original);
            edited();
        };
        QObject::connect(hex_, &QLineEdit::editingFinished, this, [this]() {
            QColor parsed;
            if (hex_->text() != color_picker_hex(color()) &&
                color_picker_parse_hex(hex_->text(), color().alpha(), parsed)) {
                load(parsed);
                edited();
            } else {
                refresh();
            }
        });
        QObject::connect(mode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                         [this](int index) {
            QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Color"))
                .setValue(QStringLiteral("pickerMode"), index);
            refresh();
        });
        for (auto *spin : channels_) {
            QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
                if (mode_->currentIndex() == 0) {
                    load(QColor(channels_[0]->value(), channels_[1]->value(),
                                channels_[2]->value(), color().alpha()));
                } else {
                    h_ = channels_[0]->value() / 360.0;
                    s_ = channels_[1]->value() / 100.0;
                    v_ = channels_[2]->value() / 100.0;
                }
                edited();
            });
        }
        QObject::connect(opacity_, QOverload<int>::of(&QSpinBox::valueChanged), this,
                         [this](int value) {
            a_ = value / 100.0;
            edited();
        });

        set_color(Qt::white);
        set_original(Qt::white);
    }

    QColor color() const
    {
        QColor result = QColor::fromHsvF(std::min(h_, 0.9999), s_, v_);
        result.setAlphaF(static_cast<float>(a_));
        return result;
    }

    void set_color(const QColor &value)
    {
        if (!value.isValid())
            return;
        load(value);
        refresh();
    }

    void set_original(const QColor &value)
    {
        chip_->original = value;
        chip_->update();
    }

    void set_eyedropper(const QIcon &icon, const QString &tooltip, std::function<void()> action)
    {
        eyedropper_->setIcon(icon);
        eyedropper_->setToolTip(tooltip);
        eyedropper_->show();
        QObject::connect(eyedropper_, &QToolButton::clicked, this,
                         [action = std::move(action)]() { action(); });
    }

private:
    QSpinBox *make_spin()
    {
        auto *spin = new QSpinBox(this);
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setAlignment(Qt::AlignCenter);
        spin->setKeyboardTracking(false);
        spin->setMinimumWidth(34);
        return spin;
    }

    void load(const QColor &value)
    {
        /* Keep the hue and saturation the user chose while the colour passes
         * through black or grey, where RGB cannot express them. */
        if (value.rgb() != color().rgb()) {
            const QColor hsv = value.toHsv();
            v_ = hsv.valueF();
            if (v_ > 0.0)
                s_ = hsv.hsvSaturationF();
            if (hsv.hsvHueF() >= 0.0)
                h_ = hsv.hsvHueF();
        }
        a_ = value.alphaF();
    }

    /* Choosing a colour while fully transparent would look like nothing
     * happened, so picking one restores full opacity. */
    void make_visible()
    {
        if (a_ <= 0.0)
            a_ = 1.0;
    }

    void edited()
    {
        refresh();
        if (changed)
            changed(color());
    }

    void refresh()
    {
        const QColor now = color();
        field_->hue = h_;
        field_->saturation = s_;
        field_->value = v_;
        field_->update();
        hue_->position = h_;
        hue_->update();
        alpha_->position = a_;
        alpha_->opaque = QColor(now.red(), now.green(), now.blue());
        alpha_->update();
        chip_->current = now;
        chip_->update();
        if (!hex_->hasFocus() || !hex_->isModified())
            hex_->setText(color_picker_hex(now));

        const bool rgb = mode_->currentIndex() == 0;
        const int values[3] = {
            rgb ? now.red() : static_cast<int>(std::lround(h_ * 360.0)),
            rgb ? now.green() : static_cast<int>(std::lround(s_ * 100.0)),
            rgb ? now.blue() : static_cast<int>(std::lround(v_ * 100.0))};
        const char *const names_rgb[3] = {"Red", "Green", "Blue"};
        const char *const names_hsb[3] = {"Hue", "Saturation", "Brightness"};
        for (int i = 0; i < 3; ++i) {
            const QSignalBlocker blocker(channels_[i]);
            channels_[i]->setRange(0, rgb ? 255 : (i == 0 ? 360 : 100));
            channels_[i]->setValue(values[i]);
            channels_[i]->setToolTip(QString::fromLatin1(rgb ? names_rgb[i] : names_hsb[i]));
        }
        const QSignalBlocker blocker(opacity_);
        opacity_->setValue(static_cast<int>(std::lround(a_ * 100.0)));
    }

    double h_ = 0.0, s_ = 0.0, v_ = 1.0, a_ = 1.0;
    color_picker_detail::SaturationField *field_ = nullptr;
    color_picker_detail::ColorStrip *hue_ = nullptr;
    color_picker_detail::ColorStrip *alpha_ = nullptr;
    color_picker_detail::CompareChip *chip_ = nullptr;
    QToolButton *eyedropper_ = nullptr;
    QLineEdit *hex_ = nullptr;
    QComboBox *mode_ = nullptr;
    QSpinBox *channels_[3] = {};
    QSpinBox *opacity_ = nullptr;
};

} // namespace fxm::ui
