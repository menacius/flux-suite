#pragma once

/* A camera's own clock and the operator's adjustment of it, shared by whoever
 * plays a virtual set's cameras: Flux Broadcaster (which starts, stops and
 * turns them around), its Virtual Set source and the Graphics renderer. A
 * clock is data, not a running timer: anyone who has it knows where the
 * camera is at any time, so every picture of a camera agrees.
 *
 * Plain data and arithmetic; no dependencies but scene.h. */

#include "flux-render/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace flux::render {

struct CameraClock {
    enum class Mode : int { Once = 0, Loop = 1, Bounce = 2 };
    bool set = false;       /* false: the camera is not played by a clock */
    Mode mode = Mode::Once;
    double start = 0;       /* seconds on the host's clock when it was at `from` */
    double from = 0;        /* 0..length */
    double rate = 0;        /* seconds of the move per second; negative: backwards; 0: held */
    double length = 0;      /* of the move */

    bool operator==(const CameraClock &o) const /* spelled out: Graphics is C++17 */
    {
        return set == o.set && mode == o.mode && start == o.start && from == o.from && rate == o.rate &&
               length == o.length;
    }

    /* Where in the move it is at `now`; for Bounce also which way it goes. */
    double position(double now, bool *backwards = nullptr) const
    {
        const double gone = std::max(0.0, now - start) * rate;
        if (backwards)
            *backwards = rate < 0;
        if (length <= 0)
            return 0;
        switch (mode) {
        case Mode::Loop: {
            if (rate == 0)
                return std::clamp(from, 0.0, length);
            const double at = std::fmod(from + gone, length);
            return at < 0 ? at + length : at;
        }
        case Mode::Bounce: {
            /* Out and back is one round of twice the length. */
            const double round = 2 * length;
            const double at = std::fmod((rate < 0 ? round - from : from) + std::fabs(gone), round);
            if (backwards)
                *backwards = at > length || (rate < 0 && at == length);
            return at <= length ? at : round - at;
        }
        default:
            return std::clamp(from + gone, 0.0, length);
        }
    }

    /* A move that plays once is over at the end it runs to. */
    bool ended(double now) const
    {
        if (!set || mode != Mode::Once || rate == 0)
            return false;
        const double at = position(now);
        return rate > 0 ? at >= length : at <= 0;
    }
    bool playing(double now) const { return set && rate != 0 && length > 0 && !ended(now); }
};

/* What the operator changes on a camera, on top of where it is. */
struct CameraAdjust {
    float right = 0, up = 0, forward = 0; /* metres, as the camera faces */
    float pan = 0, tilt = 0;              /* degrees: to the right, up */
    float zoom = 1;                       /* 2: twice as close */
    float blur = 1;                       /* of the lens: 0 all sharp, 1 the camera's own */
    float focus = 0;                      /* metres beyond (or before) what it is on */

    bool operator==(const CameraAdjust &o) const
    {
        return right == o.right && up == o.up && forward == o.forward && pan == o.pan && tilt == o.tilt &&
               zoom == o.zoom && blur == o.blur && focus == o.focus;
    }
};

/* The adjusted camera. Its focus distance is set when the lens has any blur. */
inline Camera adjusted(const Camera &camera, const CameraAdjust &by)
{
    const auto length = [](Float3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
    Float3 ahead{camera.target.x - camera.eye.x, camera.target.y - camera.eye.y, camera.target.z - camera.eye.z};
    const float reach = std::max(0.01f, length(ahead));
    /* Yaw 0 looks along -Z; to the right is towards +X. */
    float yaw = std::atan2(ahead.x, -ahead.z);
    float pitch = std::asin(std::clamp(ahead.y / reach, -1.0f, 1.0f));
    const Float3 forward{ahead.x / reach, ahead.y / reach, ahead.z / reach};
    const Float3 right{std::cos(yaw), 0, std::sin(yaw)};
    /* Up stays up: a pedestal, not a tilted slide. */
    Camera out = camera;
    out.eye = {camera.eye.x + right.x * by.right + forward.x * by.forward,
               camera.eye.y + by.up + forward.y * by.forward,
               camera.eye.z + right.z * by.right + forward.z * by.forward};
    constexpr float kRadians = 3.14159265f / 180.0f;
    yaw += by.pan * kRadians;
    pitch = std::clamp(pitch + by.tilt * kRadians, -1.5f, 1.5f);
    out.target = {out.eye.x + std::sin(yaw) * std::cos(pitch) * reach, out.eye.y + std::sin(pitch) * reach,
                  out.eye.z - std::cos(yaw) * std::cos(pitch) * reach};
    out.verticalFovDegrees = std::clamp(
        2.0f * std::atan(std::tan(camera.verticalFovDegrees * 0.5f * kRadians) / std::max(0.05f, by.zoom)) / kRadians,
        1.0f, 150.0f);
    out.aperture = camera.aperture * std::max(0.0f, by.blur);
    /* What it was on is nearer once the camera moved towards it. */
    const float on = camera.focusDistance > 0 ? camera.focusDistance : reach;
    out.focusDistance = std::max(0.1f, on - by.forward + by.focus);
    return out;
}

} // namespace flux::render
