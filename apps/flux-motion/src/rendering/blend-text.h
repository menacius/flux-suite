#pragma once

#include "blend-mesh.h"

#include <QByteArray>
#include <QString>

namespace fxm::object3d::blend {

/* A Blender text object. Values are Blender's own; the alignments are those
 * of Curve.spacemode and Curve.align_y. */
struct TextSettings {
    QString text;
    QByteArray font_data; /* a packed font, or */
    QString font_path;    /* the font file it names (may be missing) */
    double size = 1.0;
    double extrude = 0.0;
    int align_x = 0;
    int align_y = 0;
    double line_distance = 1.0;
    double spacing = 1.0;
    int resolution = 12; /* straight pieces per curve */
};

/* The letters as a mesh in the object's XY plane, extruded along Z, laid out
 * as Blender does it. Text boxes, wrapping, bevel and offset are not
 * applied. Needs a QGuiApplication; without one the mesh carries an error. */
RawMesh text_mesh(const TextSettings &settings);

} // namespace fxm::object3d::blend
