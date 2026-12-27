#pragma once

#include "object3d-mesh.h"

#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/* Reads Blender scenes (.blend) for Custom 3D models, without Blender.
 *
 * The file is read through its own DNA (the struct layout every .blend file
 * carries), so files from Blender 2.63 up to the 5.x series load, plain or
 * compressed (gzip or zstd). Mesh and text objects are read, with their
 * Mirror, Array, Solidify and Subdivision Surface modifiers applied; other
 * modifiers, curves and instanced collections are left out. Materials are
 * worked out from each material's shader nodes (or its viewport colour
 * without nodes), and lights and cameras can be listed for the title. */
namespace fxm::object3d::blend {

/* True when the path names a .blend file (by its extension). */
bool is_blend_path(const std::string &path);

struct SceneObject {
    std::string name;            /* object name, without Blender's "OB" */
    std::size_t triangle_count = 0; /* before modifiers */
    bool hidden_in_render = false;  /* left out of the whole scene */
    bool is_text = false;
    std::string skipped_modifiers; /* names of those not applied */
};

/* Positions and directions are in title axes (X right, Y down, Z away from
 * the camera), in Blender units. */
struct SceneLight {
    enum class Kind { Point, Sun, Spot, Area };
    std::string name;
    Kind kind = Kind::Point;
    std::uint32_t color = 0xFFFFFFFFu; /* ARGB */
    double energy = 0.0; /* watts; W/m2 for a sun */
    std::array<double, 3> position {};
    std::array<double, 3> direction {0, 0, 1};
    double spot_angle = 45.0; /* degrees, the whole cone */
    double spot_blend = 0.15;
    double radius = 0.0;
    bool hidden_in_render = false;
};

struct SceneCamera {
    std::string name;
    bool orthographic = false;
    std::array<double, 3> position {};
    std::array<double, 3> forward {0, 0, 1};
    std::array<double, 3> up {0, -1, 0};
    double lens = 50.0, sensor_width = 36.0, sensor_height = 24.0;
    int sensor_fit = 0; /* 0 auto, 1 horizontal, 2 vertical */
    double ortho_scale = 6.0;
    double shift_x = 0.0, shift_y = 0.0; /* lens shift, of the fitted side */
    double clip_start = 0.1, clip_end = 1000.0;
    bool active = false; /* the scene's render camera */
    bool hidden_in_render = false;
};

struct SceneListing {
    std::vector<SceneObject> objects; /* mesh and text objects, by name */
    std::vector<SceneLight> lights;
    std::vector<SceneCamera> cameras;
    int render_width = 1920, render_height = 1080;
    std::string error; /* set when the file cannot be read */
};

/* What a scene offers, for choosing from. */
SceneListing list_objects(const QString &path);

/* Geometry gathered from a scene, in title axes (X right, Y down, Z away
 * from the camera), every object placed by its world transform. */
struct Geometry {
    struct Corner {
        int position = -1;
        int uv = -1;     /* -1: no UVs */
        int normal = -1;
    };
    std::vector<std::array<double, 3>> positions;
    std::vector<std::array<double, 2>> uvs;     /* V up, as Blender has it */
    std::vector<std::array<double, 3>> normals; /* unit, title axes */
    std::vector<Corner> corners;                /* three per triangle */
    std::vector<int> triangle_material;         /* into materials; -1 none */
    std::vector<ModelMaterial> materials;
    std::vector<std::string> missing_textures;  /* file names */
    std::string error;                          /* empty on success */
};

/* The images and fonts the scene reads from other files: the file name it
 * also looks for in "textures" beside it, and the file found. */
std::vector<std::pair<QString, QString>> external_files(const QString &path);

/* Reads the named objects (names separated by line breaks), or with an
 * empty string every mesh and text object the scene renders. Gives up past
 * max_triangles. */
Geometry read_geometry(const QString &path, const std::string &object_names,
                       std::size_t max_triangles);

} // namespace fxm::object3d::blend
