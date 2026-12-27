#pragma once

#include "layer-model.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/* Meshes of 3D Object layers.
 *
 * Every mesh is built in a unit box, [-0.5, 0.5] on each axis, in title space:
 * X to the right, Y down and Z away from the default camera. The renderer
 * stretches the unit box over the layer box (width, height) and the Z size
 * (geometry_extrusion_depth). UVs are texture coordinates with V running
 * down, so (0, 0) is the top left of the layer's fill. */
namespace fxm::object3d {

struct Vertex {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float nx = 0.0f, ny = 0.0f, nz = -1.0f; /* outward unit normal */
    float u = 0.0f, v = 0.0f;
};

/* A run of triangles that share one material of the model. */
struct MeshPart {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    int material = -1; /* index into ModelInfo::materials; -1 none */
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; /* every three are one triangle */
    /* OBJ models: the triangles grouped by material, in index order. */
    std::vector<MeshPart> parts;
};

/* One material of an MTL library. Maps are absolute paths of files that
 * exist; a has_ flag says the value was in the file. */
struct ModelMaterial {
    bool has_material = false;
    std::string material_name;
    bool has_diffuse_color = false;          /* Kd */
    std::uint32_t diffuse_color = 0xFFFFFFFFu; /* ARGB */
    /* Chosen in Flux: sRGB, and it tints the map. A file's is linear. */
    bool diffuse_edited = false;
    std::string diffuse_map;                 /* map_Kd */
    bool has_specular = false;               /* Ks, as Specular 0-1 */
    double specular = 0.5;
    std::string specular_map;                /* map_Ks */
    bool has_roughness = false;              /* Pr, or from Ns */
    double roughness = 0.5;
    std::string roughness_map;               /* map_Pr */
    bool has_metallic = false;               /* Pm */
    double metallic = 0.0;
    std::string metallic_map;                /* map_Pm */
    std::string normal_map;                  /* norm, map_Bump, bump */
    double normal_strength = 1.0;            /* their -bm */
    bool has_emission = false;               /* Ke, not black */
    std::uint32_t emission_color = 0xFFFFFFFFu; /* ARGB */
    bool emission_color_edited = false;      /* sRGB, as diffuse_edited */
    bool srgb_colors = false;                /* the file's are sRGB: Blender scenes */
    double emission_strength = 1.0;          /* times the colour; a file's
                                              * counts in ray tracing only */
    bool emission_strength_edited = false;
    std::string emission_map;                /* map_Ke */
    bool emission_scene = false;             /* Layer::material_emissive_scene */
    bool has_alpha = false;                  /* d, or 1 - Tr */
    double alpha = 1.0;
    bool has_ior = false;                    /* Ni */
    double ior = 1.5;
};

/* Surface information read from an OBJ file and its MTL library, or from a
 * Blender scene. The material fields it inherits are those of the first
 * material found. */
struct ModelInfo : ModelMaterial {
    bool loaded = false;
    std::string error;
    /* Size of the model before it is fitted to the unit box, in title axes
     * (X right, Y down, Z away from the camera). */
    double size_x = 1.0, size_y = 1.0, size_z = 1.0;
    /* Centre of its bounding box, in the same axes and units. */
    double center_x = 0.0, center_y = 0.0, center_z = 0.0;
    std::size_t triangle_count = 0;
    bool has_uvs = false;
    bool has_normals = false;
    /* Every material the faces use, in the order of first use; MeshPart
     * indexes into it. */
    std::vector<ModelMaterial> materials;
    /* File names of textures a Blender scene names but that are missing. */
    std::vector<std::string> missing_textures;
};

/* Puts the user's changes over a material of a model file. */
void apply_material_edit(ModelMaterial &material, const ObjectMaterialEdit &edit);

/* The colour as the pickers show it: a file's linear one in sRGB. */
std::uint32_t shown_color(std::uint32_t argb, bool edited);

/* The changes to the material of this name; null when there are none. */
const ObjectMaterialEdit *find_material_edit(const Layer &layer, const std::string &name);

/* A surface that shows a live scene. It is one of the graphic's scene masks to
 * whoever shows it: `id` is unique among them. */
struct SceneSurface {
    std::string id;
    std::string name;     /* for the user */
    std::string layer_id;
    std::string material; /* of the model; empty: the layer's own */
};

/* Those of a layer. Safe on any thread; may read the model file. */
std::vector<SceneSurface> scene_surfaces(const Layer &layer);

/* A Custom model whose file brings its own materials. They are drawn instead
 * of the layer's, with Layer::object3d_material_edits over them. */
bool layer_uses_model_materials(const Layer &layer);

/* Lowest alpha among the model's materials (1 when it has none). */
double model_min_alpha(const Layer &layer);

/* Largest side of a Custom model's layer box at 100 % scale, in pixels. */
constexpr double kModelBaseSize = 100.0;

/* Gives a Custom model layer its fixed box: the model's proportions with the
 * largest side kModelBaseSize, and the matching Z size. Transform > Scale is
 * then the only thing that sizes it. */
void apply_model_base_size(Layer &layer, const ModelInfo &info);

/* Copies the model's material (colour, maps, PBR values, alpha, IOR) to the
 * layer. Only what the MTL file names is changed. */
void apply_model_material(Layer &layer, const ModelInfo &info);

/* Z size of a 3D Object layer's mesh for a layer box. A Custom model keeps
 * its own proportions and a curved screen is as deep as its curve; other
 * primitives use the stored depth. */
double layer_mesh_depth(const Layer &layer, double box_width,
                        double box_height, double stored_depth);

/* Shading, as Layer::material_shade_type: 0 smooth, 1 smooth except at sharp
 * edges, 2 flat facets. crease_degrees is the sharp-edge limit for 1. */
Mesh build_primitive(Object3DPrimitive primitive, int segments,
                     double torus_thickness_percent, int axis, int shade,
                     double crease_degrees, double arc_degrees = 90.0);

/* Depth of a curved screen over its width. */
double curved_screen_depth(double arc_degrees);

/* Reads a model file (cached by path, object, size and modification time):
 * a Wavefront OBJ, or a Blender scene (.blend) of which `object` names the
 * objects to read (separated by line breaks), or with an empty name every
 * object the scene renders.
 * OBJ files are Y up with the front facing +Z, Blender scenes Z up with the
 * front facing -Y; the result faces the camera either way. The model's own
 * UVs are kept; a model saved without UVs gets a box projection. Faces
 * without normals are shaded as `shade` asks. Safe on any thread. */
std::shared_ptr<const Mesh> load_obj_mesh(const std::string &path, int shade,
                                          double crease_degrees,
                                          ModelInfo *info = nullptr,
                                          const std::string &object = {});

/* Reads only what the editor shows about a model. */
ModelInfo read_model_info(const std::string &path, const std::string &object = {});

/* The same for a Custom layer's model and scene object, with the layer's
 * changes in `materials`. */
ModelInfo read_layer_model_info(const Layer &layer);

/* A mesh object a model file offers (Blender scenes). */
struct ModelObject {
    std::string name;
    std::size_t triangle_count = 0;
    bool hidden_in_render = false; /* not part of the whole scene */
};

/* True when the file holds a scene whose objects can be chosen. */
bool model_has_objects(const std::string &path);

/* The mesh objects of a Blender scene, by name; empty for OBJ files. */
std::vector<ModelObject> list_model_objects(const std::string &path,
                                            std::string *error = nullptr);

/* The unit mesh of a 3D Object layer, cached. Null when a Custom layer has no
 * readable model. `key` receives a stable text naming the mesh. */
std::shared_ptr<const Mesh> layer_unit_mesh(const Layer &layer,
                                            std::string *key = nullptr);

/* Display name of a primitive (English, for layer names). */
const char *primitive_name(Object3DPrimitive primitive);

} // namespace fxm::object3d
