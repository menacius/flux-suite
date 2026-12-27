#pragma once

/* Colour tokens shared by every Flux application.
 *
 * Two neutral scales exist:
 *   - the workspace scale (@window, @border, ...) used by the Flux Motion editor
 *     and Flux Encoder chrome;
 *   - the launcher scale (@l_base, @l_panel, ...) used by the Flux Motion welcome
 *     screen and the Flux Suite installer.
 * Each application brings its own accent family on top of the workspace scale.
 *
 * Style sheets name tokens with an @ prefix; apply_workspace_tokens() and
 * apply_launcher_tokens() substitute the values. */

#include <QColor>
#include <QLatin1String>
#include <QPalette>
#include <QString>

#include <algorithm>
#include <cstring>
#include <vector>

namespace flux::theme {

struct Token {
    const char *name;
    const char *value;
};

/* Neutral workspace shared by the editor and the encoder. */
inline constexpr Token kWorkspace[] = {
    {"@gutter", "#121214"},       {"@input", "#17171a"},
    {"@input_alt", "#1b1b1f"},    {"@window", "#1e1e21"},
    {"@raised", "#29292e"},       {"@button", "#2a2a2f"},
    {"@hover", "#35353c"},        {"@border", "#303036"},
    {"@border_strong", "#46464e"}, {"@scroll_hover", "#62626c"},
    {"@disabled", "#6c6c74"},     {"@placeholder", "#82828b"},
    {"@muted", "#92929b"},        {"@text", "#d8d8dd"},
    {"@bright", "#f2f2f5"},
    /* Status colours. */
    {"@error_text", "#ff8a8a"},   {"@warning_text", "#d6a94d"},
    {"@success_text", "#55b87a"},
    {"@danger", "#b42318"},       {"@danger_hover", "#d92d20"},
    {"@danger_pressed", "#912018"}, {"@danger_border", "#7a271a"},
    {"@danger_disabled", "#7f1d1d"},
    /* Mixed values across a multi-selection, and data-bound fields. */
    {"@mixed", "#f2c94c"},        {"@mixed_border", "#8a7635"},
    {"@bound", "#f0a000"},
};

/* An application's accent, layered over the workspace scale. */
struct Accent {
    const char *accent;         /* focus, active tool, primary action */
    const char *accent_hover;
    const char *accent_pressed;
    const char *accent_text;    /* accent-coloured text on dark chrome */
    const char *accent_bright;  /* links and brand marks */
    const char *selection;      /* selected rows and checked buttons */
    const char *selection_dim;  /* the same, disabled */
};

inline constexpr Accent kMotionAccent{
    "#7838f5", "#8a52f7", "#6229d6", "#b99cff", "#9a6bff", "#43307a", "#3c305c",
};

inline constexpr Accent kEncoderAccent{
    "#2f8f63", "#38a374", "#277a54", "#7fd8a9", "#4fc08a", "#1f5a41", "#244336",
};

/* Flux Broadcaster's default theme (mirrored in its qml/Theme.qml). */
inline constexpr Accent kBroadcasterAccent{
    "#2f7df6", "#4a90ff", "#2466d1", "#9cc4ff", "#5aa2ff", "#173b6c", "#22324a",
};

/* The launcher look: warmer neutrals, a violet accent and larger radii. */
inline constexpr Token kLauncher[] = {
    {"@l_sunken", "#0d0c0f"},        {"@l_base", "#141316"},
    {"@l_chrome", "#1a191d"},        {"@l_panel", "#1d1c20"},
    {"@l_hero", "#201e25"},          {"@l_card", "#252329"},
    {"@l_raised", "#29272e"},        {"@l_border", "#2b2930"},
    {"@l_hover", "#302e35"},         {"@l_border_mid", "#343239"},
    {"@l_hover_strong", "#37333f"},  {"@l_border_strong", "#3b3840"},
    {"@l_border_button", "#403d46"}, {"@l_border_dialog", "#494550"},
    {"@l_faint", "#625e68"},         {"@l_disabled", "#77727f"},
    {"@l_dim", "#85818d"},           {"@l_subtle", "#9c97a5"},
    {"@l_muted", "#aaa6b3"},         {"@l_secondary", "#c0bcc7"},
    {"@l_soft", "#d1cdd7"},          {"@l_light", "#e7e3ec"},
    {"@l_text", "#f4f3f8"},
    {"@l_accent", "#7255f5"},        {"@l_accent_hover", "#8369f8"},
    {"@l_accent_text", "#a895ff"},   {"@l_accent_soft", "#d8d1ff"},
    {"@l_accent_border", "#554a87"}, {"@l_accent_fill", "#292633"},
    {"@l_accent_selected", "#373149"},
    {"@l_danger", "#d7445b"},        {"@l_danger_text", "#ff7188"},
    {"@l_danger_soft", "#ffd9df"},   {"@l_danger_bg", "#4a252d"},
    {"@l_danger_bg_hover", "#67303b"}, {"@l_danger_border", "#7d3544"},
    {"@l_success", "#28c797"},       {"@l_success_text", "#58d7b2"},
    {"@l_warning", "#f0c96b"},
};

namespace detail {

inline QString substitute(QString style, std::vector<Token> tokens)
{
    /* Longer names first, so a token never matches the prefix of another. */
    std::sort(tokens.begin(), tokens.end(), [](const Token &a, const Token &b) {
        return std::strlen(a.name) > std::strlen(b.name);
    });
    for (const Token &token : tokens)
        style.replace(QLatin1String(token.name), QLatin1String(token.value));
    return style;
}

inline std::vector<Token> workspace_tokens(const Accent &accent)
{
    std::vector<Token> tokens(std::begin(kWorkspace), std::end(kWorkspace));
    tokens.insert(tokens.end(), {
        {"@accent", accent.accent},
        {"@accent_hover", accent.accent_hover},
        {"@accent_pressed", accent.accent_pressed},
        {"@accent_text", accent.accent_text},
        {"@accent_bright", accent.accent_bright},
        {"@selection", accent.selection},
        {"@selection_dim", accent.selection_dim},
    });
    return tokens;
}

} // namespace detail

inline QString apply_workspace_tokens(const QString &style, const Accent &accent)
{
    return detail::substitute(style, detail::workspace_tokens(accent));
}

/* Flux Suite's own look: red accent on warm neutrals. */
inline QString apply_suite_tokens(const QString &style)
{
    std::vector<Token> tokens(std::begin(kLauncher), std::end(kLauncher));
    const Token red[] = {
        {"@l_sunken", "#0e0c0c"},        {"@l_base", "#151212"},
        {"@l_chrome", "#1b1818"},        {"@l_panel", "#1e1b1b"},
        {"@l_hero", "#251d1e"},          {"@l_card", "#282222"},
        {"@l_raised", "#2c2525"},        {"@l_border", "#2e2828"},
        {"@l_hover", "#352c2d"},         {"@l_border_mid", "#383030"},
        {"@l_hover_strong", "#3d3233"},  {"@l_border_strong", "#403737"},
        {"@l_border_button", "#463c3d"}, {"@l_border_dialog", "#504546"},
        {"@l_faint", "#675e5e"},         {"@l_disabled", "#7a7171"},
        {"@l_dim", "#8a8181"},           {"@l_subtle", "#a09797"},
        {"@l_muted", "#aea5a5"},         {"@l_secondary", "#c4bbbb"},
        {"@l_soft", "#d5cccc"},          {"@l_light", "#eae2e2"},
        {"@l_text", "#f7f3f3"},
        {"@l_accent", "#e8453a"},        {"@l_accent_hover", "#f05d52"},
        {"@l_accent_text", "#ff7a6e"},   {"@l_accent_soft", "#ffd6d1"},
        {"@l_accent_border", "#7d3a36"}, {"@l_accent_fill", "#2e2223"},
        {"@l_accent_selected", "#46292a"},
    };
    for (Token &token : tokens)
        for (const Token &replacement : red)
            if (std::strcmp(token.name, replacement.name) == 0) token.value = replacement.value;
    return detail::substitute(style, std::move(tokens));
}

inline QString apply_launcher_tokens(const QString &style)
{
    return detail::substitute(style, std::vector<Token>(std::begin(kLauncher), std::end(kLauncher)));
}

/* One workspace token as a colour, e.g. workspace_color("@muted", kMotionAccent). */
inline QColor workspace_color(const char *name, const Accent &accent)
{
    for (const Token &token : detail::workspace_tokens(accent))
        if (std::strcmp(token.name, name) == 0)
            return QColor(QLatin1String(token.value));
    return {};
}

inline QColor launcher_color(const char *name)
{
    for (const Token &token : kLauncher)
        if (std::strcmp(token.name, name) == 0)
            return QColor(QLatin1String(token.value));
    return {};
}

inline QPalette workspace_palette(const Accent &accent)
{
    const auto c = [&accent](const char *name) { return workspace_color(name, accent); };
    QPalette palette;
    palette.setColor(QPalette::Window, c("@window"));
    palette.setColor(QPalette::WindowText, c("@text"));
    palette.setColor(QPalette::Base, c("@input"));
    palette.setColor(QPalette::AlternateBase, c("@input_alt"));
    palette.setColor(QPalette::ToolTipBase, c("@raised"));
    palette.setColor(QPalette::ToolTipText, c("@bright"));
    palette.setColor(QPalette::Text, c("@text"));
    palette.setColor(QPalette::Button, c("@button"));
    palette.setColor(QPalette::ButtonText, c("@text"));
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Link, c("@accent_bright"));
    palette.setColor(QPalette::Highlight, c("@accent"));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Light, QColor(0x45, 0x45, 0x4c));
    palette.setColor(QPalette::Midlight, QColor(0x38, 0x38, 0x3f));
    palette.setColor(QPalette::Mid, QColor(0x37, 0x37, 0x3d));
    palette.setColor(QPalette::Dark, c("@gutter"));
    palette.setColor(QPalette::Shadow, QColor(0x0a, 0x0a, 0x0b));
    palette.setColor(QPalette::PlaceholderText, c("@placeholder"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, c("@disabled"));
    palette.setColor(QPalette::Disabled, QPalette::Text, c("@disabled"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, c("@disabled"));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, c("@selection_dim"));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(0xa0, 0xa0, 0xa8));
    return palette;
}

} // namespace flux::theme
