#pragma once

#include "title-data.h"

#include <QSize>
#include <QString>
#include <QStringList>

#include <vector>

class QWidget;

/* Graphics for the Kdenlive video editor.
 *
 * Animated clip: a PNG sequence with transparency plus an MLT clip file that
 * Kdenlive adds to its Project Bin as one clip, at the title's frame rate and
 * length. Title clip: a .kdenlivetitle document for Kdenlive's Title Editor,
 * in which every top-level layer is its own item and plain text layers can
 * stay editable. */
namespace fxm::kdenlive {

struct MltClip {
    QString clip_name;
    QString frames_folder;   /* relative to the .mlt file */
    QString frame_pattern;   /* e.g. "Title_%04d.png" */
    int frame_count = 0;
    double fps = 30.0;
    QSize size;
};

QString mlt_clip_xml(const MltClip &clip, const QString &root_folder);

/* Exact frame rate as an MLT/Kdenlive fraction (29.97 → 30000/1001). */
void frame_rate_fraction(double fps, int *numerator, int *denominator);

void run_export_dialog(QWidget *parent, const Title &title, double current_time);

} // namespace fxm::kdenlive
