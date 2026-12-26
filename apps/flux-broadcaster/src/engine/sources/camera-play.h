#pragma once

/* How the cameras of a virtual set are played, as a source's settings keep it:
 * "cam.<camera>.<field>" for each camera, with the fields
 *   mode     "" (at rest, or a graphic's own timeline), "once", "loop", "bounce"
 *   reverse  "1": from its end to its start
 *   speed    percent
 *   auto     "0": does not start by itself as it comes into the program
 *   right, up, forward (metres), pan, tilt (degrees), zoom, blur (percent),
 *   focus (metres): the operator's adjustment (render::CameraAdjust)
 *
 * Where a camera is in its move is not a setting: that is a CameraClock on
 * the engine's clock, which the interface starts, stops and turns around. */

#include "source.h"

#include "flux-render/camera-motion.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace flux::broadcaster::engine {

struct CameraPlay {
    std::string mode;
    bool reverse = false;
    double speed = 1.0;
    bool automatic = true;
    render::CameraAdjust adjust;
};

/* The adjustment's fields: what they go from and to, and what they are when
 * nobody changed them. Everyone who offers them (the interface, automations,
 * the remote control) reads this. */
struct CameraField {
    const char *id;
    double from, to, base, step;
};
inline constexpr CameraField kCameraFields[] = {
    {"right", -3, 3, 0, 0.05}, {"up", -2, 2, 0, 0.05},      {"forward", -3, 3, 0, 0.05},
    {"pan", -45, 45, 0, 0.5},  {"tilt", -30, 30, 0, 0.5},   {"zoom", 50, 300, 100, 5},
    {"blur", 0, 400, 100, 10}, {"focus", -4, 8, 0, 0.1},
};
inline const CameraField *camera_field(const std::string &id)
{
    for (const CameraField &field : kCameraFields)
        if (id == field.id)
            return &field;
    return nullptr;
}

inline std::string camera_key(const std::string &camera, const std::string &field)
{
    return "cam." + camera + "." + field;
}

inline double camera_value(const SourceSettings &settings, const std::string &camera, const CameraField &field)
{
    const auto found = settings.find(camera_key(camera, field.id));
    if (found == settings.end() || found->second.empty())
        return field.base;
    return std::clamp(std::atof(found->second.c_str()), field.from, field.to);
}

inline CameraPlay camera_play(const SourceSettings &settings, const std::string &camera)
{
    const auto text = [&](const char *field, const char *fallback) {
        const auto found = settings.find(camera_key(camera, field));
        return found == settings.end() ? std::string(fallback) : found->second;
    };
    const auto value = [&](const char *field) { return float(camera_value(settings, camera, *camera_field(field))); };
    CameraPlay play;
    play.mode = text("mode", "");
    play.reverse = text("reverse", "0") == "1";
    play.speed = std::clamp(std::atof(text("speed", "100").c_str()), 10.0, 400.0) / 100.0;
    play.automatic = text("auto", "1") != "0";
    play.adjust = {value("right"),       value("up"),   value("forward"),     value("pan"), value("tilt"),
                   value("zoom") / 100.0f, value("blur") / 100.0f, value("focus")};
    return play;
}

inline render::CameraClock::Mode camera_mode(const std::string &mode)
{
    return mode == "loop"     ? render::CameraClock::Mode::Loop
           : mode == "bounce" ? render::CameraClock::Mode::Bounce
                              : render::CameraClock::Mode::Once;
}

} // namespace flux::broadcaster::engine
