#pragma once

/* Words as a picture: text clips and captions. How they look is settings, as
 * a clip keeps them: "font", "size" (in lines of a picture with 1080 on its
 * short side), "bold", "italic", "color", "align" (left, center, right),
 * "leading" (%), "tracking" (1/100 of the size), "stroke", "stroke_color",
 * "shadow" (0..100), "box" (1: behind the words), "box_color",
 * "box_opacity" (0..100), "place" (middle, top, bottom). */

#include <QImage>
#include <QMap>
#include <QRectF>
#include <QString>

namespace flux::vision {

using TextLook = QMap<QString, QString>;

/* Straight alpha, width x height; null when there is nothing to draw. */
QImage text_picture(const QString &text, const TextLook &look, int width, int height);

/* Where the words come in the picture: the block around them, without what is
 * around the letters; the height of a line and from one to the next. */
struct TextPlace {
    QRectF words;
    double size = 0, line = 0, step = 0;
    bool wrapped = false; /* a line was too long for the picture */
};
TextPlace text_place(const QString &text, const TextLook &look, int width, int height);

/* What a setting is when it is not there. */
QString text_default(const QString &name, bool caption);

} // namespace flux::vision
