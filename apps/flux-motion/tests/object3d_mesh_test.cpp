/* Meshes of 3D Object layers: primitives, OBJ models and the unit-box fit. */
#include "blend-file.h"
#include "model-package.h"
#include "object3d-mesh.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QGuiApplication>
#include <QTemporaryDir>

#include <array>
#include <cmath>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int failures = 0;

void check(bool condition, const std::string &what)
{
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
        ++failures;
    }
}

bool near(double a, double b, double tolerance = 1.0e-4)
{
    return std::abs(a - b) <= tolerance;
}

/* Structure every unit mesh must have. */
void check_unit_mesh(const fxm::object3d::Mesh &mesh, const std::string &name,
                     bool flat_axis_allowed)
{
    check(!mesh.vertices.empty() && !mesh.indices.empty(), name + ": not empty");
    check(mesh.indices.size() % 3 == 0, name + ": whole triangles");
    for (std::uint32_t index : mesh.indices)
        if (index >= mesh.vertices.size()) {
            check(false, name + ": index in range");
            break;
        }
    double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9};
    bool unit_normals = true, uv_range = true;
    for (const auto &v : mesh.vertices) {
        const double p[3] = {v.x, v.y, v.z};
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
        const double length = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        unit_normals = unit_normals && near(length, 1.0, 1.0e-3);
        uv_range = uv_range && v.u >= -1.0e-5 && v.u <= 1.0 + 1.0e-5 &&
                   v.v >= -1.0e-5 && v.v <= 1.0 + 1.0e-5;
    }
    check(unit_normals, name + ": unit normals");
    check(uv_range, name + ": UVs inside 0..1");
    int flat_axes = 0;
    for (int i = 0; i < 3; ++i) {
        if (near(hi[i] - lo[i], 0.0)) {
            ++flat_axes;
            continue;
        }
        check(near(lo[i], -0.5) && near(hi[i], 0.5),
              name + ": fills the unit box on axis " + std::to_string(i));
    }
    check(flat_axes == 0 || (flat_axis_allowed && flat_axes == 1),
          name + ": flat axes");
}

/* For a convex solid around the origin every normal points away from it. */
void check_outward(const fxm::object3d::Mesh &mesh, const std::string &name)
{
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        double cx = 0, cy = 0, cz = 0, nx = 0, ny = 0, nz = 0;
        for (int k = 0; k < 3; ++k) {
            const auto &v = mesh.vertices[mesh.indices[t + k]];
            cx += v.x; cy += v.y; cz += v.z;
            nx += v.nx; ny += v.ny; nz += v.nz;
        }
        if (cx * nx + cy * ny + cz * nz < -1.0e-4) {
            check(false, name + ": normals point outwards");
            return;
        }
    }
}

void write_file(const QString &path, const char *text)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(text);
}

} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv); /* fonts of Blender text objects */
    using fxm::object3d::build_primitive;
    using P = Object3DPrimitive;

    const std::pair<P, const char *> primitives[] = {
        {P::Cube, "cube"}, {P::Sphere, "sphere"}, {P::Cylinder, "cylinder"},
        {P::Cone, "cone"}, {P::Torus, "torus"}, {P::Pyramid, "pyramid"},
        {P::Plane, "plane"}};
    for (const auto &[primitive, name] : primitives) {
        for (int axis = 0; axis < 3; ++axis) {
            for (int shade : {1, 2}) {
                const std::string label = std::string(name) + " axis " +
                    std::to_string(axis) + " shade " + std::to_string(shade);
                const auto mesh = build_primitive(primitive, 24, 35.0, axis, shade, 30.0);
                check_unit_mesh(mesh, label, primitive == P::Plane);
                if (primitive != P::Torus && primitive != P::Plane)
                    check_outward(mesh, label);
                if (shade == 2)
                    check(mesh.vertices.size() == mesh.indices.size(),
                          label + ": flat shading splits every corner");
            }
        }
    }

    /* The height axis follows the drawing: a cylinder pulled towards the
     * camera has caps facing -Z and +Z. */
    {
        const auto mesh = build_primitive(P::Cylinder, 16, 35.0, 2, 1, 30.0);
        bool front_cap = false, back_cap = false;
        for (const auto &v : mesh.vertices) {
            front_cap = front_cap || (near(v.nz, -1.0) && near(v.z, -0.5));
            back_cap = back_cap || (near(v.nz, 1.0) && near(v.z, 0.5));
        }
        check(front_cap && back_cap, "cylinder on Z has caps facing the camera and away");
    }
    /* A plane standing on Y lies in the XZ plane and faces up (-Y). */
    {
        const auto mesh = build_primitive(P::Plane, 16, 35.0, 1, 1, 30.0);
        for (const auto &v : mesh.vertices)
            check(near(v.y, 0.0) && near(v.ny, -1.0), "plane on Y faces up");
    }
    /* A pyramid has a base and four sides, each with its own normal. */
    for (int shade : {1, 2}) {
        const auto mesh = build_primitive(P::Pyramid, 16, 35.0, 1, shade, 30.0);
        std::vector<std::array<double, 3>> normals;
        for (const auto &v : mesh.vertices) {
            bool known = false;
            for (const auto &n : normals)
                known = known || (near(n[0], v.nx, 1e-3) && near(n[1], v.ny, 1e-3) &&
                                  near(n[2], v.nz, 1e-3));
            if (!known)
                normals.push_back({v.nx, v.ny, v.nz});
        }
        check(normals.size() == 5, "pyramid shade " + std::to_string(shade) +
                                       ": five face normals, got " +
                                       std::to_string(normals.size()));
    }
    /* The front of a cube shows the fill upright: top left is UV (0, 0). */
    {
        const auto mesh = build_primitive(P::Cube, 16, 35.0, 1, 1, 30.0);
        bool found = false;
        for (const auto &v : mesh.vertices)
            if (near(v.nz, -1.0) && near(v.x, -0.5) && near(v.y, -0.5))
                found = near(v.u, 0.0) && near(v.v, 0.0);
        check(found, "cube front face UV origin at its top left");
    }

    /* OBJ: UVs of the file are kept (V flipped), negative indices, polygons,
     * faces without normals, the MTL colour and texture. */
    QTemporaryDir dir;
    check(dir.isValid(), "temporary directory");
    const QString obj = dir.filePath(QStringLiteral("μοντέλο.obj"));
    write_file(dir.filePath(QStringLiteral("model.mtl")),
               "newmtl other\nKd 0 0 0\n"
               "newmtl paint\nKd 1 0.5 0\nmap_Kd -s 1 1 1 wood.png\n"
               "Ks 0.25 0.25 0.25\nNs 250\nPm 0.75\nd 0.5\nNi 1.33\n"
               "Ke 1 0 0\nnorm -bm 2 normal.png\n"
               "newmtl after\nKd 0 1 0\nNi 2.4\n");
    write_file(dir.filePath(QStringLiteral("normal.png")), "png");
    write_file(dir.filePath(QStringLiteral("wood.png")), "png");
    write_file(obj,
               "# a 2 x 1 x 0 quad facing +Z, then a triangle behind it\n"
               "mtllib model.mtl\nusemtl paint\n"
               "v -1 -0.5 0\nv 1 -0.5 0\nv 1 0.5 0\nv -1 0.5 0\n"
               "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
               "vn 0 0 1\n"
               "f 1/1/1 2/2/1 3/3/1 4/4/1\n"
               "v 0 0 -1\n"
               "f -1 1 2\n");
    const auto info = fxm::object3d::read_model_info(obj.toStdString());
    check(info.loaded, "OBJ loads from a path with Greek letters: " + info.error);
    check(info.triangle_count == 3, "quad split into two triangles plus one");
    check(near(info.size_x, 2.0) && near(info.size_y, 1.0) && near(info.size_z, 1.0),
          "model size in title axes");
    check(info.has_uvs && info.has_normals, "UVs and normals detected");
    check(info.has_diffuse_color && info.diffuse_color == 0xFFFF8000u,
          "Kd of the used material");
    check(QFileInfo(QString::fromStdString(info.diffuse_map)).fileName() ==
              QStringLiteral("wood.png"),
          "map_Kd after its options");
    check(info.has_material && info.material_name == "paint", "used material read");
    check(info.has_specular && near(info.specular, 64.0 / 255.0), "Ks as Specular");
    check(info.has_roughness && near(info.roughness, 0.5), "Ns as roughness");
    check(info.has_metallic && near(info.metallic, 0.75), "Pm as metallic");
    check(info.has_alpha && near(info.alpha, 0.5), "d as alpha");
    check(info.has_ior && near(info.ior, 1.33), "Ni of the used material only");
    check(info.has_emission && info.emission_color == 0xFFFF0000u, "Ke as emission");
    check(QFileInfo(QString::fromStdString(info.normal_map)).fileName() ==
              QStringLiteral("normal.png") && near(info.normal_strength, 2.0),
          "norm map and its -bm strength");
    {
        Layer model;
        model.type = LayerType::Object3D;
        model.object3d_primitive = P::Custom;
        model.object3d_model_path = obj.toStdString();
        fxm::object3d::apply_model_base_size(model, info);
        check(near(model.rect_width, 100.0) && near(model.rect_height, 50.0) &&
                  near(model.geometry_extrusion_depth.static_value, 50.0),
              "model box keeps the model proportions");
        check(near(fxm::object3d::layer_mesh_depth(model, 200.0, 100.0, 7.0), 100.0),
              "model depth follows the box, not the stored depth");
        fxm::object3d::apply_model_material(model, info);
        check(near(model.material_alpha.static_value, 0.5) &&
                  near(model.material_ior.static_value, 1.33) &&
                  near(model.material_metallic.static_value, 0.75) &&
                  !model.material_diffuse_map.empty() &&
                  model.fill_color == 0xFFFFFFFFu,
              "model material copied to the layer");
    }

    fxm::object3d::ModelInfo loaded;
    const auto mesh = fxm::object3d::load_obj_mesh(obj.toStdString(), 1, 30.0, &loaded);
    check(mesh != nullptr, "OBJ mesh built");
    if (mesh) {
        check_unit_mesh(*mesh, "obj", false);
        bool front_corner = false;
        for (const auto &v : mesh->vertices) {
            /* OBJ (1, 0.5, 0) with vt (1, 1): title top right of the front,
             * V flipped to 0, normal +Z turned towards the camera. */
            if (near(v.x, 0.5) && near(v.y, -0.5) && near(v.nz, -1.0))
                front_corner = near(v.u, 1.0) && near(v.v, 0.0);
        }
        check(front_corner, "OBJ UVs kept, V flipped, front faces the camera");
    }

    /* Every material of a model is kept, with its triangles as one part. */
    {
        const QString multi = dir.filePath(QStringLiteral("multi.obj"));
        write_file(multi,
                   "mtllib model.mtl\n"
                   "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\n"
                   "usemtl after\nf 1 2 3\n"
                   "usemtl paint\nf 1 3 4\n"
                   "usemtl after\nf 1 2 5\n");
        fxm::object3d::ModelInfo multi_info;
        const auto multi_mesh =
            fxm::object3d::load_obj_mesh(multi.toStdString(), 1, 30.0, &multi_info);
        check(multi_info.materials.size() == 2 &&
                  multi_info.materials[0].material_name == "after" &&
                  multi_info.materials[1].material_name == "paint",
              "materials in order of first use");
        check(multi_info.materials.size() == 2 &&
                  near(multi_info.materials[0].ior, 2.4) &&
                  near(multi_info.materials[1].alpha, 0.5),
              "each material keeps its own values");
        check(multi_mesh && multi_mesh->parts.size() == 2, "one part per material");
        if (multi_mesh && multi_mesh->parts.size() == 2) {
            const auto &a = multi_mesh->parts[0];
            const auto &b = multi_mesh->parts[1];
            check(a.material == 0 && b.material == 1 && a.first_index == 0 &&
                      b.first_index == a.index_count &&
                      a.index_count + b.index_count == multi_mesh->indices.size() &&
                      a.index_count > b.index_count,
                  "parts cover the indices in order");
        }
        Layer multi_layer;
        multi_layer.type = LayerType::Object3D;
        multi_layer.object3d_primitive = P::Custom;
        multi_layer.object3d_model_path = multi.toStdString();
        check(fxm::object3d::layer_uses_model_materials(multi_layer),
              "model with materials locks the layer material");
        check(near(fxm::object3d::model_min_alpha(multi_layer), 0.5),
              "lowest material alpha");

        /* Changes made in Flux go over the file's values, by name. */
        const auto material = [&multi_layer](const std::string &name) {
            for (const auto &m : fxm::object3d::read_layer_model_info(multi_layer).materials)
                if (m.material_name == name)
                    return m;
            return fxm::object3d::ModelMaterial {};
        };
        const auto before = material("after");
        ObjectMaterialEdit paint;
        paint.name = "paint";
        check(paint.empty(), "an edit starts empty");
        paint.color = 0xFF804020u;
        paint.roughness = 0.25;
        paint.alpha = 0.9;
        paint.diffuse_map = "wall.png";
        ObjectMaterialEdit gone;
        gone.name = "not there";
        gone.alpha = 0.1;
        multi_layer.object3d_material_edits = {paint, gone};
        const auto edited = material("paint");
        check(edited.has_diffuse_color && edited.diffuse_edited &&
                  edited.diffuse_color == 0xFF804020u && edited.has_roughness &&
                  near(edited.roughness, 0.25) && edited.diffuse_map == "wall.png",
              "changes replace the file's values");
        check(near(material("after").ior, before.ior) && !material("after").diffuse_edited,
              "other materials stay as they are");
        check(near(fxm::object3d::model_min_alpha(multi_layer), 0.9),
              "alpha follows the changes, and not those of missing materials");
        check(near(fxm::object3d::read_model_info(multi.toStdString()).materials[1].alpha, 0.5),
              "the cached file is untouched");

        {
            Layer walls = multi_layer;
            walls.id = "m";
            walls.name = "Set";
            check(fxm::object3d::scene_surfaces(walls).empty(), "edits alone show no scene");
            walls.material_emissive_scene = true; /* the model's materials are shown, not its own */
            for (ObjectMaterialEdit &wall : walls.object3d_material_edits)
                wall.emission_scene = true;
            const auto found = fxm::object3d::scene_surfaces(walls);
            check(found.size() == 1 && found[0].material == walls.object3d_material_edits[0].name &&
                      found[0].id == "m/" + found[0].material && found[0].layer_id == "m",
                  "a model's material as a scene surface; one it lost is not");
            for (const auto &material : fxm::object3d::read_layer_model_info(walls).materials)
                check(material.emission_scene == (material.material_name == found[0].material),
                      "the scene is that material's");
            ObjectMaterialEdit only;
            only.name = "x";
            check(only.empty(), "an edit without changes is empty");
            const std::string before = only.key();
            only.emission_scene = true;
            check(!only.empty() && only.key() != before, "a scene is a change");
        }
        auto &edit = multi_layer.object3d_material_edits[0];
        const std::string key = edit.key();
        ObjectMaterialEdit &dark = multi_layer.object3d_material_edits[1];
        dark = {};
        dark.name = "after";
        dark.emission_color = 0xFF00FF00u;
        check(!material("after").has_emission, "a colour alone does not glow");
        dark.emission_strength = 2.0;
        check(material("after").has_emission && near(material("after").emission_strength, 2.0) &&
                  material("after").emission_color == 0xFF00FF00u,
              "a strength does");
        check(material("paint").has_emission, "the file's emission stays");
        edit.emission_map = "glow.png";
        edit.emission_strength = 0.0;
        check(!material("paint").has_emission && material("paint").emission_map.empty(),
              "no strength, no emission");
        edit.diffuse_map = std::string();
        check(material("paint").diffuse_map.empty(), "an empty map takes the file's away");
        check(edit.key() != key, "caches see the change");
        check(fxm::object3d::shown_color(0xFF808080u, false) == 0xFFBCBCBCu &&
                  fxm::object3d::shown_color(0xFF808080u, true) == 0xFF808080u,
              "a file's colours are linear, chosen ones sRGB");
    }

    Layer layer;
    layer.type = LayerType::Object3D;
    layer.object3d_primitive = P::Custom;
    layer.object3d_model_path = obj.toStdString();
    std::string first_key, second_key;
    const auto a = fxm::object3d::layer_unit_mesh(layer, &first_key);
    const auto b = fxm::object3d::layer_unit_mesh(layer, &second_key);
    check(a && a == b && first_key == second_key, "unit meshes are cached");
    layer.object3d_model_path = dir.filePath(QStringLiteral("missing.obj")).toStdString();
    check(!fxm::object3d::layer_unit_mesh(layer), "a missing model gives no mesh");
    check(!fxm::object3d::read_model_info(layer.object3d_model_path).error.empty(),
          "a missing model reports an error");

    /* Blender scenes. The files hold the same scene saved by several Blender
     * versions: a rotated, scaled Box with two materials, a smooth Ball
     * parented to it, a quaternion-turned Monkey in a child collection, a
     * cylinder hidden from renders, a camera and a light. Expected sizes are
     * those of Blender's own OBJ export of the same objects. */
    const QString blend_dir = QStringLiteral(FXM_TEST_BLEND_DIR);
    for (const char *name : {"scene-2.93-gzip.blend", "scene-3.6.blend",
                             "scene-4.2-zstd.blend", "scene-5.3-zstd.blend"}) {
        const std::string file = QDir(blend_dir).filePath(QString::fromLatin1(name)).toStdString();
        const std::string tag = std::string(name) + ": ";
        check(fxm::object3d::model_has_objects(file), tag + "offers objects");
        std::string error;
        const auto objects = fxm::object3d::list_model_objects(file, &error);
        check(error.empty(), tag + "lists objects " + error);
        check(objects.size() == 4, tag + "four mesh objects");
        if (objects.size() == 4) {
            check(objects[0].name == "Ball" && objects[1].name == "Box" &&
                  objects[2].name == "HiddenCyl" && objects[3].name == "Monkey",
                  tag + "objects by name");
            check(objects[0].triangle_count == 960 && objects[1].triangle_count == 12 &&
                  objects[3].triangle_count == 968, tag + "triangle counts");
            check(objects[2].hidden_in_render && !objects[1].hidden_in_render,
                  tag + "render visibility");
        }

        const auto scene = fxm::object3d::read_model_info(file);
        check(scene.loaded, tag + "whole scene loads " + scene.error);
        check(scene.triangle_count == 12 + 960 + 968, tag + "scene leaves out hidden objects");
        check(near(scene.size_x, 6.79362, 1e-3) && near(scene.size_y, 4.43214, 1e-3) &&
                  near(scene.size_z, 5.58018, 1e-3),
              tag + "objects placed by their world transforms");
        check(scene.has_uvs && scene.has_normals, tag + "UVs and normals");
        check(scene.materials.size() == 3, tag + "three materials");
        if (scene.materials.size() == 3) {
            const auto &red = scene.materials[0];
            check(red.material_name == "Red" && red.has_diffuse_color &&
                      red.diffuse_color == 0xFFE73F3Fu,
                  tag + "base colour, as sRGB");
            check(near(red.metallic, 0.8) && near(red.roughness, 0.3),
                  tag + "metallic and roughness");
            const auto &checker = scene.materials[1];
            check(checker.material_name == "Checker" &&
                      QFileInfo(QString::fromStdString(checker.diffuse_map)).fileName() ==
                          QStringLiteral("checker.png"),
                  tag + "image texture beside the scene");
            const auto &blue = scene.materials[2];
            check(blue.material_name == "PackedBlue" && !blue.diffuse_map.empty() &&
                      QFileInfo::exists(QString::fromStdString(blue.diffuse_map)),
                  tag + "packed texture written out");
            check(blue.has_emission && (blue.emission_color & 0x00FFFFFFu) == 0x0000FF00u,
                  tag + "emission");
        }

        const auto ball = fxm::object3d::read_model_info(file, "Ball");
        check(ball.loaded && ball.triangle_count == 960, tag + "one object");
        check(near(ball.size_x, 1.2, 1e-3) && near(ball.size_y, 1.2, 1e-3) &&
                  near(ball.size_z, 1.2, 1e-3),
              tag + "object size");
        check(ball.materials.size() == 1 && ball.materials[0].material_name == "PackedBlue",
              tag + "object's own materials only");
        const auto hidden = fxm::object3d::read_model_info(file, "HiddenCyl");
        check(hidden.loaded && hidden.triangle_count == 124,
              tag + "an object hidden from renders can still be chosen");
        check(!fxm::object3d::read_model_info(file, "Nothing").loaded,
              tag + "an unknown object reports an error");

        Layer blend_layer;
        blend_layer.type = LayerType::Object3D;
        blend_layer.object3d_primitive = P::Custom;
        blend_layer.object3d_model_path = file;
        std::string scene_key, ball_key;
        const auto scene_mesh = fxm::object3d::layer_unit_mesh(blend_layer, &scene_key);
        check(scene_mesh != nullptr, tag + "scene mesh");
        if (scene_mesh) {
            check_unit_mesh(*scene_mesh, tag + "scene mesh", false);
            check(scene_mesh->parts.size() == 4, tag + "a part per material and one without");
        }
        blend_layer.object3d_model_object = "Ball";
        const auto ball_mesh = fxm::object3d::layer_unit_mesh(blend_layer, &ball_key);
        check(ball_mesh && ball_mesh != scene_mesh && ball_key != scene_key,
              tag + "the object is its own mesh");
        check(fxm::object3d::layer_uses_model_materials(blend_layer),
              tag + "scene materials are used");
        /* Smooth faces share normals: the Ball has far fewer vertices than
         * corners. */
        if (ball_mesh)
            check(ball_mesh->vertices.size() < ball_mesh->indices.size() / 2,
                  tag + "smooth shading kept");
    }
    check(!fxm::object3d::model_has_objects(obj.toStdString()), "OBJ files offer no objects");

    /* Modifiers, text, lights and cameras. Expected counts and sizes are
     * those Blender gives for the same file, with Bevel (not applied here)
     * turned off. */
    {
        const std::string file =
            QDir(blend_dir).filePath(QStringLiteral("modifiers-4.2.blend")).toStdString();
        const auto listing = fxm::object3d::blend::list_objects(QString::fromStdString(file));
        check(listing.error.empty() && listing.objects.size() == 3, "modifiers: three objects");
        check(listing.lights.size() == 1 && listing.cameras.size() == 1,
              "modifiers: light and camera listed");
        if (listing.objects.size() == 3)
            check(listing.objects[1].name == "Stack" &&
                      listing.objects[1].skipped_modifiers == "Bevel" &&
                      listing.objects[2].is_text,
                  "modifiers: skipped modifier and text reported");
        if (listing.lights.size() == 1)
            check(listing.lights[0].kind == fxm::object3d::blend::SceneLight::Kind::Sun &&
                      near(listing.lights[0].energy, 3.0, 1e-4) &&
                      near(listing.lights[0].direction[1], 1.0, 1e-4),
                  "modifiers: sun pointing down");
        if (listing.cameras.size() == 1)
            check(listing.cameras[0].active && near(listing.cameras[0].lens, 40.0, 1e-4) &&
                      near(listing.cameras[0].position[2], -20.0, 1e-4) &&
                      near(listing.cameras[0].forward[2], 1.0, 1e-4) &&
                      near(listing.cameras[0].up[1], -1.0, 1e-4),
                  "modifiers: front camera");

        /* Title axes: Blender's Z is height (Y), its Y is depth (Z). */
        const auto stack = fxm::object3d::read_model_info(file, "Stack");
        check(stack.loaded && stack.triangle_count == 1152,
              "modifiers: mirror, array and subdivision triangles");
        check(near(stack.size_x, 2.8395, 2e-3) && near(stack.size_z, 0.8395, 2e-3) &&
                  near(stack.size_y, 4.8395, 2e-3),
              "modifiers: size as in Blender");
        const auto shell = fxm::object3d::read_model_info(file, "Shell");
        check(shell.loaded && shell.triangle_count == 12 && near(shell.size_y, 0.5, 1e-4),
              "modifiers: solidify");
        const auto word = fxm::object3d::read_model_info(file, "Word");
        check(word.loaded && near(word.size_y, 0.5, 1e-4) && word.size_x > 1.5,
              "modifiers: extruded text");
        const auto both = fxm::object3d::read_model_info(file, "Stack\nShell");
        check(both.loaded && both.triangle_count == 1164, "modifiers: several chosen objects");
    }

    /* Sharp edges, Smooth by Angle, lamps, maps of values and a texture that
     * is not packed. The objects stand in a row, one unit wide. */
    {
        const QString file = QDir(blend_dir).filePath(QStringLiteral("shading-5.3.blend"));
        /* How the corner normals of an object lie: along their face, level
         * (a round side) or neither. */
        const auto count = [&](const char *object) {
            const auto g = fxm::object3d::blend::read_geometry(file, object, 100000);
            std::array<int, 3> out {};
            for (std::size_t c = 0; c + 2 < g.corners.size(); c += 3) {
                std::array<double, 3> p[3];
                for (std::size_t i = 0; i < 3; ++i)
                    p[i] = g.positions[static_cast<std::size_t>(g.corners[c + i].position)];
                double u[3], v[3];
                for (int i = 0; i < 3; ++i) {
                    u[i] = p[1][static_cast<std::size_t>(i)] - p[0][static_cast<std::size_t>(i)];
                    v[i] = p[2][static_cast<std::size_t>(i)] - p[0][static_cast<std::size_t>(i)];
                }
                const double n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                                     u[0] * v[1] - u[1] * v[0]};
                const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                for (std::size_t i = 0; i < 3; ++i) {
                    const auto &m = g.normals[static_cast<std::size_t>(g.corners[c + i].normal)];
                    const double along = std::abs(n[0] * m[0] + n[1] * m[1] + n[2] * m[2]) / length;
                    ++out[along > 0.9999 ? 0 : std::abs(m[1]) < 1e-4 ? 1 : 2];
                }
            }
            return out;
        };
        check(count("SmoothCube") == std::array<int, 3> {0, 0, 36}, "shading: a smooth cube");
        check(count("SharpRing") == std::array<int, 3> {12, 24, 0}, "shading: sharp edges end the smoothing");
        check(count("SharpDivided") == std::array<int, 3> {144, 0, 0}, "shading: sharp edges of a divided mesh");
        check(count("Every22") == std::array<int, 3> {(16 * 2 + 14 * 2) * 3, 0, 0}, "shading: smooth by 20 degrees");
        check(count("Caps") == std::array<int, 3> {14 * 2 * 3, 16 * 2 * 3, 0}, "shading: smooth by 40 degrees");

        const auto info = fxm::object3d::read_model_info(file.toStdString());
        check(info.materials.size() == 3, "shading: three materials");
        for (const auto &m : info.materials) {
            check(m.srgb_colors, "shading: colours are sRGB");
            if (m.material_name == "Lamp")
                check(near(m.emission_strength, 4.0) && m.emission_color == 0xFFFFBC89u,
                      "shading: a lamp keeps its strength");
            else if (m.material_name == "Glow")
                check(near(m.emission_strength, 2.5) && !m.emission_map.empty(),
                      "shading: a glowing picture keeps its strength");
            else
                check(near(m.roughness, 1.0) && near(m.metallic, 1.0) && !m.roughness_map.empty(),
                      "shading: maps of values are not scaled");
        }
        const auto listing = fxm::object3d::blend::list_objects(file);
        for (const auto &object : listing.objects)
            check(object.skipped_modifiers.empty(), "shading: no modifier left out of " + object.name);
        const auto beside = fxm::model_package::files_of(file, true, {});
        check(beside.beside.size() == 1 && beside.beside[0].name == QStringLiteral("textures/outside.png") &&
                  QFileInfo::exists(beside.beside[0].source_path),
              "package: a scene's own texture files");
        check(fxm::model_package::files_of(file, false, {}).beside.isEmpty(),
              "package: no textures when pictures are left out");
    }

    /* An OBJ in a package keeps its materials and textures. */
    {
        QTemporaryDir from, to;
        const QDir dir(from.path()), packed(to.path());
        dir.mkpath(QStringLiteral("maps"));
        packed.mkpath(QStringLiteral("assets/images"));
        packed.mkpath(QStringLiteral("assets/models/0001-a"));
        const auto save = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            check(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "package: write");
        };
        QImage picture(4, 4, QImage::Format_RGB32);
        picture.fill(Qt::red);
        picture.save(dir.filePath(QStringLiteral("maps/red wood.png")));
        save(dir.filePath(QStringLiteral("a.obj")),
             "# a\r\nmtllib my set.mtl\r\nv 0 0 0\r\nv 1 0 0\r\nv 0 1 0\r\nusemtl Wood\r\nf 1 2 3\r\n");
        save(dir.filePath(QStringLiteral("my set.mtl")),
             "newmtl Wood\r\nKd 0.5 0.5 0.5\r\nKe 4 2 1\r\n  map_Kd -s 2 2 1 maps\\red wood.png\r\nmap_Pr missing.png\r\n");
        const auto files = fxm::model_package::files_of(
            dir.filePath(QStringLiteral("a.obj")), true, [&](const QString &texture) {
                QFile::copy(texture, packed.filePath(QStringLiteral("assets/images/0001-red_wood.png")));
                return QStringLiteral("../../images/0001-red_wood.png");
            });
        check(files.beside.size() == 1 && files.model.contains("mtllib materials.mtl\r\nv 0 0 0"),
              "package: the model names its packed materials");
        if (files.beside.size() == 1) {
            save(packed.filePath(QStringLiteral("assets/models/0001-a/a.obj")), files.model);
            save(packed.filePath(QStringLiteral("assets/models/0001-a/") + files.beside[0].name),
                 files.beside[0].data);
            check(files.beside[0].data.contains("map_Kd -s 2 2 1 ../../images/0001-red_wood.png\r\n") &&
                      files.beside[0].data.contains("map_Pr missing.png\r\n"),
                  "package: only the textures that exist move");
            const auto info = fxm::object3d::read_model_info(
                packed.filePath(QStringLiteral("assets/models/0001-a/a.obj")).toStdString());
            check(info.loaded && info.materials.size() == 1 && info.materials[0].has_material &&
                      near(info.materials[0].emission_strength, 4.0) &&
                      QFileInfo::exists(QString::fromStdString(info.materials[0].diffuse_map)),
                  "package: an unpacked OBJ has its materials and textures");
        }
    }

    /* A curved screen: its picture is on the hollow side, towards the camera,
     * upright and evenly along the curve; the rest has no part of it. */
    for (const double arc : {5.0, 90.0, 180.0, 270.0, 330.0}) {
        const std::string label = "curved screen " + std::to_string(int(arc));
        const auto mesh = build_primitive(P::CurvedScreen, 48, 35.0, 0, 1, 30.0, arc);
        double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9};
        for (const auto &v : mesh.vertices) {
            const double p[3] = {v.x, v.y, v.z};
            for (int i = 0; i < 3; ++i) {
                lo[i] = std::min(lo[i], p[i]);
                hi[i] = std::max(hi[i], p[i]);
            }
        }
        for (int i = 0; i < 3; ++i)
            check(near(lo[i], -0.5) && near(hi[i], 0.5), label + ": fills the unit box");
        const double depth = fxm::object3d::curved_screen_depth(arc);
        double left = 0, right = 0, longest = 0, shortest = 1e9;
        bool faces = true, sides = true;
        int picture = 0, plain = 0;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const auto &a = mesh.vertices[mesh.indices[t]], &b = mesh.vertices[mesh.indices[t + 1]],
                       &c = mesh.vertices[mesh.indices[t + 2]];
            const bool shows = a.u >= 0.0f && b.u >= 0.0f && c.u >= 0.0f;
            if (!shows) {
                plain += a.u < -100.0f && b.u < -100.0f && c.u < -100.0f;
                continue;
            }
            ++picture;
            for (const auto *v : {&a, &b, &c}) {
                /* Looks at the middle of the circle, from -Z for the centre. */
                if (std::abs(v->u - 0.5f) < 0.01f)
                    faces = faces && v->nz < -0.9f;
                sides = sides && near(v->v, v->y + 0.5, 1e-4);
                if (v->u == 0.0f) left = v->x;
                if (v->u == 1.0f) right = v->x;
            }
            const double du = std::max({a.u, b.u, c.u}) - std::min({a.u, b.u, c.u});
            const double dx = std::max({a.x, b.x, c.x}) - std::min({a.x, b.x, c.x});
            const double dz = (std::max({a.z, b.z, c.z}) - std::min({a.z, b.z, c.z})) * depth;
            longest = std::max(longest, std::hypot(dx, dz) / du);
            shortest = std::min(shortest, std::hypot(dx, dz) / du);
        }
        check(picture == 96 && plain == 96 * 3 + 4, label + ": picture and back");
        check(faces && sides, label + ": faces the camera, upright");
        check(arc > 180.0 || left < right, label + ": from left to right");
        check(near(longest, shortest, longest * 0.01), label + ": even along the curve");
        Layer screen;
        screen.type = LayerType::Object3D;
        screen.object3d_primitive = P::CurvedScreen;
        screen.object3d_arc_angle = arc;
        check(near(fxm::object3d::layer_mesh_depth(screen, 400.0, 100.0, 7.0), 400.0 * depth, 1e-6),
              label + ": as deep as its curve");
    }

    /* Surfaces that show a scene. */
    {
        Layer screen;
        screen.id = "a";
        screen.name = "Wall";
        screen.type = LayerType::Object3D;
        screen.object3d_primitive = P::CurvedScreen;
        check(fxm::object3d::scene_surfaces(screen).empty() && !layer_has_scene_surface(screen),
              "no scene surface unless asked");
        screen.material_emissive_scene = true;
        const auto own = fxm::object3d::scene_surfaces(screen);
        check(own.size() == 1 && own[0].id == "a" && own[0].name == "Wall" && own[0].material.empty(),
              "the layer's own material as a scene surface");
        screen.use_as_scene_mask = true;
        check(fxm::object3d::scene_surfaces(screen).empty(), "a scene mask has no surfaces");
    }

    /* A 3D Object cannot be switched to 2D. */
    layer.dimension_mode = LayerDimensionMode::ThreeD;
    set_layer_dimension_mode_preserving_position_track(layer, LayerDimensionMode::TwoD);
    check(layer.dimension_mode == LayerDimensionMode::ThreeD, "3D Object stays 3D");

    if (failures == 0)
        std::printf("object3d_mesh_test: all checks passed\n");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
