#pragma once

#ifndef PLUGIN_VERSION
#define PLUGIN_VERSION "0.8.30-alpha"
#endif

#ifndef FXM_VERSION_LABEL
#define FXM_VERSION_LABEL "2026 - v0.8.30-alpha"
#endif

// Manually assigned delivery identifier. Increment this once per delivered
// package, never per local compile.
#ifndef FXM_DEVELOPMENT_VERSION
#define FXM_DEVELOPMENT_VERSION "431"
#endif
#define FXM_DEVELOPMENT_DISPLAY "Development Version " FXM_DEVELOPMENT_VERSION
#define FXM_BUILD_DISPLAY FXM_VERSION_LABEL
#define FXM_FULL_VERSION_DISPLAY FXM_VERSION_LABEL
/* Window titlebar: shows the delivery identifier so every build can be told
 * apart at a glance. */
#define FXM_TITLEBAR_DISPLAY FXM_VERSION_LABEL " (" FXM_DEVELOPMENT_DISPLAY ")"
