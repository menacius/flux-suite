#pragma once

#include "fxm-canvas-background.h"

#include <QDir>
#include <QImage>
#include <QPainter>
#include <QString>
#include <QWidget>

namespace fxm::frame_export {

/* A native path that a word-wrapping QLabel may break after any separator,
 * so a long path wraps instead of widening the dialog. */
inline QString wrappable_path(const QString &path)
{
    static const QString zero_width_space(QChar(0x200B));
    QString shown = QDir::toNativeSeparators(path);
    shown.replace(QDir::separator(), QString(QDir::separator()) + zero_width_space);
    return shown;
}

/* Read-only frame preview for export dialogs. Transparent areas use the same
 * background pattern as the editor canvas, so a preview reads exactly like
 * the artwork the user just edited. */
class ExportPreviewView final : public QWidget {
public:
    explicit ExportPreviewView(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(320, 200);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        fxm::ui::subscribe_canvas_background(this, [this]() { update(); });
    }

    void set_image(const QImage &image)
    {
        image_ = image;
        message_.clear();
        update();
    }

    void set_message(const QString &message)
    {
        message_ = message;
        update();
    }

    QSize sizeHint() const override { return {640, 400}; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0x12, 0x12, 0x14));
        if (!image_.isNull()) {
            const QSize fitted = image_.size().scaled(rect().adjusted(12, 12, -12, -12).size(),
                                                      Qt::KeepAspectRatio);
            const QSize shown = image_.width() <= fitted.width() && image_.height() <= fitted.height()
                ? image_.size() : fitted;
            const QRect target(QPoint((width() - shown.width()) / 2, (height() - shown.height()) / 2),
                               shown);
            if (image_.hasAlphaChannel())
                fxm::ui::paint_canvas_background(painter, target, fxm::ui::saved_canvas_background(), 8);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, shown != image_.size());
            painter.drawImage(target, image_);
            painter.setPen(QColor(0x46, 0x46, 0x4e));
            painter.drawRect(target.adjusted(0, 0, -1, -1));
        }
        if (!message_.isEmpty()) {
            QRect box = rect().adjusted(24, 24, -24, -24);
            painter.setPen(QColor(0x92, 0x92, 0x9b));
            if (!image_.isNull()) {
                /* A status line over a stale preview, not instead of it. */
                const QRect band(0, height() - 30, width(), 30);
                painter.fillRect(band, QColor(0x12, 0x12, 0x14, 210));
                box = band.adjusted(12, 0, -12, 0);
            }
            painter.drawText(box, Qt::AlignCenter | Qt::TextWordWrap, message_);
        }
    }

private:
    QImage image_;
    QString message_;
};

} // namespace fxm::frame_export
