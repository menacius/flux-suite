#pragma once

#include <QColor>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <functional>

class QWidget;

/* Lets one selector switch between paint kinds (for example Solid and
 * Gradient). Choosing another kind closes the selector with `requested` set;
 * the caller opens the matching selector at `position`. */
struct FxmPaintModeSwitch {
    QStringList labels;
    int current = 0;
    int requested = -1;
    QPoint position;
    bool use_position = false;
};

/* The editor's solid colour selector for inspectors outside the Properties
 * panel: same picker, recent colours, libraries and themed tool window.
 * `changed` runs for every edit. Returns false when the user cancelled with
 * Escape, in which case the caller restores what it had. */
bool fxm_edit_color_popup(QWidget *anchor, const QString &title, const QColor &initial,
                          std::function<void(const QColor &)> changed,
                          FxmPaintModeSwitch *mode_switch = nullptr);

/* The "None" page of the same selector: only the paint-kind switch and a note. */
bool fxm_edit_none_popup(QWidget *anchor, FxmPaintModeSwitch *mode_switch);

/* Opens the shared selector and returns the colour left in it. Returns false
 * when the user cancelled or never changed anything. */
inline bool fxm_pick_color(QWidget *anchor, const QString &title, const QColor &initial,
                           QColor &result)
{
    bool edited = false;
    QColor latest = initial;
    if (!fxm_edit_color_popup(anchor, title, initial, [&](const QColor &color) {
            latest = color;
            edited = true;
        }) || !edited)
        return false;
    result = latest;
    return true;
}
