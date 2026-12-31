#pragma once

/* What there is to put on clips, as lists for the windows. */

#include <QVariantList>

namespace flux::vision::catalog {

/* Effects: { id, kind, label, group, params, text }. id is the kind, or a
 * shader plugin's effect. */
void load(QVariantList &video, QVariantList &audio, QVariantList &plugins);
/* { id, label, group, params, plugin }, then the sound's. */
QVariantList transitions();
QVariantList transition_params(const QString &kind);
/* [{ id, label }] */
QVariantList blend_modes();

} // namespace flux::vision::catalog
