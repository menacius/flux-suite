#pragma once

#include <QColor>
#include <QString>

#include <functional>

class QWidget;

/* The editor's solid colour selector for inspectors outside the Properties
 * panel: same picker, recent colours, libraries and themed tool window.
 * `changed` runs for every edit. Returns false when the user cancelled with
 * Escape, in which case the caller restores what it had. */
bool fxm_edit_color_popup(QWidget *anchor, const QString &title, const QColor &initial,
                          std::function<void(const QColor &)> changed);
