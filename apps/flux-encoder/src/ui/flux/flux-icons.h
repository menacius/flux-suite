#pragma once

#include <QIcon>
#include <QString>

namespace flux::ui {

// Tabler icon from the application resources, tinted for the dark theme.
// Provides Normal, Active (hover) and Disabled pixmaps; pass a colour to
// override the Normal tint (e.g. white on an accent-filled button).
QIcon fluxIcon(const QString &name, const QColor &normal = QColor());

} // namespace flux::ui
