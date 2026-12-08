#pragma once

#include "fxm-color-popup.h"
#include "../text/title-rich-text.h"

#include <QString>

#include <functional>

class QWidget;

/* Gradient page of the editor's Appearance selector for inspectors outside the
 * Properties panel. Reports every change live; returns false when the user
 * cancelled with Escape. */
bool fxm_edit_gradient_popup(QWidget *anchor, const QString &title,
                             const RichTextFill &initial,
                             std::function<void(const RichTextFill &)> changed,
                             FxmPaintModeSwitch *mode_switch = nullptr);
