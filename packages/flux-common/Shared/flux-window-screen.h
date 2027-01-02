#pragma once

/* The display a program's main window is on, kept between runs. Without one
 * (the first run), or when that display is not connected, the window opens on
 * the system's main display. What is kept is a map { name, serial, x, y }; the
 * program keeps it in its own settings. */

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QObject>
#include <QScreen>
#include <QTimer>
#include <QVariantMap>
#include <QWindow>

#include <algorithm>
#include <functional>
#include <memory>

namespace flux::window_screen {

inline QVariantMap describe(const QScreen *screen)
{
    return {{QStringLiteral("name"), screen->name()},
            {QStringLiteral("serial"), screen->serialNumber()},
            {QStringLiteral("x"), screen->geometry().x()},
            {QStringLiteral("y"), screen->geometry().y()}};
}

/* The display that was kept, or null: the same one wherever it stands now;
 * of several alike, the one in the same place. */
inline QScreen *find(const QVariantMap &kept)
{
    QScreen *same = nullptr;
    int alike = 0;
    for (QScreen *screen : QGuiApplication::screens()) {
        const QVariantMap is = describe(screen);
        if (kept.isEmpty() || is[QStringLiteral("name")] != kept[QStringLiteral("name")].toString()
            || is[QStringLiteral("serial")] != kept[QStringLiteral("serial")].toString())
            continue;
        if (screen->geometry().topLeft() == QPoint(kept[QStringLiteral("x")].toInt(), kept[QStringLiteral("y")].toInt()))
            return screen;
        same = screen;
        ++alike;
    }
    return alike == 1 ? same : nullptr;
}

inline QScreen *to_open_on(const QVariantMap &kept)
{
    QScreen *screen = find(kept);
    return screen ? screen : QGuiApplication::primaryScreen();
}

/* Before the window is shown: in the middle of the display, no larger than it. */
inline void place(QWindow *window, QScreen *screen)
{
    if (!screen)
        return;
    const QRect room = screen->availableGeometry();
    const QSize size = window->size().boundedTo(room.size());
    window->setScreen(screen);
    window->setGeometry(QRect(room.topLeft() + QPoint((room.width() - size.width()) / 2, (room.height() - size.height()) / 2), size));
}

/* From now on the display the user moves the window to is given to `keep`.
 * Not when the system moved it, because a display was turned off or unplugged:
 * the window goes back to that one at the next start. */
inline void follow(QWindow *window, std::function<void(const QVariantMap &)> keep)
{
    auto *settled = new QTimer(window);
    settled->setSingleShot(true);
    settled->setInterval(1000);
    const auto changed = std::make_shared<QElapsedTimer>();
    const auto displays = [changed] { changed->start(); };
    QObject::connect(qGuiApp, &QGuiApplication::screenAdded, window, displays);
    QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, window, displays);
    QObject::connect(window, &QWindow::screenChanged, settled, qOverload<>(&QTimer::start));
    QObject::connect(settled, &QTimer::timeout, window, [window, changed, keep = std::move(keep)] {
        if (window->screen() && window->isVisible() && !(changed->isValid() && changed->elapsed() < 5000))
            keep(describe(window->screen()));
    });
}

} // namespace flux::window_screen
