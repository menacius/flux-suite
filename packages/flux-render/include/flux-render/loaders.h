#pragma once

#include "flux-render/scene.h"

#include <filesystem>

namespace flux::render {

/* Reads an image file (anything WIC decodes) into Scene::images and returns
 * its index; the same file read the same way is read once. -1 on failure. */
int load_image(Scene &scene, const std::filesystem::path &file, bool srgb);

/* Box-filtered smaller levels, in linear light for colour images. load_image
 * makes them, so that a scene loaded on a worker thread costs the render thread
 * only the upload. */
void build_mips(Image &image);

/* Adds a Wavefront OBJ with its MTL materials, one mesh per material, turned
 * `yawDegrees` around Y and then moved to `position`. Throws std::runtime_error
 * when the file cannot be read. */
void load_obj(Scene &scene, const std::filesystem::path &file, Float3 position, float yawDegrees = 0.0f);

/* A rectangle of two triangles with the given corner and edges; its front is
 * cross(edgeU, edgeV). uvScale repeats the material's textures. */
void add_quad(Scene &scene, Float3 origin, Float3 edgeU, Float3 edgeV, int material, Float2 uvScale = {1, 1});

/* Writes 8-bit RGBA pixels as a PNG file. */
bool save_png(const std::filesystem::path &file, std::uint32_t width, std::uint32_t height,
              const std::uint8_t *rgba);

} // namespace flux::render
