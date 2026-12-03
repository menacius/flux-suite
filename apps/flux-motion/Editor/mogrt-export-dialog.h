#pragma once

#include "title-data.h"

class QWidget;

namespace fxm::mogrt {

/* Asks for the intro/outro regions and destination, writes the After Effects
 * script and, when After Effects is available, runs it to produce the
 * .mogrt. */
void run_export_dialog(QWidget *parent, const Title &title);

} // namespace fxm::mogrt
