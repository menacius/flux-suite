"""Builds the 3D models of the built-in Virtual Sets in Blender.

Run with Blender 4.2 or later (tested with 4.5 LTS):

    blender -b --factory-startup --python build_models.py -- <models folder>

Every model is written as a Wavefront OBJ with its MTL library. The materials
point at the textures in ../textures (see import_stock_textures.py and generate_textures.py). Units are
metres; the front of every model faces Blender -Y, the camera side, and its
footprint is centred on the origin with the lowest point at Z = 0, so Flux
can place it by the floor point under its centre.
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT = os.path.abspath(ARGS[0] if ARGS else "models")
TEX = os.path.normpath(os.path.join(OUT, "..", "textures"))
os.makedirs(OUT, exist_ok=True)


# ── scene and materials ─────────────────────────────────────────────────
def reset():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete()
    for block in (bpy.data.meshes, bpy.data.materials, bpy.data.images):
        for item in list(block):
            if item.users == 0:
                block.remove(item)


_materials = {}


def material(name, color=(0.8, 0.8, 0.8), rough=0.5, metal=0.0, tex=None,
             normal=None, normal_strength=1.0, rough_tex=None, emit=None,
             emit_strength=0.0, emit_tex=None, metal_tex=None):
    """Principled material the OBJ exporter can express in MTL.

    Flux multiplies the roughness and metallic values by their maps, so a
    material with a map keeps its value at 1."""
    if name in _materials:
        return _materials[name]
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    bsdf = nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Roughness"].default_value = 1.0 if rough_tex else rough
    bsdf.inputs["Metallic"].default_value = 1.0 if metal_tex else metal

    def image(file_name, non_color=False):
        node = nodes.new("ShaderNodeTexImage")
        node.image = bpy.data.images.load(os.path.join(TEX, file_name), check_existing=True)
        if non_color:
            node.image.colorspace_settings.name = "Non-Color"
        return node

    if tex:
        links.new(image(tex).outputs["Color"], bsdf.inputs["Base Color"])
    if rough_tex:
        links.new(image(rough_tex, True).outputs["Color"], bsdf.inputs["Roughness"])
    if metal_tex:
        links.new(image(metal_tex, True).outputs["Color"], bsdf.inputs["Metallic"])
    if normal:
        nmap = nodes.new("ShaderNodeNormalMap")
        nmap.inputs["Strength"].default_value = normal_strength
        links.new(image(normal, True).outputs["Color"], nmap.inputs["Color"])
        links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    if emit or emit_tex:
        bsdf.inputs["Emission Color"].default_value = (*(emit or (1, 1, 1)), 1.0)
        bsdf.inputs["Emission Strength"].default_value = emit_strength or 1.0
        if emit_tex:
            links.new(image(emit_tex).outputs["Color"], bsdf.inputs["Emission Color"])
    _materials[name] = mat
    return mat


def palette():
    _materials.clear()
    return {
        "lacquer": material("White Lacquer", (0.86, 0.87, 0.88), 0.22),
        "marble": material("Marble Top", tex="marble.jpg", normal="marble_normal.jpg",
                           rough_tex="marble_roughness.jpg", normal_strength=0.5),
        "oak": material("Oak", tex="oak.jpg", normal="oak_normal.jpg",
                        rough_tex="oak_roughness.jpg", normal_strength=0.8),
        "walnut": material("Walnut", tex="walnut.jpg", normal="walnut_normal.jpg",
                           rough_tex="walnut_roughness.jpg", normal_strength=0.8),
        "metal": material("Brushed Metal", tex="brushed_metal.jpg", normal="brushed_metal_normal.jpg",
                          rough_tex="brushed_metal_roughness.jpg", metal_tex="brushed_metal_metallic.jpg"),
        "black": material("Black Metal", (0.035, 0.037, 0.042), 0.35, 0.8),
        "graphite": material("Graphite", (0.08, 0.09, 0.11), 0.55),
        "concrete": material("Concrete", tex="concrete.jpg", normal="concrete_normal.jpg",
                             rough_tex="concrete_roughness.jpg"),
        "cream": material("Cream Fabric", tex="fabric_cream.jpg", normal="fabric_cream_normal.jpg",
                          rough_tex="fabric_cream_roughness.jpg", normal_strength=0.4),
        "teal": material("Teal Fabric", tex="fabric_teal.jpg", normal="fabric_teal_normal.jpg",
                         rough_tex="fabric_teal_roughness.jpg", normal_strength=0.35),
        "navy_fabric": material("Navy Fabric", (0.04, 0.06, 0.12), 0.95),
        "felt": material("Acoustic Felt", tex="acoustic_felt.jpg", normal="acoustic_felt_normal.jpg",
                         rough_tex="acoustic_felt_roughness.jpg"),
        "led_blue": material("LED Blue", (0.02, 0.05, 0.1), 0.4, emit=(0.25, 0.62, 1.0), emit_strength=3.0),
        "led_white": material("LED White", (0.9, 0.9, 0.9), 0.4, emit=(1.0, 0.97, 0.92), emit_strength=3.0),
        "led_warm": material("LED Warm", (0.9, 0.8, 0.6), 0.4, emit=(1.0, 0.72, 0.4), emit_strength=2.5),
        "led_magenta": material("LED Magenta", (0.1, 0.02, 0.06), 0.4, emit=(1.0, 0.2, 0.62), emit_strength=3.0),
        "screen_news": material("News Wall", (0.0, 0.0, 0.0), 0.3, emit_tex="led_news.jpg", emit_strength=1.0),
        "screen_stage": material("Stage Wall", (0.0, 0.0, 0.0), 0.3, emit_tex="led_stage.jpg", emit_strength=1.0),
        "city": material("City View", (0.0, 0.0, 0.0), 1.0, emit_tex="city_dusk.jpg", emit_strength=1.0),
        "glass": material("Glass Tint", (0.6, 0.7, 0.75), 0.05),
        "leaf": material("Leaf", (0.12, 0.32, 0.12), 0.6),
        "terracotta": material("Terracotta", (0.62, 0.32, 0.22), 0.8),
        "book_red": material("Book Red", (0.55, 0.12, 0.1), 0.7),
        "book_blue": material("Book Blue", (0.1, 0.2, 0.42), 0.7),
        "book_sand": material("Book Sand", (0.78, 0.7, 0.55), 0.7),
        "ceramic": material("White Ceramic", (0.92, 0.91, 0.88), 0.25),
    }


# ── geometry helpers ────────────────────────────────────────────────────
def finish(obj, mat, uv="box", tile=1.0, bevel=0.0, smooth=True):
    """Material, UVs, optional bevel and smoothing for one part."""
    me = obj.data
    me.materials.clear()
    me.materials.append(mat)
    if uv == "box":
        box_uv(obj, tile)
    if bevel > 0.0:
        mod = obj.modifiers.new("Bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 3
        mod.limit_method = "ANGLE"
    if smooth:
        for poly in me.polygons:
            poly.use_smooth = True
        try:
            me.set_sharp_from_angle(angle=math.radians(35))
        except AttributeError:
            pass
    return obj


def box_uv(obj, tile):
    """Box projection in world metres: the texture repeats every `tile` m."""
    me = obj.data
    bm = bmesh.new()
    bm.from_mesh(me)
    layer = bm.loops.layers.uv.verify()
    mw = obj.matrix_world
    for face in bm.faces:
        n = face.normal
        ax = max(range(3), key=lambda i: abs(n[i]))
        for loop in face.loops:
            p = mw @ loop.vert.co
            if ax == 0:
                u, v = p.y, p.z
            elif ax == 1:
                u, v = p.x, p.z
            else:
                u, v = p.x, p.y
            loop[layer].uv = (u / tile, v / tile)
    bm.to_mesh(me)
    bm.free()


def mesh_object(name, bm):
    me = bpy.data.meshes.new(name)
    bm.normal_update()
    bm.to_mesh(me)
    bm.free()
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def box(name, size, loc, mat, bevel=0.0, tile=1.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * size[0] + loc[0], v.co.y * size[1] + loc[1], v.co.z * size[2] + loc[2]))
    return finish(mesh_object(name, bm), mat, tile=tile, bevel=bevel)


def cylinder(name, radius, depth, loc, mat, segments=48, radius_top=None, bevel=0.0, tile=1.0):
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=segments, radius1=radius,
                          radius2=radius if radius_top is None else radius_top, depth=depth)
    for v in bm.verts:
        v.co += Vector(loc)
    return finish(mesh_object(name, bm), mat, tile=tile, bevel=bevel)


def sector(name, r_in, r_out, a0, a1, z0, z1, center, mat, segments=64, tile=1.0, bevel=0.0,
           concave=False):
    """Solid ring sector; angles in degrees. By default angle 0 points towards
    -Y (the camera), so the ring bulges towards it; concave turns it round."""
    facing = 1.0 if concave else -1.0
    bm = bmesh.new()
    rings = []
    for z in (z0, z1):
        row = []
        for r in (r_in, r_out):
            col = []
            for i in range(segments + 1):
                a = math.radians(a0 + (a1 - a0) * i / segments)
                col.append(bm.verts.new((center[0] + r * math.sin(a), center[1] + facing * r * math.cos(a), z)))
            row.append(col)
        rings.append(row)
    for i in range(segments):
        (bi, bo), (ti, to) = rings
        bm.faces.new((bo[i], bo[i + 1], to[i + 1], to[i]))       # outer
        bm.faces.new((bi[i + 1], bi[i], ti[i], ti[i + 1]))       # inner
        bm.faces.new((ti[i], to[i], to[i + 1], ti[i + 1]))       # top
        bm.faces.new((bi[i + 1], bo[i + 1], bo[i], bi[i]))       # bottom
    (bi, bo), (ti, to) = rings
    bm.faces.new((bi[0], bo[0], to[0], ti[0]))
    bm.faces.new((bo[-1], bi[-1], ti[-1], to[-1]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return finish(mesh_object(name, bm), mat, tile=tile, bevel=bevel)


def curved_screen(name, radius, a0, a1, z0, z1, center, mat, segments=96):
    """Concave screen surface facing the camera, UVs 0-1 over the picture."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    cols = []
    for i in range(segments + 1):
        t = i / segments
        a = math.radians(a0 + (a1 - a0) * t)
        x = center[0] + radius * math.sin(a)
        y = center[1] + radius * math.cos(a)
        cols.append((bm.verts.new((x, y, z0)), bm.verts.new((x, y, z1)), t))
    for i in range(segments):
        (b0, t0, u0), (b1, t1, u1) = cols[i], cols[i + 1]
        face = bm.faces.new((b0, b1, t1, t0))
        for loop, coord in zip(face.loops, ((u0, 0), (u1, 0), (u1, 1), (u0, 1))):
            loop[uv].uv = coord
    obj = mesh_object(name, bm)
    return finish(obj, mat, uv=None, smooth=True)


def flat_screen(name, w, h, loc, mat):
    """Picture facing -Y with UVs 0-1."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    x, y, z = loc
    vs = [bm.verts.new((x - w / 2, y, z)), bm.verts.new((x + w / 2, y, z)),
          bm.verts.new((x + w / 2, y, z + h)), bm.verts.new((x - w / 2, y, z + h))]
    face = bm.faces.new(vs)
    for loop, coord in zip(face.loops, ((0, 0), (1, 0), (1, 1), (0, 1))):
        loop[uv].uv = coord
    return finish(mesh_object(name, bm), mat, uv=None, smooth=False)


def tube_path(name, points, radius, mat, segments=16):
    """Round tube along straight segments (lamp arcs, chair frames)."""
    parts = []
    for i in range(len(points) - 1):
        a, b = Vector(points[i]), Vector(points[i + 1])
        d = b - a
        obj = cylinder(f"{name} {i}", radius, d.length, (0, 0, 0), mat, segments)
        obj.rotation_mode = "QUATERNION"
        obj.rotation_quaternion = Vector((0, 0, 1)).rotation_difference(d.normalized())
        obj.location = (a + b) / 2
        parts.append(obj)
        joint = bpy.data.objects.new(f"{name} joint {i}", bpy.data.meshes.new(f"{name} joint {i}"))
        bm = bmesh.new()
        bmesh.ops.create_uvsphere(bm, u_segments=segments, v_segments=8, radius=radius)
        for v in bm.verts:
            v.co += b
        bm.to_mesh(joint.data)
        bm.free()
        bpy.context.collection.objects.link(joint)
        finish(joint, mat)
    return parts


def export(name):
    bpy.ops.object.select_all(action="SELECT")
    for obj in bpy.context.selected_objects:
        bpy.context.view_layer.objects.active = obj
    lowest = min((obj.matrix_world @ Vector(c)).z
                 for obj in bpy.context.selected_objects for c in obj.bound_box)
    if abs(lowest) > 1e-6:
        for obj in bpy.context.selected_objects:
            obj.location.z -= lowest
    bpy.ops.wm.obj_export(
        filepath=os.path.join(OUT, name + ".obj"),
        export_selected_objects=True, export_materials=True,
        export_pbr_extensions=True, path_mode="RELATIVE", export_uv=True,
        export_normals=True, apply_modifiers=True, export_triangulated_mesh=False,
        forward_axis="NEGATIVE_Z", up_axis="Y")
    print("exported", name)


# ── News studio ─────────────────────────────────────────────────────────
def news_desk(m):
    c = (0.0, 2.6)                     # arc centre behind the desk
    span = 46.0
    sector("Plinth", 1.95, 2.35, -span + 2, span - 2, 0.0, 0.1, c, m["black"])
    sector("Body", 1.95, 2.45, -span, span, 0.1, 0.95, c, m["lacquer"], bevel=0.01)
    sector("Wood Panel", 2.45, 2.47, -span + 6, span - 6, 0.3, 0.82, c, m["oak"], tile=0.8)
    sector("LED Band", 2.45, 2.475, -span + 1, span - 1, 0.16, 0.2, c, m["led_blue"])
    sector("Top", 1.85, 2.52, -span - 1.5, span + 1.5, 0.95, 1.0, c, m["marble"], tile=1.5, bevel=0.008)
    export("news_desk")


def news_videowall(m):
    c = (0.0, -2.4)
    curved_screen("Video Wall", 7.2, -38, 38, 0.35, 3.75, c, m["screen_news"])
    sector("Wall Base", 7.2, 7.45, -39, 39, 0.0, 0.35, c, m["black"], concave=True)
    sector("Wall Header", 7.2, 7.45, -39, 39, 3.75, 3.9, c, m["black"], concave=True)
    export("news_videowall")


def news_pillar(m):
    box("Pillar", (0.7, 0.7, 4.6), (0, 0, 2.3), m["concrete"], bevel=0.01)
    box("Pillar Light", (0.08, 0.02, 4.2), (0, -0.36, 2.3), m["led_blue"])
    box("Pillar Cap", (0.76, 0.76, 0.12), (0, 0, 4.66), m["black"])
    export("news_pillar")


def news_ceiling(m):
    """Lighting grid hanging over the set."""
    for i, r in enumerate((4.2, 5.6)):
        sector(f"Ring {i}", r - 0.08, r, -70, 70, 0.0, 0.1, (0.0, 3.0), m["black"])
        sector(f"Ring Light {i}", r - 0.06, r - 0.02, -70, 70, -0.01, 0.0, (0.0, 3.0), m["led_white"])
    export("news_ceiling")


# ── Talk lounge ─────────────────────────────────────────────────────────
def armchair(m):
    box("Seat", (0.66, 0.62, 0.16), (0, 0.0, 0.42), m["teal"], bevel=0.04)
    box("Back", (0.74, 0.16, 0.5), (0, 0.32, 0.72), m["teal"], bevel=0.05)
    for x in (-0.36, 0.36):
        box("Arm", (0.1, 0.72, 0.2), (x, 0.02, 0.56), m["teal"], bevel=0.04)
    box("Base", (0.74, 0.74, 0.12), (0, 0.02, 0.29), m["teal"], bevel=0.03)
    for x in (-0.3, 0.3):
        for y in (-0.28, 0.32):
            cylinder("Leg", 0.022, 0.24, (x, y, 0.12), m["walnut"], 16, radius_top=0.03)
    export("lounge_armchair")


def coffee_table(m):
    cylinder("Top", 0.5, 0.04, (0, 0, 0.42), m["oak"], 72, bevel=0.01, tile=0.8)
    cylinder("Column", 0.05, 0.38, (0, 0, 0.21), m["black"], 24)
    cylinder("Foot", 0.26, 0.025, (0, 0, 0.012), m["black"], 48)
    for i, (mat, h) in enumerate(((m["book_red"], 0.035), (m["book_sand"], 0.03), (m["book_blue"], 0.04))):
        box("Book", (0.26 - i * 0.02, 0.19, h), (-0.16, 0.05, 0.44 + 0.035 * i + h / 2), mat, bevel=0.003)
    cylinder("Vase", 0.06, 0.2, (0.2, -0.05, 0.54), m["ceramic"], 32, radius_top=0.04)
    cylinder("Cup", 0.04, 0.09, (0.05, -0.22, 0.485), m["ceramic"], 24)
    export("lounge_coffee_table")


def slat_wall(m):
    box("Back Panel", (6.4, 0.1, 3.3), (0, 0.1, 1.65), m["graphite"])
    for i in range(30):
        x = -3.1 + i * 0.12
        box("Slat", (0.06, 0.05, 3.1), (x, 0.0, 1.65), m["oak"], tile=0.7)
    box("Slat Light", (3.7, 0.03, 0.03), (-1.35, -0.05, 0.08), m["led_warm"])
    # shelving niche on the right
    box("Shelf Frame L", (0.05, 0.4, 2.6), (0.75, -0.1, 1.5), m["walnut"])
    box("Shelf Frame R", (0.05, 0.4, 2.6), (3.15, -0.1, 1.5), m["walnut"])
    for j, z in enumerate((0.55, 1.15, 1.75, 2.35)):
        box("Shelf", (2.4, 0.4, 0.04), (1.95, -0.1, z), m["walnut"])
        box("Shelf Light", (2.3, 0.02, 0.012), (1.95, -0.05, z - 0.03), m["led_warm"])
        for k in range(6):
            mat = (m["book_red"], m["book_blue"], m["book_sand"])[(j + k) % 3]
            h = 0.22 + 0.06 * ((k * 7 + j) % 3)
            box("Book", (0.045, 0.22, h), (1.0 + k * 0.06 + j * 0.3, -0.12, z + 0.02 + h / 2), mat)
        cylinder("Vase", 0.07, 0.25, (2.6 - j * 0.15, -0.12, z + 0.145), m["ceramic"], 32, radius_top=0.05)
    export("lounge_slat_wall")


def floor_lamp(m):
    cylinder("Base", 0.2, 0.04, (0, 0, 0.02), m["black"], 48)
    tube_path("Arc", [(0, 0, 0.04), (0, 0, 1.2), (0.25, 0, 1.85), (0.75, 0, 2.05), (1.15, 0, 1.85)], 0.016, m["metal"])
    cylinder("Shade", 0.12, 0.2, (1.15, 0, 1.72), m["black"], 32, radius_top=0.22)
    cylinder("Bulb", 0.1, 0.02, (1.15, 0, 1.63), m["led_warm"], 32)
    export("lounge_floor_lamp")


def plant(m):
    cylinder("Pot", 0.2, 0.42, (0, 0, 0.21), m["terracotta"], 40, radius_top=0.24)
    cylinder("Soil", 0.22, 0.02, (0, 0, 0.41), m["graphite"], 40)
    # Arching, tapered blades: each one a bent strip with a raised midrib.
    bm = bmesh.new()
    steps = 8
    for i in range(70):
        a = i * 2.39996
        lift = 0.55 + (i % 9) * 0.12
        reach = 0.22 + (i % 6) * 0.075
        d = Vector((math.cos(a), math.sin(a), 0))
        across = Vector((-d.y, d.x, 0))
        rows = []
        for s in range(steps + 1):
            t = s / steps
            spine = (Vector((0, 0, 0.42)) + d * (reach * t ** 1.4)
                     + Vector((0, 0, lift * math.sin(t * math.pi * 0.62))))
            half = 0.034 * math.sin(math.pi * min(t * 0.9 + 0.06, 1.0)) + 0.002
            rows.append((bm.verts.new(spine - across * half),
                         bm.verts.new(spine + Vector((0, 0, half * 0.45))),
                         bm.verts.new(spine + across * half)))
        for (l0, m0, r0), (l1, m1, r1) in zip(rows, rows[1:]):
            bm.faces.new((l0, m0, m1, l1))
            bm.faces.new((m0, r0, r1, m1))
    leaves = mesh_object("Leaves", bm)
    finish(leaves, m["leaf"], tile=0.5)
    export("lounge_plant")


def window(m):
    flat_screen("City", 4.2, 2.6, (0, 0.25, 0.25), m["city"])
    frame = m["black"]
    box("Sill", (4.4, 0.3, 0.12), (0, 0.0, 0.19), frame)
    box("Head", (4.4, 0.3, 0.12), (0, 0.0, 2.91), frame)
    for x in (-2.15, -0.72, 0.72, 2.15):
        box("Mullion", (0.08, 0.3, 2.84), (x, 0.0, 1.55), frame)
    box("Transom", (4.3, 0.06, 0.05), (0, 0.0, 2.3), frame)
    export("lounge_window")


# ── Conference stage ────────────────────────────────────────────────────
def stage_riser(m):
    box("Deck", (9.0, 3.2, 0.42), (0, 0, 0.21), m["graphite"])
    box("Deck Top", (9.0, 3.2, 0.02), (0, 0, 0.43), m["black"])
    box("Edge Light", (9.0, 0.02, 0.03), (0, -1.61, 0.38), m["led_magenta"])
    for i in range(2):
        box("Step", (1.6, 0.36, 0.14), (0, -1.78 - i * 0.36, 0.28 - i * 0.14), m["graphite"])
    export("stage_riser")


def lectern(m):
    bm = bmesh.new()
    w0, w1, d, h = 0.62, 0.7, 0.5, 1.12
    vs = [bm.verts.new(p) for p in (
        (-w0 / 2, -d / 2, 0), (w0 / 2, -d / 2, 0), (w0 / 2, d / 2, 0), (-w0 / 2, d / 2, 0),
        (-w1 / 2, -d / 2 - 0.06, h - 0.08), (w1 / 2, -d / 2 - 0.06, h - 0.08),
        (w1 / 2, d / 2, h), (-w1 / 2, d / 2, h))]
    for f in ((0, 1, 2, 3), (4, 7, 6, 5), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)):
        bm.faces.new([vs[i] for i in f])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    finish(mesh_object("Body", bm), m["oak"], tile=0.8, bevel=0.012)
    box("Logo Bar", (0.46, 0.02, 0.05), (0, -0.29, 0.82), m["led_magenta"])
    box("Plinth", (0.66, 0.54, 0.05), (0, 0, 0.025), m["black"])
    tube_path("Mic", [(0.12, -0.05, 1.12), (0.1, -0.18, 1.28), (0.06, -0.3, 1.36)], 0.006, m["black"], 10)
    export("stage_lectern")


def screen_frame(m):
    frame = m["black"]
    w, h, z = 5.2, 2.95, 1.25
    box("Frame Top", (w + 0.3, 0.16, 0.15), (0, 0, z + h + 0.075), frame)
    box("Frame Bottom", (w + 0.3, 0.16, 0.15), (0, 0, z - 0.075), frame)
    for x in (-(w / 2 + 0.075), w / 2 + 0.075):
        box("Frame Side", (0.15, 0.16, h + 0.3), (x, 0, z + h / 2), frame)
    for x in (-1.6, 1.6):
        box("Leg", (0.12, 0.12, z), (x, 0.05, z / 2), frame)
        box("Foot", (0.14, 0.9, 0.05), (x, 0.05, 0.025), frame)
    box("Back Shroud", (w, 0.04, h), (0, 0.06, z + h / 2), frame)
    export("stage_screen_frame")


def led_column(m):
    flat_screen("Picture", 1.3, 3.6, (0, -0.068, 0.2), m["screen_stage"])
    box("Cabinet", (1.4, 0.12, 3.8), (0, 0.0, 2.1), m["black"])
    box("Foot", (1.5, 0.5, 0.2), (0, 0.0, 0.1), m["black"])
    export("stage_led_column")


def panel_table(m):
    box("Top", (2.6, 0.75, 0.04), (0, 0, 0.74), m["walnut"], bevel=0.005, tile=0.8)
    box("Skirt Front", (2.56, 0.02, 0.66), (0, -0.36, 0.38), m["navy_fabric"])
    box("Skirt Side L", (0.02, 0.7, 0.66), (-1.28, 0, 0.38), m["navy_fabric"])
    box("Skirt Side R", (0.02, 0.7, 0.66), (1.28, 0, 0.38), m["navy_fabric"])
    box("Skirt Light", (2.5, 0.02, 0.02), (0, -0.375, 0.08), m["led_magenta"])
    for x in (-0.85, 0.0, 0.85):
        cylinder("Glass", 0.035, 0.11, (x + 0.25, -0.15, 0.815), m["glass"], 24)
        cylinder("Mic Base", 0.05, 0.02, (x - 0.15, -0.12, 0.77), m["black"], 24)
        tube_path("Mic", [(x - 0.15, -0.12, 0.78), (x - 0.15, -0.2, 0.98), (x - 0.15, -0.28, 1.02)], 0.005, m["black"], 10)
        box("Name Card", (0.3, 0.02, 0.1), (x, -0.32, 0.81), m["lacquer"])
    export("panel_table")


def stage_chair(m):
    box("Seat", (0.5, 0.5, 0.08), (0, 0, 0.48), m["cream"], bevel=0.025)
    box("Back", (0.5, 0.06, 0.42), (0, 0.25, 0.8), m["cream"], bevel=0.025)
    tube_path("Frame L", [(-0.24, -0.22, 0.0), (-0.24, -0.22, 0.44), (-0.24, 0.26, 0.44), (-0.24, 0.3, 0.0)], 0.012, m["metal"])
    tube_path("Frame R", [(0.24, -0.22, 0.0), (0.24, -0.22, 0.44), (0.24, 0.26, 0.44), (0.24, 0.3, 0.0)], 0.012, m["metal"])
    for x in (-0.2, 0.2):
        tube_path("Back Post", [(x, 0.26, 0.44), (x, 0.29, 0.7)], 0.012, m["metal"])
    export("stage_chair")


def stage_truss(m):
    """Box truss across the stage with a row of lights."""
    length, s = 10.0, 0.3
    for y in (-s / 2, s / 2):
        for z in (0.0, s):
            box("Chord", (length, 0.045, 0.045), (0, y, z), m["metal"])
    for i in range(int(length / s)):
        x = -length / 2 + i * s
        for y in (-s / 2, s / 2):
            tube_path("Brace", [(x, y, 0.0), (x + s, y, s)], 0.012, m["metal"], 8)
    for i in range(7):
        x = -3.6 + i * 1.2
        cylinder("Fixture", 0.11, 0.22, (x, -0.1, -0.2), m["black"], 24)
        cylinder("Lens", 0.09, 0.01, (x, -0.1, -0.315), m["led_white"], 24)
    export("stage_truss")


BUILDERS = [news_desk, news_videowall, news_pillar, news_ceiling, armchair,
            coffee_table, slat_wall, floor_lamp, plant, window, stage_riser,
            lectern, screen_frame, led_column, panel_table, stage_chair,
            stage_truss]

for build in BUILDERS:
    reset()
    build(palette())
print("models written to", OUT)
