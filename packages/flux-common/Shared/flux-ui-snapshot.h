#pragma once
/* Development aid: pictures of an application's windows, menus and settings
 * pages, to check how they look. Its settings are kept in a registry key of its
 * own, and its windows stay off the screen: the user's are not touched. */

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QComboBox>
#include <QPixmap>
#include <QStandardPaths>
#include <QThread>
#include <QWidget>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace flux::snapshot {

/* Before anything reads a setting. */
inline bool isolate()
{
    QStandardPaths::setTestModeEnabled(true);
#ifdef Q_OS_WIN
    HKEY key = nullptr;
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\FluxUiSnapshot");
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\FluxUiSnapshot", 0, nullptr, REG_OPTION_VOLATILE,
                        KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    return RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
#else
    return true;
#endif
}

inline void wait(int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
}

inline void save(QWidget *widget, const QDir &folder, const QString &name)
{
    if (widget)
        widget->grab().save(folder.filePath(name + QStringLiteral(".png")));
}

/* Each menu of the window's menu bar. */
inline void save_menus(QMenuBar *bar, const QDir &folder)
{
    if (!bar)
        return;
    int index = 0;
    for (QAction *action : bar->actions()) {
        if (QMenu *menu = action->menu()) {
            menu->popup(QPoint(-20000, 100));
            wait(80);
            save(menu, folder, QStringLiteral("menu-%1").arg(index++));
            menu->close();
        }
    }
}

/* The menus that open from a window's buttons. */
inline void save_button_menus(QWidget *window, const QDir &folder)
{
    int index = 0;
    for (QMenu *menu : window->findChildren<QMenu *>()) {
        if (!qobject_cast<QAbstractButton *>(menu->parentWidget()) || !menu->parentWidget()->isVisible())
            continue;
        menu->popup(QPoint(-20000, 100));
        wait(80);
        save(menu, folder, QStringLiteral("button-menu-%1").arg(index++));
        menu->close();
    }
}

/* The list of a window's first combo box. */
inline void save_combo(QWidget *window, const QDir &folder, const QString &name)
{
    for (QComboBox *combo : window->findChildren<QComboBox *>()) {
        if (!combo->isVisible() || !combo->isEnabled() || combo->count() < 2)
            continue;
        combo->showPopup();
        wait(200);
        save(combo->view()->window(), folder, name);
        combo->hidePopup();
        return;
    }
}

/* Each page of a window that lists its pages at the side. */
inline void save_pages(QWidget *window, const QDir &folder, const QString &name)
{
    if (!window)
        return;
    auto *pages = window->findChild<QListWidget *>();
    for (int row = 0; pages && row < pages->count(); ++row) {
        pages->setCurrentRow(row);
        wait(120);
        save(window, folder, QStringLiteral("%1-%2").arg(name).arg(row));
    }
}

} // namespace flux::snapshot
