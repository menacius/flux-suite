#pragma once

#include "title-data.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

/* Motion Graphics Template (.mogrt) export.
 *
 * A .mogrt that Premiere Pro can edit has to be authored by Adobe After
 * Effects. The exporter therefore translates a title into a self-contained
 * ExtendScript: running it in After Effects rebuilds the title with native
 * text and shape layers, publishes the texts and colours to Essential
 * Graphics, marks the intro and outro as protected regions and writes the
 * .mogrt. */
namespace fxm::mogrt {

struct Timing {
    double intro = 0.0; /* protected seconds at the start */
    double outro = 0.0; /* protected seconds at the end */
};

/* Derived from the pause/loop position and the authored animation. */
Timing default_timing(const Title &title);

struct Options {
    QString template_name;
    QString output_folder; /* receives <template_name>.mogrt */
    QString work_folder;   /* receives the script, .aep and result file */
    Timing timing;
};

struct Script {
    QString script_path;
    QString mogrt_path;
    QString project_path;
    QString result_path;
    QStringList warnings; /* features that do not carry over */
};

/* File system safe name used for the .mogrt and its working files. */
QString safe_template_name(const QString &name);

/* The scene description consumed by data/mogrt/mogrt-builder.jsx. */
QJsonObject describe_title(const Title &title, const Options &options,
                           QStringList &warnings);

bool write_script(const Title &title, const Options &options,
                  const QString &builder_path, Script &result,
                  QString *error);

} // namespace fxm::mogrt
