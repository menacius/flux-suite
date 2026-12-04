#pragma once

/* Version values come from the VERSION.txt of the component being built (the
 * Editor or the OBS plugin) through the generated flux-version.h. */
#include "flux-version.h"

#define FXM_DEVELOPMENT_DISPLAY "Development Version " FXM_DEVELOPMENT_VERSION
#define FXM_BUILD_DISPLAY FXM_VERSION_LABEL
#define FXM_FULL_VERSION_DISPLAY FXM_VERSION_LABEL
/* Window titlebar: shows the delivery identifier so every build can be told
 * apart at a glance. */
#define FXM_TITLEBAR_DISPLAY FXM_VERSION_LABEL " (" FXM_DEVELOPMENT_DISPLAY ")"
