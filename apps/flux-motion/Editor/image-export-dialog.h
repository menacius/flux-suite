#pragma once

#include "title-data.h"

class QWidget;

namespace fxm::image_export {

/* Export the frame at current_time, or a range of the animation, to still
 * images, image sequences, animated GIF/PNG/WebP or layered PSD/XCF/ORA. */
void run_export_dialog(QWidget *parent, const Title &title, double current_time);

} // namespace fxm::image_export
