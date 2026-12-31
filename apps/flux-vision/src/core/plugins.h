#pragma once

/* Plugins of two kinds, each in a folder of plugins:
 *   <name>.dll             the Broadcaster's plugin interface (sdk/): video and
 *                          audio filters
 *   <name>/plugin.json     transitions and effects written as shaders
 *                          (README.md, "Plugins") */

#include "model/project.h"

#include <QList>
#include <QStringList>
#include <QVariantList>

namespace flux::vision::plugins {

struct ShaderEffect {
    QString id; /* "<folder>/<id>" */
    QString name, group, file;
    QVariantList params; /* as FilterCatalog's: { key: p1.., label, type, min, max, step, value, unit } */
};
struct Info {
    QString name, title, version, author, description, error, path;
    bool enabled = true;
    QStringList offers;
};

/* Before anything is drawn. Folders that are not there are no problem.
 * disabled: names of plugins that are left alone. */
void load(const QStringList &folders, const QStringList &disabled = {});
/* Beside the program, in the data folder, and FLUX_VISION_PLUGINS. */
QStringList folders();
const QList<Info> &list();
const QList<ShaderEffect> &effects();
/* The files of plugins' effects as they are on this computer. */
void resolve(Project &project);

} // namespace flux::vision::plugins
