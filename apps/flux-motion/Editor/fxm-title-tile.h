#pragma once

#include "fxm-canvas-background.h"
#include "fxm-thumbnail-size.h"
#include "title-assets.h"
#include "title-data.h"
#include "title-localization.h"
#include "title-preview-renderer.h"

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <algorithm>
#include <cmath>
#include <memory>

/* The title/graphic tile shared by the editor's Project dock and the OBS dock,
 * so a composition looks the same in both. */
namespace fxm::ui {

constexpr int kTitleTileBadge = 20;

inline QSize title_tile_size(int extent)
{
    const int width = extent * 3 / 2;
    return QSize(width, static_cast<int>(std::lround(width * 9.0 / 16.0)));
}

/* Room for the name below the tile. */
inline QSize title_tile_cell(const QSize &tile)
{
    return QSize(tile.width() + 12, tile.height() + 28);
}

inline int title_scene_window_count(const Title &title)
{
    int count = 0;
    for (const auto &layer : title.layers)
        if (layer && ((layer->use_as_scene_mask &&
                       layer_type_can_be_scene_mask(layer->type)) ||
                      layer_has_scene_surface(*layer)))
            ++count;
    return count;
}

inline QPixmap render_title_pixmap(const Title &title)
{
    const double time = title.playback_mode == 2 ? title.pause_time
                                                 : title.duration * 0.5;
    const QImage image = render_title_to_image(
        title, std::clamp(time, 0.0, std::max(0.0, title.duration)));
    return image.isNull() ? QPixmap() : QPixmap::fromImage(image);
}

/* Scene masks are matte controls and never appear in a normal render. A tile
 * draws them as ordinary layers so every scene window can be seen. */
inline QPixmap render_scene_windows_pixmap(const Title &title)
{
    Title visible = title;
    for (auto &layer : visible.layers) {
        if (!layer || !layer->use_as_scene_mask)
            continue;
        layer = std::make_shared<Layer>(*layer);
        layer->use_as_scene_mask = false;
    }
    return render_title_pixmap(visible);
}

/* The saved preview, or a render for a title that has none. Titles with scene
 * masks are always rendered, and kept until the title store changes. */
inline QPixmap title_tile_artwork(const Title &title, int max_width)
{
    const auto fitted = [max_width](const QPixmap &pixmap) {
        return pixmap.width() > max_width
            ? pixmap.scaledToWidth(max_width, Qt::SmoothTransformation) : pixmap;
    };
    const QByteArray encoded =
        QByteArray::fromStdString(title.preview_screenshot_png_base64);
    if (title_scene_window_count(title) > 0) {
        static QHash<QString, QPixmap> cache;
        const QString key = QStringLiteral("%1|%2|%3|%4")
            .arg(QString::fromStdString(title.id))
            .arg(TitleDataStore::instance().revision())
            .arg(static_cast<qulonglong>(qHash(encoded)))
            .arg(max_width);
        const auto found = cache.constFind(key);
        if (found != cache.constEnd())
            return found.value();
        const QPixmap rendered = fitted(render_scene_windows_pixmap(title));
        if (!rendered.isNull()) {
            if (cache.size() >= 64)
                cache.clear();
            cache.insert(key, rendered);
            return rendered;
        }
    }
    QPixmap artwork;
    if (!encoded.isEmpty())
        artwork.loadFromData(QByteArray::fromBase64(encoded), "PNG");
    if (artwork.isNull())
        artwork = render_title_pixmap(title);
    return fitted(artwork);
}

inline QRect title_tile_frame(const QSize &size)
{
    return QRect(QPoint(0, 0), size).adjusted(kThumbnailInset, kThumbnailInset,
                                              -kThumbnailInset, -kThumbnailInset);
}

inline void paint_title_tile_surface(QPainter &painter, const QRect &frame,
                                     const QPixmap &artwork)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath clip;
    clip.addRoundedRect(frame, kThumbnailRadius, kThumbnailRadius);
    painter.setClipPath(clip);
    paint_canvas_background(painter, frame, saved_canvas_background(), 8);
    if (!artwork.isNull()) {
        QRect target(QPoint(0, 0),
                     artwork.size().scaled(frame.size(), Qt::KeepAspectRatio));
        target.moveCenter(frame.center());
        painter.drawPixmap(target, artwork);
    }
    painter.restore();
}

/* Status badges run from the top left corner, clear of lower thirds. A tile
 * with scene windows gives that edge to their label and uses the bottom one. */
inline QRect title_tile_badge_rect(const QRect &frame, int slot, bool bottom)
{
    return QRect(frame.left() + 3 + slot * (kTitleTileBadge + 2),
                 bottom ? frame.bottom() - kTitleTileBadge - 2 : frame.top() + 3,
                 kTitleTileBadge, kTitleTileBadge);
}

inline void paint_title_tile_badge(QPainter &painter, const QRect &rect,
                                   const QIcon &icon)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 150));
    painter.drawRoundedRect(rect, 4, 4);
    icon.paint(&painter, rect.adjusted(3, 3, -3, -3));
    painter.restore();
}

/* "Scene windows: N" in the top right corner, as on the template cards; a tile
 * too narrow for the words keeps the number. */
inline void paint_scene_windows_badge(QPainter &painter, const QRect &frame, int count)
{
    if (count <= 0)
        return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QFont font = painter.font();
    font.setPixelSize(10);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    QString text = fxm_tr("OBSTitles.TemplateBadgeScenesFormat").arg(count);
    if (metrics.horizontalAdvance(text) + 10 > frame.width() - 6)
        text = QString::number(count);
    const int width = metrics.horizontalAdvance(text) + 10;
    const QRect tag(frame.right() - width - 2, frame.top() + 3,
                    width, metrics.height() + 3);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 175));
    painter.drawRoundedRect(tag, 4, 4);
    painter.setPen(Qt::white);
    painter.drawText(tag, Qt::AlignCenter, text);
    painter.restore();
}

inline QString title_tile_type_label(const Title &title)
{
    switch (title_display_graphic_type(title)) {
    case TitleGraphicType::Graphic: return fxm_tr("OBSTitles.GraphicTypeGraphic");
    case TitleGraphicType::Mask: return fxm_tr("OBSTitles.GraphicTypeMask");
    case TitleGraphicType::Stinger: return fxm_tr("OBSTitles.GraphicTypeStinger");
    case TitleGraphicType::VirtualSet: return fxm_tr("OBSTitles.GraphicTypeVirtualSet");
    default: return QStringLiteral("Title");
    }
}

} // namespace fxm::ui
