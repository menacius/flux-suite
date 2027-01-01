#pragma once

/* New graphics as files of Flux Motion (.fxmproj), made from the one it begins
 * with itself (resources/new-graphic.json): a text in the middle. */

#include "../render/text-picture.h"

#include <QByteArray>

namespace flux::vision {

/* The name is also what it says. Empty: `blank` is not one. */
QByteArray new_title(const QByteArray &blank, const QString &name, int width, int height, double fps);

/* One that looks as text_picture() draws the words, and stays for as long as
 * its clip. */
QByteArray text_title(const QByteArray &blank, const QString &name, const QString &text, const TextLook &look,
                      int width, int height, double fps);

} // namespace flux::vision
