#pragma once

#include "title-assets.h"
#include "title-localization.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSettings>
#include <QSlider>
#include <QTimer>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <utility>
#include "fxm-theme-style.h"

/* The one thumbnail size control of the library panels: a slim slider row,
 * also driven by Ctrl+wheel over the list. The size is saved per library. */
namespace fxm::ui {

/* Every library tile looks the same: a square thumbnail with these corners and
 * two caption lines (name, category) below it. */
constexpr int kThumbnailMinimum = 48;
constexpr int kThumbnailDefault = 80;
constexpr int kThumbnailMaximum = 192;
constexpr int kThumbnailInset = 2;
constexpr int kThumbnailRadius = 5;

inline QSize apply_thumbnail_metrics(QListWidget *list, int extent)
{
    const QSize cell(extent + 24, extent + 44);
    list->setSpacing(2);
    list->setIconSize(QSize(extent, extent));
    list->setGridSize(cell);
    list->setUniformItemSizes(true);
    return cell;
}

/* The zoom slider looks the same under the editor theme and inside OBS. */
inline void style_zoom_slider(QSlider *slider)
{
    slider->setStyleSheet(fxm_themed(QStringLiteral(
        "QSlider{background:transparent;}"
        "QSlider::groove:horizontal{height:3px;border:none;border-radius:1px;background:@border_strong;}"
        "QSlider::sub-page:horizontal{height:3px;border-radius:1px;background:@accent;}"
        "QSlider::add-page:horizontal{height:3px;border-radius:1px;background:@border_strong;}"
        "QSlider::handle:horizontal{width:11px;height:11px;margin:-4px 0;border:none;"
        "border-radius:5px;background:@bright;}")));
    slider->setMinimumHeight(16);
}

class ThumbnailWheelZoom final : public QObject {
public:
    explicit ThumbnailWheelZoom(QSlider *slider) : QObject(slider), slider_(slider) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Wheel) {
            auto *wheel = static_cast<QWheelEvent *>(event);
            if (wheel->modifiers().testFlag(Qt::ControlModifier)) {
                const int delta = wheel->angleDelta().y();
                if (delta != 0)
                    slider_->setValue(slider_->value() +
                                      (delta > 0 ? slider_->pageStep() : -slider_->pageStep()));
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QSlider *slider_;
};

/* apply(size) must set the list metrics and rebuild the thumbnails. It is not
 * called here: read the initial size from the slider's value(). */
inline QSlider *add_thumbnail_size_row(QBoxLayout *layout, QListWidget *list,
                                       const QString &library_key,
                                       std::function<void(int)> apply)
{
    QWidget *parent = list->parentWidget();
    const QString key = QStringLiteral("thumbnail_size/%1").arg(library_key);

    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    const auto make_icon = [parent](const char *file_name) {
        auto *label = new QLabel(parent);
        label->setPixmap(fxm_icon(file_name).pixmap(QSize(14, 14)));
        return label;
    };
    auto *slider = new QSlider(Qt::Horizontal, parent);
    slider->setRange(kThumbnailMinimum, kThumbnailMaximum);
    slider->setPageStep(8);
    slider->setValue(std::clamp(
        QSettings(QStringLiteral("FluxMotion"), QStringLiteral("EditorPanels"))
            .value(key, kThumbnailDefault).toInt(),
        kThumbnailMinimum, kThumbnailMaximum));
    slider->setToolTip(fxm_tr("OBSTitles.ThumbnailSizeCtrlMouseWheelOverTheTooltip"));
    slider->setAccessibleName(fxm_tr("OBSTitles.TemplateCardSize"));
    slider->setMaximumWidth(160);
    style_zoom_slider(slider);
    row->addStretch(1);
    row->addWidget(make_icon("zoom-out.svg"));
    row->addWidget(slider, 1);
    row->addWidget(make_icon("zoom-in.svg"));
    layout->addLayout(row);

    /* Rebuilding decodes every thumbnail, so coalesce the steps of a drag. */
    auto *settle = new QTimer(slider);
    settle->setSingleShot(true);
    settle->setInterval(30);
    QObject::connect(settle, &QTimer::timeout, slider,
                     [slider, key, apply = std::move(apply)]() {
        QSettings(QStringLiteral("FluxMotion"), QStringLiteral("EditorPanels"))
            .setValue(key, slider->value());
        apply(slider->value());
    });
    QObject::connect(slider, &QSlider::valueChanged, settle, [settle]() {
        if (!settle->isActive())
            settle->start();
    });

    list->viewport()->installEventFilter(new ThumbnailWheelZoom(slider));
    return slider;
}

} // namespace fxm::ui
