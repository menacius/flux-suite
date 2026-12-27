#pragma once

/* The built-in virtual sets: Flux Motion's models and textures
 * (data/virtual-sets), laid out and lit for Flux Render. */

#include "flux-render/scene.h"

#include <filesystem>
#include <string>
#include <vector>

namespace flux::render {

/* Where a camera is `time` seconds into its move. */
struct CameraKey {
    double time = 0;
    Camera camera;
};

struct CameraPreset {
    std::string id;
    std::string name;
    Camera camera; /* at rest */
    std::vector<CameraKey> move; /* its own animation, if it has one; from time 0 */

    double moveSeconds() const { return move.empty() ? 0.0 : move.back().time; }
};

/* The camera `time` seconds into its move, eased between the keys. */
Camera camera_at(const CameraPreset &preset, double time);

/* A place in the set for a live picture: a presenter or a screen. The picture
 * is a 16:9 frame whose bottom edge is centred on `bottomCenter`. */
struct PictureSlot {
    std::string id;
    std::string name;
    Float3 bottomCenter;
    float height = 1.2f;    /* of the frame, metres */
    bool presenter = true;  /* a person: keeps its width at an angle, casts a shadow */
    float yawDegrees = 0;   /* as Card's */
    /* Not empty: the picture is on this material's surfaces, `width` by `height`
     * metres along them, and fills them. */
    std::string surface = {};
    float width = 0;
};

/* How a picture of this shape lies on such a place: it fills it, its middle in
 * the middle, `size` times as large, `x` and `y` (up) metres from there. */
void lay_on(Card &card, const PictureSlot &slot, float pictureAspect, float size, float x, float y);

/* The colour of the set's light on a person at `position` facing +Z, of
 * luminance 1: the lamps in front, and a share of the room and back lamps. */
Float3 light_tint(const Scene &scene, Float3 position);

struct SetInfo {
    std::string id;
    std::string name;
    std::vector<CameraPreset> cameras; /* the first is the wide shot */
    std::vector<PictureSlot> places;
};

const std::vector<SetInfo> &builtin_sets();

/* Loads a set from the virtual-sets folder (models, textures). Safe on a
 * worker thread. Throws std::runtime_error. */
Scene load_set(const std::string &id, const std::filesystem::path &assets);

} // namespace flux::render
