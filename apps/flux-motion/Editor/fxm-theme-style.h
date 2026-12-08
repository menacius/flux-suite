#pragma once

/* Flux Motion's colour tokens for private, inline style sheets. Header-only so
 * code shared with the OBS dock can use it without the Editor theme. */

#include "flux-theme-tokens.h"

/* Substitutes @muted, @border, @accent, @error_text, ... in a style sheet. */
inline QString fxm_themed(const QString &style)
{
    return flux::theme::apply_workspace_tokens(style, flux::theme::kMotionAccent);
}

/* One token as a colour, e.g. fxm_theme_color("@accent_bright"). */
inline QColor fxm_theme_color(const char *token)
{
    return flux::theme::workspace_color(token, flux::theme::kMotionAccent);
}
