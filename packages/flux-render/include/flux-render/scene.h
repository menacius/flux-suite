#pragma once

/* A scene as Flux Render draws it: plain data, no Qt, libobs or D3D.
 *
 * World space is right-handed, in metres: X right, Y up, +Z towards the
 * default camera (as in an OBJ file). Colours are linear light. */

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace flux::render {

struct IesProfile; /* ies.h */

struct Float2 {
    float x = 0, y = 0;
};
struct Float3 {
    float x = 0, y = 0, z = 0;
};

struct Vertex {
    Float3 position;
    Float3 normal;
    Float2 uv; /* V runs down */
};

struct Image {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgba; /* 8 bits per channel, straight alpha */
    bool srgb = false;              /* a colour, not data */
    /* Smaller levels, each half the one before; see build_mips(). */
    std::vector<std::vector<std::uint8_t>> mips;
    /* load_image: names the file as it was read. Without pixels, the texture
     * is one the GPU has already (Scene::resident). */
    std::wstring file;
};

/* Texture indices are into Scene::images; -1 is none. */
struct Material {
    std::string name;
    Float3 baseColor{0.8f, 0.8f, 0.8f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    Float3 emission{};
    int baseColorMap = -1;
    int roughnessMap = -1;
    int metallicMap = -1;
    int normalMap = -1;
    int emissionMap = -1;
};

/* Triangles of one material, in the space of their body. */
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    int material = 0;
    int body = 0; /* into Scene::bodies */
};

/* From a body's space to the world: the rows of a 3x4 matrix. */
struct Pose {
    float row[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};

struct Light {
    Float3 position;
    Float3 color{1, 1, 1};
    float intensity = 10.0f;   /* radiant intensity: irradiance = intensity / distance^2 */
    float radius = 0.15f;      /* size of the source: softness of its shadows */
    Float3 direction{0, -1, 0};
    float coneDegrees = 180.0f; /* full angle of a spot; 180 or more: a point light */
    /* How strongly it shines each way, as measured; none: the same everywhere
     * (in the cone). `direction` is the profile's axis, `across` where its
     * horizontal angle 0 lies, at a right angle to it. */
    std::shared_ptr<const IesProfile> profile;
    Float3 across{1, 0, 0};
};

struct Camera {
    Float3 eye{0, 1.6f, 6};
    Float3 target{0, 1.2f, 0};
    float verticalFovDegrees = 40.0f;
    float aperture = 0.0f;      /* diameter of the lens opening in metres; 0: everything is sharp */
    float focusDistance = 0.0f; /* 0: on the target */
};

/* An upright rectangle showing a live picture: a keyed presenter (alpha) or a
 * screen of the set. It stands on `center`, turned `yawDegrees` around Y
 * (0 faces +Z). Its picture is set on the renderer by index. */
struct Card {
    Float3 center;
    float width = 1.0f, height = 1.0f;
    float yawDegrees = 0.0f;
    float brightness = 1.0f;
    bool castsShadow = true;
    /* Ties the picture to the set: a colour it is multiplied with (the set's
     * light), how much of the set behind bleeds over its outline, and how much
     * it darkens the surfaces it stands against. */
    Float3 tint{1, 1, 1};
    float lightWrap = 0.0f;     /* 0..1 */
    float contactShadow = 0.0f; /* 0..1 */
    /* The picture's colours are already multiplied by its alpha. */
    bool premultiplied = false;
    /* The name of materials: the picture is on their surfaces (a curved screen)
     * instead, laid by their uv, in place of their own colour and light. Of the
     * above only brightness, tint and premultiplied count then. 0..1 of the uv
     * shows `span` of the picture around its middle (above 1: dark around it),
     * moved right and down by `shift` of its size. The room is still lit by what
     * the material itself gives. */
    std::string surface;
    Float2 span{1, 1};
    Float2 shift{0, 0};
};

struct Scene {
    std::vector<Image> images;
    std::map<std::wstring, int> imageFiles; /* load_image: each file once */
    std::set<std::wstring> resident;        /* and does not read these: GpuScene::files() */
    std::vector<Material> materials;
    std::vector<Mesh> meshes;
    /* What moves on its own (Renderer::setPoses), and where it is at first.
     * What stays in its place is best in one body. Empty: one, in the world. */
    std::vector<Pose> bodies;
    std::vector<Light> lights;
    std::vector<Card> cards;
    Float3 environment{0.08f, 0.09f, 0.11f}; /* radiance of what a ray that leaves the set sees */
    float exposure = 1.0f;
};

} // namespace flux::render
