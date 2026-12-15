#pragma once

#include <cstdint>
#include <string>
#include <vector>

/* Ambient occlusion baked into the geometry of one layer. Every triangle of
 * the solid owns a small tile of the atlas; the tile layout follows from the
 * mesh itself (see baked-ao.h), so only the texels and the mesh signature are
 * stored. The data is used only while the freshly built mesh still has the
 * same signature. */
struct BakedAmbientOcclusion {
    int width = 0;
    int height = 0;
    /* One 8-bit visibility value per texel; 255 is unoccluded. */
    std::vector<std::uint8_t> texels;
    /* Hash of the mesh the atlas belongs to. */
    std::string signature;
    /* Occlusion distance, in layer units, used for the bake. */
    double radius = 0.0;

    bool valid() const
    {
        return width > 0 && height > 0 && !signature.empty() &&
               texels.size() == static_cast<std::size_t>(width) * height;
    }
};
