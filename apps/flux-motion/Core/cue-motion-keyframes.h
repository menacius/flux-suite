/* Reads the moving spans of every "keyframes" track in a serialized layer, so a
 * new animatable property is covered without being listed anywhere. */
#pragma once

#include "cue-motion-window.h"

#include <nlohmann/json.hpp>

#include <cmath>

namespace fxm::cue_motion {

/* Whether the property changes between two neighbouring keyframes. Equal values
 * still move along a curved path or with an authored velocity. */
inline bool segment_moves(const nlohmann::json &a, const nlohmann::json &b)
{
    if (a.value("value", nlohmann::json()) != b.value("value", nlohmann::json()))
        return true;
    for (const nlohmann::json *key : {&a, &b}) {
        for (const char *name : {"spatial_in_tangent", "spatial_out_tangent"}) {
            const auto tangent = key->find(name);
            if (tangent == key->end() || !tangent->is_object())
                continue;
            for (const auto &axis : *tangent)
                if (axis.is_number() && std::abs(axis.get<double>()) > kEpsilon)
                    return true;
        }
        if (!key->value("temporal_velocity_explicit", false))
            continue;
        for (const char *name : {"temporal_in_speed", "temporal_out_speed"})
            if (std::abs(key->value(name, 0.0)) > kEpsilon)
                return true;
    }
    return false;
}

/* `origin` is the title time keyframe times count from; `begin`/`end` are the
 * layer's own edges, outside which its motion cannot be seen. */
inline void include_keyframes(Window &window, const nlohmann::json &node,
                              double origin, double begin, double end)
{
    if (node.is_array()) {
        for (const auto &item : node)
            include_keyframes(window, item, origin, begin, end);
        return;
    }
    if (!node.is_object())
        return;
    /* Text animators shift their keyframes inside the layer. */
    origin += node.value("local_time_offset", 0.0);
    for (const auto &member : node.items()) {
        const nlohmann::json &value = member.value();
        if (member.key() != "keyframes" || !value.is_array()) {
            include_keyframes(window, value, origin, begin, end);
            continue;
        }
        for (std::size_t i = 1; i < value.size(); ++i) {
            const nlohmann::json &a = value[i - 1];
            const nlohmann::json &b = value[i];
            if (!a.is_object() || !b.is_object() || !segment_moves(a, b))
                continue;
            const double b_time = origin + b.value("time", 0.0);
            if (!b.contains("easing")) { /* discrete: switches on the key */
                if (b_time > begin && b_time < end)
                    window.include_step(b_time);
                continue;
            }
            window.include(std::max(begin, origin + a.value("time", 0.0)),
                           std::min(end, b_time));
        }
    }
}

} // namespace fxm::cue_motion
