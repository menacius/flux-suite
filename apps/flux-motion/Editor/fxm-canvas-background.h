#pragma once

#include <QColor>
#include <QObject>
#include <QPainter>
#include <QPointer>
#include <QRect>
#include <QSettings>
#include <QString>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

/* The canvas background chosen in the editor is shared by every surface that
 * previews artwork (canvas, text style thumbnails, text style editor), so they
 * all read it from here and follow its changes. */
namespace fxm::ui {

inline std::pair<QColor, QColor> canvas_background_colors(int pattern)
{
    switch (pattern) {
    case 0: return {QColor(0xee, 0xee, 0xee), QColor(0xc8, 0xc8, 0xc8)};
    case 2: return {QColor(0x1f, 0x1f, 0x1f), QColor(0x36, 0x36, 0x36)};
    case 3: return {QColor(Qt::white), QColor(Qt::white)};
    case 4: return {QColor(Qt::black), QColor(Qt::black)};
    case 5: return {QColor(0x4a, 0x4a, 0x4a), QColor(0x4a, 0x4a, 0x4a)};
    default: return {QColor(0x33, 0x33, 0x33), QColor(0x4a, 0x4a, 0x4a)};
    }
}

inline int saved_canvas_background()
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    const int pattern = settings.value(
        QStringLiteral("TitleEditorLayout/canvasTransparency"), 1).toInt();
    return std::clamp(pattern, 0, 5);
}

inline void paint_canvas_background(QPainter &painter, const QRect &rect,
                                    int pattern, int cell)
{
    const auto [first, second] = canvas_background_colors(pattern);
    painter.fillRect(rect, first);
    if (first == second || cell <= 0)
        return;
    for (int y = 0; y * cell < rect.height(); ++y) {
        for (int x = y % 2 ? 0 : 1; x * cell < rect.width(); x += 2) {
            painter.fillRect(QRect(rect.left() + x * cell, rect.top() + y * cell,
                                   cell, cell).intersected(rect), second);
        }
    }
}

using CanvasBackgroundSubscribers =
    std::vector<std::pair<QPointer<QObject>, std::function<void()>>>;

inline CanvasBackgroundSubscribers &canvas_background_subscribers()
{
    static CanvasBackgroundSubscribers subscribers;
    return subscribers;
}

/* The callback is dropped automatically once its context object is gone. */
inline void subscribe_canvas_background(QObject *context, std::function<void()> callback)
{
    if (context && callback)
        canvas_background_subscribers().emplace_back(context, std::move(callback));
}

inline void notify_canvas_background_changed()
{
    auto &subscribers = canvas_background_subscribers();
    subscribers.erase(std::remove_if(subscribers.begin(), subscribers.end(),
                                     [](const auto &entry) { return !entry.first; }),
                      subscribers.end());
    const CanvasBackgroundSubscribers current = subscribers;
    for (const auto &entry : current)
        if (entry.first)
            entry.second();
}

} // namespace fxm::ui
