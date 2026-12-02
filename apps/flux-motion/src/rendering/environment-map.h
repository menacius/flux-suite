#pragma once

#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

namespace fxm::environment {

/* CPU-side image-based-lighting data for one equirectangular environment map.
 * Every texel is RGBA, 16-bit half float, linear light. Direction convention
 * (world space, +y down, +z away from the camera):
 *   u = atan2(x, z) / 2pi + 0.5      v = acos(-y) / pi
 * The shader in gpu-effects-transitions.inc must use the same mapping. */
struct EnvironmentImage {
    struct Level {
        int width = 0;
        int height = 0;
        std::vector<std::uint16_t> texels; /* width * height * 4 */
    };
    /* Mip chain of the radiance map; level 0 is the largest. Roughness picks a
     * level, so blurrier levels stand in for prefiltered glossy reflections. */
    std::vector<Level> radiance;
    /* Cosine-convolved diffuse irradiance, already divided by pi so a uniform
     * environment of radiance 1 yields 1. */
    Level irradiance;
};

/* Reads Radiance .hdr (RGBE) files and any format Qt can decode. The longest
 * edge is capped, so a 16k panorama does not exhaust video memory. Returns
 * null and fills `error` on failure. */
std::shared_ptr<EnvironmentImage> load_environment_image(
    const QString &path, QString *error);

} // namespace fxm::environment
