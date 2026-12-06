#pragma once
#include <filesystem>
#include <regex>
#include <string>

namespace fxm::test {

/* Development Version 409: the standalone executable intentionally hosts libobs
 * so its canvas executes the production OBS compositor. Keep this bridge
 * narrow; every other Editor file stays backend-neutral. */
inline bool standalone_obs_bridge(const std::filesystem::path &path)
{
    const std::string filename = path.filename().string();
    return filename == "main.cpp" ||
           filename == "standalone-obs-graphics-runtime.cpp" ||
           filename == "standalone-obs-graphics-runtime.h";
}

/* The Editor's own dock style helpers share the obs_ prefix without being
 * libobs symbols. */
inline std::string without_editor_style_helpers(const std::string &text)
{
    static const std::regex helpers(
        R"(\bobs_(?:shade|border_color|hover_border_color|dock_toolbar_style|panel_style)\b)");
    static const std::regex header(R"("obs-dock-style\.h")");
    return std::regex_replace(
        std::regex_replace(text, helpers, "style_helper"), header,
        "\"dock-style.h\"");
}

} // namespace fxm::test
