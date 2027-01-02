#pragma once

/* Version values come from the VERSION.txt of the component being built (the
 * Editor or the OBS plugin) through the generated flux-version.h. */
#include "flux-version.h"

#define FXM_BUILD_DISPLAY FXM_VERSION_LABEL
#define FXM_FULL_VERSION_DISPLAY FXM_VERSION_LABEL
/* Window titlebars and status bars. FXM_DEVELOPMENT_VERSION is for project
 * files and packages; it is not shown. */
#define FXM_TITLEBAR_DISPLAY FXM_VERSION_LABEL
