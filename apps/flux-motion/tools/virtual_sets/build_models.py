"""Builds the 3D models of the built-in Virtual Sets in Blender.

Run with Blender 4.2 or later (tested with 4.5 LTS and 5.3):

    blender -b --factory-startup --python build_models.py -- <models folder> <Poly Haven folder> [model...]

The armchair, the plants, the round table and the vases are Poly Haven models
(CC0); everything else is built here.

Every model is written as a Wavefront OBJ with its MTL library. The materials
point at the textures in ../textures (see
import_stock_textures.py and generate_textures.py). Units are
metres; the front of every model faces Blender -Y, the camera side, and its
origin is the floor point Flux places it by.
"""
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT = os.path.abspath(ARGS[0] if ARGS else "models")
POLY = ARGS[1] if len(ARGS) > 1 else ""
ONLY = ARGS[2:]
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


def scanned(name, base, strength=1.0, metal=None):
    """A material whose maps are all scans of one surface."""
    return material(name, tex=base + ".jpg", normal=base + "_normal.jpg", normal_strength=strength,
                    rough_tex=base + "_roughness.jpg", metal_tex=metal)


def palette():
    _materials.clear()
    return {
        "lacquer": material("White Lacquer", (0.80, 0.81, 0.82), 0.22),
        "solid": material("Solid Surface", (0.78, 0.78, 0.77), 0.32),
        "paint": material("White Paint", (0.62, 0.62, 0.61), 0.75),
        "marble": scanned("Marble Top", "marble", 0.5),
        "oak": scanned("Oak", "oak", 0.8),
        "walnut": scanned("Walnut", "walnut", 0.8),
        "metal": material("Brushed Metal", (0.58, 0.58, 0.59), metal=1.0, rough_tex="brushed_metal_roughness.jpg"),
        "brass": material("Brass", (0.72, 0.50, 0.24), 0.28, 1.0),
        "black": material("Black Metal", (0.022, 0.023, 0.026), 0.38, 0.3),
        "graphite": material("Graphite", (0.045, 0.050, 0.060), 0.6),
        "void": material("Matt Black", (0.012, 0.012, 0.014), 0.95),
        "gloss": material("Black Glass", (0.010, 0.011, 0.014), 0.08),
        "plaster": scanned("Plaster", "plaster"),
        "floor": scanned("Plank Floor", "lounge_floor"),
        "rug": scanned("Wool Rug", "lounge_rug"),
        "cream": scanned("Cream Fabric", "fabric_cream", 0.5),
        "velvet": scanned("Stage Drape", "fabric_black", 0.6),
        "felt": scanned("Acoustic Felt", "acoustic_felt"),
        "paper": material("Paper", (0.78, 0.77, 0.74), 0.9),
        "plastic": material("Dark Plastic", (0.03, 0.031, 0.034), 0.45),
        "led_blue": material("LED Blue", (0.02, 0.05, 0.1), 0.4, emit=(0.10, 0.42, 1.0), emit_strength=5.0),
        "led_white": material("LED White", (0.9, 0.9, 0.9), 0.4, emit=(1.0, 0.95, 0.88), emit_strength=4.0),
        "led_warm": material("LED Warm", (0.9, 0.8, 0.6), 0.4, emit=(1.0, 0.56, 0.22), emit_strength=5.0),
        "led_red": material("LED Red", (0.1, 0.01, 0.02), 0.4, emit=(1.0, 0.012, 0.025), emit_strength=0.9),
        "led_magenta": material("LED Magenta", (0.1, 0.02, 0.06), 0.4, emit=(1.0, 0.09, 0.42), emit_strength=4.0),
        "globe": material("Opal Globe", (0.9, 0.88, 0.84), 0.3, emit=(1.0, 0.70, 0.40), emit_strength=2.2),
        "screen_news": material("News Wall", (0.0, 0.0, 0.0), 1.0, emit_tex="led_news.jpg", emit_strength=1.0),
        "screen_stage": material("Stage Wall", (0.0, 0.0, 0.0), 1.0, emit_tex="led_stage.jpg", emit_strength=1.0),
        "screen_event": material("Event Screen", (0.0, 0.0, 0.0), 1.0, emit_tex="led_stage_wide.jpg", emit_strength=0.7),
        "screen_studio": material("Studio Display", (0.0, 0.0, 0.0), 1.0, emit_tex="led_studio.jpg", emit_strength=0.8),
        "city": material("City View", (0.0, 0.0, 0.0), 1.0, emit_tex="city_night.jpg", emit_strength=1.0),
        "morning": material("Morning View", (0.0, 0.0, 0.0), 1.0, emit_tex="panorama_morning.jpg", emit_strength=1.1),
        "ceramic": material("White Ceramic", (0.80, 0.79, 0.76), 0.18),
        "water": material("Drinking Glass", (0.50, 0.56, 0.60), 0.05),
        "chair_wood": scanned("Chair Wood", "chair_wood"),
        "chair_leather": scanned("Chair Leather", "chair_leather"),
        "tall_leaves": scanned("Tall Plant Leaves", "plant_tall_leaves"),
        "tall_pot": scanned("Tall Plant Pot", "plant_tall_pot"),
        "low_leaves": scanned("Low Plant Leaves", "plant_low_leaves"),
        "low_pot": scanned("Low Plant Pot", "plant_low_pot"),
        "table_round": scanned("Round Table", "table_round", metal="table_round_metallic.jpg"),
        "vase_tall": scanned("Tall Vase", "vase_tall"),
        "vase_wide": scanned("Wide Vase", "vase_wide"),
        **{f"book{i}": material(f"Book {i}", c, 0.7) for i, c in enumerate((
            (0.17, 0.035, 0.03), (0.03, 0.055, 0.10), (0.38, 0.31, 0.21), (0.035, 0.07, 0.055), (0.55, 0.52, 0.46),
            (0.24, 0.11, 0.04), (0.03, 0.03, 0.035)))},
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
        mod.harden_normals = True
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


def box(name, size, loc, mat, bevel=0.0, tile=1.0, upright=False):
    """`upright` runs the grain of the material up the part."""
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * size[0] + loc[0], v.co.y * size[1] + loc[1], v.co.z * size[2] + loc[2]))
    obj = finish(mesh_object(name, bm), mat, tile=tile, bevel=bevel)
    if upright:
        for uv in obj.data.uv_layers.active.data:
            uv.uv = uv.uv.yx
    return obj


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


def curved_screen(name, radius, a0, a1, z0, z1, center, mat, segments=96, v0=0.0, v1=1.0):
    """Concave screen surface facing the camera, UVs 0-1 over the picture, or
    over the part of it from v0 up to v1."""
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
        for loop, coord in zip(face.loops, ((u0, v0), (u1, v0), (u1, v1), (u0, v1))):
            loop[uv].uv = coord
    obj = mesh_object(name, bm)
    return finish(obj, mat, uv=None, smooth=True)


def flat_screen(name, w, h, loc, mat, u0=0.0, u1=1.0):
    """Picture facing -Y with UVs 0-1, or its part from u0 to u1."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    x, y, z = loc
    vs = [bm.verts.new((x - w / 2, y, z)), bm.verts.new((x + w / 2, y, z)),
          bm.verts.new((x + w / 2, y, z + h)), bm.verts.new((x - w / 2, y, z + h))]
    face = bm.faces.new(vs)
    for loop, coord in zip(face.loops, ((u0, 0), (u1, 0), (u1, 1), (u0, 1))):
        loop[uv].uv = coord
    return finish(mesh_object(name, bm), mat, uv=None, smooth=False)


def lathe(name, profile, loc, mat, segments=48, tile=1.0):
    """A turned shape: (radius, height) points from the bottom up."""
    bm = bmesh.new()
    rows = [[bm.verts.new((loc[0] + max(r, 1e-4) * math.cos(2 * math.pi * i / segments),
                           loc[1] + max(r, 1e-4) * math.sin(2 * math.pi * i / segments), loc[2] + z))
             for i in range(segments)] for r, z in profile]
    for low, high in zip(rows, rows[1:]):
        for i in range(segments):
            j = (i + 1) % segments
            bm.faces.new((low[i], low[j], high[j], high[i]))
    return finish(mesh_object(name, bm), mat, tile=tile)


def slab(name, outline, z0, z1, mat, bevel=0.0, tile=1.0):
    """An upright solid over a counter-clockwise outline of (x, y) points."""
    bm = bmesh.new()
    low = [bm.verts.new((x, y, z0)) for x, y in outline]
    high = [bm.verts.new((x, y, z1)) for x, y in outline]
    bm.faces.new(high)
    bm.faces.new(low[::-1])
    for i in range(len(outline)):
        j = (i + 1) % len(outline)
        bm.faces.new((low[i], low[j], high[j], high[i]))
    return finish(mesh_object(name, bm), mat, tile=tile, bevel=bevel)


def smooth_path(points, steps=8):
    """Catmull-Rom curve through the points."""
    p = [Vector(q) for q in points]
    p = [2 * p[0] - p[1], *p, 2 * p[-1] - p[-2]]
    out = []
    for a, b, c, d in zip(p, p[1:], p[2:], p[3:]):
        for i in range(steps):
            t = i / steps
            out.append(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t
                              + (3 * b - a - 3 * c + d) * t ** 3))
    return out + [p[-2]]


def tube(name, points, radius, mat, segments=12):
    """Round tube through the points, mitred at the bends, with flat ends."""
    pts = [Vector(p) for p in points]
    bm = bmesh.new()
    rows = []
    side = None
    for i, p in enumerate(pts):
        along = ((pts[i + 1] - p).normalized() if i + 1 < len(pts) else Vector()) + \
                ((p - pts[i - 1]).normalized() if i else Vector())
        along.normalize()
        if side is None:
            side = along.orthogonal().normalized()
        side = (side - along * side.dot(along)).normalized()
        up = along.cross(side)
        rows.append([bm.verts.new(p + (side * math.cos(2 * math.pi * k / segments)
                                       + up * math.sin(2 * math.pi * k / segments)) * radius)
                     for k in range(segments)])
    for low, high in zip(rows, rows[1:]):
        for k in range(segments):
            j = (k + 1) % segments
            bm.faces.new((low[k], low[j], high[j], high[k]))
    bm.faces.new(rows[0][::-1])
    bm.faces.new(rows[-1])
    return finish(mesh_object(name, bm), mat)


def turn(objects, degrees, pivot=(0, 0, 0), axis="Z"):
    """Turns parts about an axis through the pivot."""
    m = Matrix.Translation(pivot) @ Matrix.Rotation(math.radians(degrees), 4, axis) @ Matrix.Translation(-Vector(pivot))
    for obj in objects if isinstance(objects, (list, tuple)) else [objects]:
        obj.matrix_world = m @ obj.matrix_world
    return objects


def drape(name, x0, x1, y, z0, z1, mat, pleat=0.17, depth=0.055, seed=1):
    """A hanging curtain in soft, uneven pleats, fuller at the hem."""
    rng = random.Random(seed)
    edges = [x0]
    while edges[-1] < x1:
        edges.append(edges[-1] + pleat * rng.uniform(0.75, 1.3))
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    cols, length, last = [], 0.0, None
    for a, b in zip(edges, edges[1:]):
        fold = depth * rng.uniform(0.7, 1.25)
        for k in range(8):
            t = k / 8
            wave = math.sin(2 * math.pi * t) + 0.25 * math.sin(4 * math.pi * t + 0.6)
            x = a + (b - a) * t
            column = [(x, y - fold * wave * f, z) for z, f in ((z0, 1.15), ((z0 + z1) / 2, 1.0), (z1, 0.75))]
            if last:
                length += math.hypot(column[1][0] - last[0], column[1][1] - last[1])
            last = column[1]
            cols.append(([bm.verts.new(p) for p in column], length))
    for (a, ua), (b, ub) in zip(cols, cols[1:]):
        for i in range(2):
            face = bm.faces.new((a[i], b[i], b[i + 1], a[i + 1]))
            for loop, coord in zip(face.loops, ((ua, a[i].co.z), (ub, b[i].co.z), (ub, b[i + 1].co.z), (ua, a[i + 1].co.z))):
                loop[uv].uv = (coord[0] / 0.8, coord[1] / 0.8)
    obj = mesh_object(name, bm)
    finish(obj, mat, uv=None)
    return obj


def poly_haven(asset, materials, loc=(0, 0, 0), scale=1.0, yaw=0.0, reduce=None, skip=()):
    """The meshes of a Poly Haven model with this file's materials, by the name
    of theirs. `reduce`: name part -> share of the triangles kept."""
    with bpy.data.libraries.load(os.path.join(POLY, asset, asset + ".blend"), link=False) as (source, target):
        target.objects = source.objects
    place = Matrix.Translation(loc) @ Matrix.Rotation(math.radians(yaw), 4, "Z") @ Matrix.Scale(scale, 4)
    parts = [o for o in target.objects if o and o.type == "MESH" and not any(k in o.name for k in skip)]
    for obj in parts:
        bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.update()
    for obj in parts:
        obj.modifiers.clear()
        obj.parent = None
        obj.matrix_world = place @ obj.matrix_basis
        for i, slot in enumerate(obj.data.materials):
            obj.data.materials[i] = next(m for key, m in materials.items() if key in slot.name)
        for key, share in (reduce or {}).items():
            if key in obj.name:
                mod = obj.modifiers.new("Decimate", "DECIMATE")
                mod.ratio = share
        for polygon in obj.data.polygons:
            polygon.use_smooth = True
    return parts


def export(name):
    bpy.ops.object.select_all(action="SELECT")
    for obj in bpy.context.selected_objects:
        bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(
        filepath=os.path.join(OUT, name + ".obj"),
        export_selected_objects=True, export_materials=True,
        export_pbr_extensions=True, path_mode="RELATIVE", export_uv=True,
        export_normals=True, apply_modifiers=True, export_triangulated_mesh=False,
        forward_axis="NEGATIVE_Z", up_axis="Y")
    triangles = 0
    graph = bpy.context.evaluated_depsgraph_get()
    for obj in bpy.context.selected_objects:
        triangles += sum(len(p.vertices) - 2 for p in obj.evaluated_get(graph).data.polygons)
    print("exported", name, triangles, "triangles")


# ── shared parts ────────────────────────────────────────────────────────
def arc_slats(name, radius, a0, a1, step, size, z0, z1, center, mat, tile=0.9):
    """Upright slats along the outside of an arc; size = width, depth."""
    count = int((a1 - a0) / step)
    for i in range(count + 1):
        slat = box(name, (size[0], size[1], z1 - z0), (center[0], center[1] - radius, (z0 + z1) / 2), mat,
                   tile=tile, upright=True)
        turn(slat, a0 + (a1 - a0) * i / count, (center[0], center[1], 0))


def slats(name, x0, x1, step, size, y, z0, z1, mat, tile=0.9):
    """A row of upright slats facing the camera; size = width, depth."""
    count = round((x1 - x0) / step)
    return [box(name, (size[0], size[1], z1 - z0), (x0 + (i + 0.5) * step, y, (z0 + z1) / 2), mat, tile=tile,
                upright=True) for i in range(count)]


def spotlight(m, loc, aim, size=1.0, lit=True):
    """A studio lamp under a pipe at `loc`, its barrel pointing at `aim`."""
    x, y, z = loc
    drop = 0.26 * size
    centre = Vector((x, y, z - drop))
    box("Lamp Clamp", (0.05, 0.05, 0.07), (x, y, z), m["black"])
    for side in (-1, 1):
        box("Lamp Yoke", (0.012, 0.035, drop), (x + side * 0.115 * size, y, z - drop / 2 - 0.03), m["black"])
    box("Lamp Yoke", (0.24 * size, 0.035, 0.012), (x, y, z - 0.03), m["black"])
    r, l = 0.1 * size, 0.3 * size
    parts = [lathe("Lamp Barrel", ((0.0, l * 0.42), (r * 0.8, l * 0.40), (r, l * 0.25), (r, -l * 0.42),
                                   (r * 1.12, -l * 0.44), (r * 1.12, -l * 0.58), (r * 1.02, -l * 0.58),
                                   (r * 0.92, -l * 0.46)), centre, m["black"], 20),
             cylinder("Lamp Lens", r * 0.93, 0.006, (*centre.xy, centre.z - l * 0.455),
                      m["led_white"] if lit else m["gloss"], 20)]
    to = (Vector(aim) - centre).normalized()
    m4 = (Matrix.Translation(centre) @ Vector((0, 0, -1)).rotation_difference(to).to_matrix().to_4x4()
          @ Matrix.Translation(-centre))
    for part in parts:
        part.matrix_world = m4 @ part.matrix_world


def mug(m, x, y, z, mat="ceramic"):
    lathe("Mug", ((0.0, 0.0), (0.036, 0.0), (0.040, 0.006), (0.040, 0.095), (0.037, 0.095), (0.036, 0.075),
                  (0.0, 0.074)), (x, y, z), m[mat], 28)
    handle = [(x + 0.038 + 0.026 * math.sin(math.pi * t / 8), y, z + 0.022 + 0.052 * t / 8) for t in range(9)]
    tube("Mug Handle", handle, 0.0055, m[mat], 8)


def glass(m, x, y, z):
    lathe("Glass", ((0.0, 0.0), (0.029, 0.0), (0.034, 0.105), (0.0315, 0.105), (0.0285, 0.012), (0.0, 0.012)),
          (x, y, z), m["water"], 24)


def bottle(m, x, y, z):
    lathe("Bottle", ((0.0, 0.0), (0.031, 0.0), (0.033, 0.01), (0.033, 0.135), (0.014, 0.185), (0.0135, 0.2),
                     (0.0, 0.2)), (x, y, z), m["water"], 24)
    cylinder("Bottle Cap", 0.0155, 0.022, (x, y, z + 0.209), m["lacquer"], 20)
    cylinder("Bottle Label", 0.0335, 0.05, (x, y, z + 0.085), m["paper"], 24)


def papers(m, x, y, z, yaw):
    for i, extra in enumerate((0, 4, -3)):
        turn(box("Papers", (0.21, 0.297, 0.0025), (x, y, z + 0.0015 + 0.0025 * i), m["paper"]), yaw + extra, (x, y, 0))


def tablet(m, x, y, z, yaw):
    parts = [box("Tablet", (0.25, 0.175, 0.007), (x, y, z + 0.004), m["plastic"], bevel=0.003),
             box("Tablet Glass", (0.235, 0.16, 0.001), (x, y, z + 0.0078), m["gloss"])]
    turn(parts, yaw, (x, y, 0))


def desk_mic(m, x, y, z, height=0.3):
    cylinder("Mic Base", 0.055, 0.022, (x, y, z + 0.011), m["black"], 28, bevel=0.004)
    neck = smooth_path([(x, y, z + 0.02), (x, y + 0.004, z + height * 0.55), (x, y + 0.05, z + height * 0.92),
                        (x, y + 0.11, z + height)], 5)
    tube("Mic Neck", neck, 0.0045, m["black"], 8)
    tube("Mic Head", [neck[-1], neck[-1] + Vector((0, 0.055, 0.014))], 0.010, m["graphite"], 12)


def bookshelf_row(m, rng, x0, x1, y, z, height):
    """Books of all sizes along a shelf, standing or in a pile."""
    x = x0
    while x < x1 - 0.03:
        if rng.random() < 0.1 and x1 - x > 0.3:
            top = z
            for _ in range(rng.randint(2, 4)):
                t = rng.uniform(0.018, 0.04)
                w = rng.uniform(0.2, 0.26)
                book = box("Book", (w, rng.uniform(0.15, 0.19), t), (x + 0.14, y, top + t / 2),
                           m[f"book{rng.randrange(7)}"], bevel=0.002)
                turn(book, rng.uniform(-6, 6), (x + 0.14, y, 0))
                top += t
            x += 0.3
            continue
        t, h, d = rng.uniform(0.016, 0.048), rng.uniform(0.62, 0.96) * height, rng.uniform(0.14, 0.2)
        book = box("Book", (t, d, h), (x + t / 2, y - 0.1 + d / 2, z + h / 2), m[f"book{rng.randrange(7)}"])
        box("Pages", (t * 0.72, d - 0.004, 0.002), (x + t / 2, y - 0.1 + d / 2, z + h + 0.0005), m["paper"])
        if rng.random() < 0.08:
            turn(book, -7, (x, y, z), "Y")
            x += 0.02
        x += t + 0.0015


# ── News studio ─────────────────────────────────────────────────────────
def news_room(m):
    """Walls and ceiling of the newsroom, with its lamps and the floor ring."""
    box("Back Wall", (19.4, 0.1, 5.4), (0, 5.75, 2.7), m["felt"], tile=1.2)
    for x0, x1 in ((-9.45, -4.25), (4.25, 9.45)):
        slats("Wall Slat", x0, x1, 0.13, (0.055, 0.045), 5.66, 0.12, 5.2, m["walnut"])
        box("Wall Base", (x1 - x0, 0.09, 0.12), ((x0 + x1) / 2, 5.65, 0.06), m["black"])
    for side in (-1, 1):
        box("Side Wall", (0.1, 11.0, 5.4), (side * 9.55, 0.3, 2.7), m["graphite"])
        for i in range(5):
            box("Side Panel", (0.05, 1.9, 4.3), (side * 9.47, -3.8 + i * 2.0, 2.45), m["felt"], bevel=0.015, tile=1.2)
            box("Side Light", (0.02, 0.035, 4.3), (side * 9.47, -2.8 + i * 2.0, 2.45), m["led_blue"])
    box("Ceiling", (19.4, 11.0, 0.1), (0, 0.3, 5.45), m["void"])
    for i, y in enumerate((-2.6, -0.6, 1.4, 3.4, 4.7)):
        tube("Pipe", [(-9.4, y, 4.95), (9.4, y, 4.95)], 0.025, m["black"], 10)
        for x in (-7.5, -2.5, 2.5, 7.5):
            tube("Pipe Hanger", [(x, y, 4.95), (x, y, 5.42)], 0.012, m["black"], 8)
    for x, y, aim in ((-5.6, 3.4, (-3, 1, 1)), (-3.4, 3.4, (-0.75, 1.1, 1.2)), (3.4, 3.4, (0.75, 1.1, 1.2)),
                      (5.6, 3.4, (3, 1, 1)), (-7.0, 4.7, (-7.0, 5.6, 1.5)), (7.0, 4.7, (7.0, 5.6, 1.5)),
                      (-4.4, 1.4, (-0.75, 1.1, 1.2)), (4.4, 1.4, (0.75, 1.1, 1.2)), (-1.6, 4.7, (0, 1, 1)),
                      (1.6, 4.7, (0, 1, 1))):
        spotlight(m, (x, y, 4.92), aim)
    for r in (2.95, 4.05):
        sector("Floor Inlay", r, r + 0.035, -180, 180, 0.0, 0.0025, (0.0, 2.1), m["metal"], segments=160)
    export("news_room")


def news_desk(m):
    c = (0.0, 2.6)                     # arc centre behind the desk
    span = 46.0
    sector("Plinth", 1.95, 2.33, -span + 2, span - 2, 0.0, 0.10, c, m["void"])
    sector("Floor Light", 2.33, 2.345, -span + 2, span - 2, 0.055, 0.085, c, m["led_blue"])
    sector("Body", 1.95, 2.40, -span, span, 0.10, 0.90, c, m["graphite"])
    sector("Foot Rail", 2.40, 2.47, -span, span, 0.10, 0.145, c, m["metal"], bevel=0.004)
    arc_slats("Front Slat", 2.42, -span + 0.7, span - 0.7, 1.18, (0.030, 0.045), 0.145, 0.80, c, m["oak"], 0.7)
    sector("Top Light", 2.40, 2.415, -span, span, 0.815, 0.845, c, m["led_white"])
    sector("Fascia", 1.90, 2.49, -span - 0.8, span + 0.8, 0.86, 0.945, c, m["solid"], bevel=0.006)
    sector("Fascia Gap", 1.92, 2.47, -span - 0.4, span + 0.4, 0.945, 0.952, c, m["black"])
    sector("Top", 1.85, 2.52, -span - 1.5, span + 1.5, 0.952, 1.0, c, m["marble"], tile=1.7, bevel=0.007)
    for a in (-span, span):
        side = box("End Panel", (0.03, 0.50, 0.76), (0, c[1] - 2.2, 0.48), m["solid"], bevel=0.004)
        turn(side, a, (*c, 0))
    for a in (-17, 23):
        p = (2.13 * math.sin(math.radians(a)), c[1] - 2.13 * math.cos(math.radians(a)))
        tablet(m, *p, 1.0, a + 6)
    for a, yaw in ((-24, 12), (15, -4)):
        p = (2.08 * math.sin(math.radians(a)), c[1] - 2.08 * math.cos(math.radians(a)))
        papers(m, *p, 1.0, a + yaw)
    mug(m, -1.12, 0.68, 1.0)
    mug(m, 1.24, 0.80, 1.0, "book1")
    export("news_desk")


def news_videowall(m):
    c = (0.0, -2.4)
    curved_screen("Video Wall", 7.2, -38, 38, 0.35, 3.75, c, m["screen_news"])
    for i in range(1, 12):             # the seams between the LED cabinets
        a = -38 + 76 * i / 12
        seam = box("Cabinet Seam", (0.0022, 0.002, 3.4), (0, c[1] + 7.1985, 2.05), m["void"])
        turn(seam, -a, (*c, 0))
    for z in (1.2, 2.05, 2.9):
        sector("Cabinet Seam", 7.1975, 7.1995, -38, 38, z - 0.0011, z + 0.0011, c, m["void"], concave=True, segments=96)
    sector("Wall Back", 7.24, 7.5, -38.6, 38.6, 0.0, 3.84, c, m["black"], concave=True)
    sector("Wall Base", 7.06, 7.5, -38.6, 38.6, 0.0, 0.28, c, m["graphite"], concave=True, bevel=0.006)
    sector("Base Cap", 7.03, 7.5, -38.7, 38.7, 0.28, 0.30, c, m["metal"], concave=True, bevel=0.003)
    sector("Base Light", 7.12, 7.17, -38, 38, 0.30, 0.312, c, m["led_blue"], concave=True)
    sector("Bezel Bottom", 7.17, 7.26, -38.6, 38.6, 0.30, 0.35, c, m["black"], concave=True)
    sector("Bezel Top", 7.15, 7.26, -38.6, 38.6, 3.75, 3.84, c, m["black"], concave=True, bevel=0.004)
    for a in (-38.3, 38.3):
        sector("Bezel Side", 7.15, 7.26, a - 0.3, a + 0.3, 0.30, 3.84, c, m["black"], segments=1, concave=True)
    export("news_videowall")


def news_pillar(m):
    """A portal of dark fins with light behind them, up to the ceiling."""
    box("Pillar Back", (0.86, 0.16, 5.4), (0, 0.20, 2.7), m["black"])
    for x in (-0.21, 0.0, 0.21):
        box("Pillar Light", (0.10, 0.012, 5.1), (x, 0.114, 2.7), m["led_blue"])
    for x in (-0.42, -0.315, -0.105, 0.105, 0.315, 0.42):
        box("Pillar Fin", (0.03, 0.36, 5.4), (x, -0.02, 2.7), m["graphite"], bevel=0.003)
    box("Pillar Foot", (0.94, 0.52, 0.10), (0, 0.02, 0.05), m["metal"], bevel=0.006)
    export("news_pillar")


def news_ceiling(m):
    """A lit ring hanging over the desk."""
    c = (0.0, 2.2)
    sector("Ring", 2.42, 2.58, -180, 180, 0.0, 0.16, c, m["black"], segments=160)
    sector("Ring Light", 2.405, 2.42, -180, 180, 0.03, 0.13, c, m["led_white"], segments=160)
    sector("Ring Light", 2.58, 2.595, -180, 180, 0.03, 0.13, c, m["led_white"], segments=160)
    sector("Ring Light", 2.45, 2.55, -180, 180, -0.012, 0.0, c, m["led_white"], segments=160)
    for a in (45, 135, 225, 315):
        x, y = 2.5 * math.sin(math.radians(a)), c[1] + 2.5 * math.cos(math.radians(a))
        tube("Ring Wire", [(x, y, 0.16), (x, y, 1.1)], 0.003, m["metal"], 6)
    export("news_ceiling")


# ── Daylight news studio ────────────────────────────────────────────────
def studio_room(m):
    """A curved panorama window between slat walls, under a baffle ceiling."""
    c = (0.0, -3.4)
    curved_screen("View", 11.5, -40, 40, 0.1, 4.9, c, m["morning"], 64, 0.10, 0.90)
    sector("Window Wall", 8.86, 9.12, -32.6, 32.6, 0.0, 0.50, c, m["paint"], concave=True)
    sector("Window Ledge", 8.72, 9.12, -32.6, 32.6, 0.50, 0.545, c, m["oak"], concave=True, bevel=0.005, tile=1.4)
    sector("Skirting", 8.845, 8.86, -32.6, 32.6, 0.0, 0.09, c, m["graphite"], concave=True)
    sector("Window Head", 8.86, 9.12, -32.6, 32.6, 3.86, 4.6, c, m["paint"], concave=True)
    for z in (0.565, 3.84):
        sector("Window Rail", 8.95, 9.03, -32.4, 32.4, z - 0.022, z + 0.022, c, m["black"], concave=True)
    for i in range(9):
        a = -32 + 8 * i
        bar = box("Mullion", (0.042, 0.10, 3.32), (0, c[1] + 8.99, 2.2), m["black"], bevel=0.003)
        turn(bar, -a, (*c, 0))
    for side in (-1, 1):               # the flank walls lean in towards the window
        x0, y0 = side * 4.80, 4.28
        parts = [box("Flank Wall", (4.4, 0.12, 4.6), (x0 + side * 2.2, y0 + 0.08, 2.3), m["felt"], tile=1.2),
                 box("Flank Base", (4.4, 0.05, 0.09), (x0 + side * 2.2, y0 - 0.02, 0.045), m["graphite"])]
        rows = slats("Flank Slat", 0.0, 4.4, 0.10, (0.05, 0.05), y0 - 0.005, 0.09, 4.6, m["oak"])
        for slat in rows:
            slat.matrix_world = Matrix.Translation((x0 if side > 0 else x0 - 4.4, 0, 0)) @ slat.matrix_world
        parts += rows
        if side < 0:
            parts += [box("Display Back", (1.16, 0.07, 2.26), (x0 - 1.30, y0 - 0.07, 2.02), m["black"], bevel=0.008),
                      flat_screen("Display", 1.10, 2.20, (x0 - 1.30, y0 - 0.1055, 0.92), m["screen_studio"])]
        turn(parts, side * -58, (x0, y0, 0))
    box("Ceiling", (15.0, 11.0, 0.1), (0, 0.4, 4.65), m["paint"])
    for i in range(27):
        x = -5.85 + 0.45 * i
        depth = 4.5 - 0.02 * x * x
        box("Baffle", (0.045, depth + 2.0, 0.24), (x, (depth - 2.0) / 2, 4.36), m["felt"], tile=1.2)
    for x in (-3.825, -1.125, 1.575, 4.275):
        box("Light Line", (0.07, 5.6, 0.05), (x, 1.6, 4.27), m["led_white"])
        box("Light Line Body", (0.085, 5.62, 0.07), (x, 1.6, 4.315), m["paint"])
    export("studio_room")


def studio_desk(m):
    c = (0.0, 4.3)                     # a shallow arc; the desk is centred on x = 0
    span = 19.5
    sector("Plinth", 3.56, 3.98, -span + 1, span - 1, 0.0, 0.09, c, m["void"])
    sector("Floor Light", 3.98, 3.99, -span + 1, span - 1, 0.045, 0.075, c, m["led_white"])
    sector("Body", 3.52, 4.02, -span, span, 0.09, 0.88, c, m["lacquer"], bevel=0.005)
    arc_slats("Front Slat", 4.03, -span + 2.2, span - 2.2, 0.60, (0.026, 0.028), 0.13, 0.80, c, m["oak"], 0.7)
    sector("Red Line", 3.60, 4.032, -span + 0.1, span - 0.1, 0.852, 0.866, c, m["led_red"])
    sector("Top Gap", 3.54, 4.00, -span + 0.2, span - 0.2, 0.88, 0.895, c, m["black"])
    sector("Top", 3.42, 4.12, -span - 1.2, span + 1.2, 0.895, 0.95, c, m["solid"], bevel=0.009)
    for a in (-11.5, 6.5):
        p = (3.66 * math.sin(math.radians(a)), c[1] - 3.66 * math.cos(math.radians(a)))
        papers(m, *p, 0.95, a - 4)
    for a in (-4.5, 13.5):
        p = (3.72 * math.sin(math.radians(a)), c[1] - 3.72 * math.cos(math.radians(a)))
        tablet(m, *p, 0.95, a + 8)
    mug(m, -1.06, 0.66, 0.95, "book0")
    mug(m, 1.12, 0.72, 0.95)
    export("studio_desk")


def studio_screen(m):
    """A 100-inch display on a stand; the picture is 2.2 x 1.2375 m from 1.0 m up."""
    flat_screen("Picture", 2.2, 1.2375, (0, -0.032, 1.0), m["screen_news"], 0.185, 0.815)
    for x in (-1.106, 1.106):
        box("Bezel", (0.012, 0.014, 1.2615), (x, -0.029, 1.61875), m["black"])
    for z in (0.994, 2.2435):
        box("Bezel", (2.2, 0.014, 0.012), (0, -0.029, z), m["black"])
    box("Display Body", (2.224, 0.05, 1.2615), (0, 0.004, 1.61875), m["black"], bevel=0.006)
    box("Bracket", (0.7, 0.06, 0.45), (0, 0.055, 1.55), m["graphite"])
    for x in (-0.24, 0.24):
        tube("Post", [(x, 0.10, 0.03), (x, 0.10, 1.75)], 0.03, m["metal"], 20)
    box("Foot", (1.05, 0.62, 0.03), (0, 0.08, 0.015), m["graphite"], bevel=0.008)
    export("studio_screen")


# ── Talk lounge ─────────────────────────────────────────────────────────
def lounge_room(m):
    box("Floor", (15.0, 13.0, 0.1), (0, -2.9, -0.05), m["floor"], tile=2.4)
    y, h = 3.4, 4.3
    x0, x1, z0, z1 = -6.45, -3.05, 0.42, 3.20           # the window opening
    for a, b, lo, hi in ((-7.5, x0, 0, h), (x1, 7.5, 0, h), (x0, x1, 0, z0), (x0, x1, z1, h)):
        box("Back Wall", (b - a, 0.24, hi - lo), ((a + b) / 2, y + 0.12, (lo + hi) / 2), m["plaster"], tile=2.4)
    flat_screen("City", 7.8, 4.83, (-6.7, 6.0, -0.6), m["city"])
    for side in (-1, 1):
        box("Side Wall", (0.2, 13.0, h), (side * 7.6, -2.9, h / 2), m["plaster"], tile=2.4)
        box("Skirting", (0.018, 13.0, 0.11), (side * 7.49, -2.9, 0.055), m["walnut"])
    box("Skirting", (15.0, 0.018, 0.11), (0, y - 0.009, 0.055), m["walnut"])
    box("Ceiling", (15.0, 13.0, 0.1), (0, -2.9, h + 0.05), m["plaster"], tile=2.4)
    for y0 in (2.2, -0.6, -3.4):
        box("Beam", (15.0, 0.16, 0.24), (0, y0, h - 0.12), m["walnut"], tile=1.4)
    # a low sideboard at the right wall end, with three opal pendants above
    box("Sideboard", (2.1, 0.46, 0.52), (5.35, 3.12, 0.46), m["walnut"], bevel=0.006, tile=1.2)
    for i in range(1, 3):
        box("Door Gap", (0.004, 0.004, 0.46), (4.3 + 0.7 * i, 2.889, 0.46), m["void"])
    for i in range(3):
        box("Door Pull", (0.14, 0.012, 0.010), (4.65 + 0.7 * i, 2.882, 0.655), m["brass"])
    for x in (4.45, 6.25):
        for y0 in (2.96, 3.28):
            cylinder("Sideboard Leg", 0.013, 0.20, (x, y0, 0.10), m["black"], 16)
    for x, y0, z, r in ((4.95, 2.75, 1.95, 0.15), (5.42, 2.90, 2.35, 0.12), (5.80, 2.70, 1.65, 0.12)):
        lathe("Globe", [(r * math.sin(math.pi * i / 20), -r * math.cos(math.pi * i / 20)) for i in range(21)],
              (x, y0, z), m["globe"], 36)
        cylinder("Globe Cap", 0.032, 0.05, (x, y0, z + r + 0.015), m["brass"], 24)
        tube("Cord", [(x, y0, z + r), (x, y0, h)], 0.0035, m["black"], 6)
    poly_haven("ceramic_vase_02", {"vase_02": m["vase_wide"]}, (4.72, 3.1, 0.72), 1.1)
    poly_haven("ceramic_vase_01", {"vase_01": m["vase_tall"]}, (5.02, 3.18, 0.72), 1.0)
    for i in range(3):
        box("Book", (0.27 - 0.02 * i, 0.2, 0.032), (6.0, 3.1, 0.736 + 0.032 * i), m[f"book{(3, 4, 0)[i]}"], bevel=0.002)
    export("lounge_room")


def armchair(m):
    poly_haven("modern_arm_chair_01", {"legs": m["chair_wood"], "pillow": m["chair_leather"]})
    export("lounge_armchair")


def coffee_table(m):
    poly_haven("coffee_table_round_01", {"round": m["table_round"]}, scale=0.8)
    z = 0.49 * 0.8
    for i, (size, k) in enumerate((((0.30, 0.23, 0.030), 3), ((0.27, 0.21, 0.024), 4), ((0.22, 0.16, 0.022), 5))):
        low = z + (0.0, 0.030, 0.054)[i]
        turn(box("Book", size, (-0.20, 0.10, low + size[2] / 2), m[f"book{k}"], bevel=0.002), (12, 4, -14)[i],
             (-0.20, 0.10, 0))
    poly_haven("ceramic_vase_02", {"vase_02": m["vase_wide"]}, (0.12, 0.16, z), 0.62)
    mug(m, -0.24, -0.20, z)
    mug(m, 0.27, -0.16, z)
    export("lounge_coffee_table")


def rug(m):
    box("Rug", (4.6, 3.3, 0.016), (0, 0, 0.008), m["rug"], bevel=0.006, tile=1.1)
    export("lounge_rug")


def slat_wall(m):
    rng = random.Random(7)
    box("Back Panel", (6.4, 0.10, 3.3), (0, 0.10, 1.65), m["felt"], tile=1.2)
    slats("Slat", -3.18, 0.60, 0.09, (0.045, 0.05), 0.025, 0.10, 3.3, m["oak"])
    box("Slat Lip", (3.8, 0.10, 0.10), (-1.29, 0.0, 0.05), m["walnut"], tile=1.2)
    box("Slat Light", (3.74, 0.016, 0.012), (-1.29, 0.005, 0.107), m["led_warm"])
    x0, x1, depth = 0.70, 3.18, 0.34
    y = 0.05 - depth / 2
    box("Shelf Back", (x1 - x0, 0.02, 3.2), ((x0 + x1) / 2, 0.045, 1.65), m["walnut"], tile=1.2)
    for x in (x0, (x0 + x1) / 2, x1):
        box("Shelf Side", (0.035, depth, 3.25), (x, y, 1.65), m["walnut"], tile=1.2, bevel=0.002, upright=True)
    levels = (0.06, 0.50, 0.94, 1.38, 1.82, 2.26, 2.70)
    for z in (*levels, 3.255):
        box("Shelf", (x1 - x0, depth, 0.032), ((x0 + x1) / 2, y, z), m["walnut"], tile=1.2, bevel=0.002)
    mid = (x0 + x1) / 2
    vases = (("ceramic_vase_01", "vase_01", "vase_tall"), ("ceramic_vase_02", "vase_02", "vase_wide"))
    for j, z in enumerate(levels):
        for k, (a, b) in enumerate(((x0 + 0.03, mid - 0.03), (mid + 0.03, x1 - 0.03))):
            box("Shelf Light", (b - a, 0.012, 0.010), ((a + b) / 2, 0.022, (levels[j + 1] if j < 6 else 3.255) - 0.022),
                m["led_warm"])
            base = z + 0.016
            style = (j * 2 + k * 3 + 1) % 4
            if style == 0:             # an ornament on its own
                asset, key, mat = vases[(j + k) % 2]
                poly_haven(asset, {key: m[mat]}, (rng.uniform(a + 0.35, b - 0.35), y, base), 0.85)
                bookshelf_row(m, rng, a, a + 0.26, y, base, 0.33)
            elif style == 1:
                bookshelf_row(m, rng, a, b - 0.25, y, base, 0.34)
                asset, key, mat = vases[k]
                poly_haven(asset, {key: m[mat]}, (b - 0.13, y, base), 0.62)
            elif style == 2:
                bookshelf_row(m, rng, a + 0.4, b, y, base, 0.33)
                lathe("Bowl", ((0.0, 0.0), (0.05, 0.0), (0.12, 0.07), (0.113, 0.07), (0.045, 0.012), (0.0, 0.012)),
                      (a + 0.19, y, base), m["ceramic"], 36)
            else:
                bookshelf_row(m, rng, a, b, y, base, 0.35)
    export("lounge_slat_wall")


def floor_lamp(m):
    cylinder("Base", 0.19, 0.05, (0, 0, 0.025), m["marble"], 64, bevel=0.006, tile=0.6)
    tube("Arc", smooth_path([(0, 0, 0.05), (0, 0, 0.9), (0.06, 0, 1.55), (0.38, 0, 2.02), (0.85, 0, 2.06),
                             (1.15, 0, 1.86)], 10), 0.011, m["brass"], 16)
    lathe("Shade", [(0.21 * math.sin(math.radians(a)), 0.15 * math.cos(math.radians(a)))
                    for a in (90, 80, 70, 60, 50, 40, 30, 20, 10, 0)], (1.15, 0, 1.70), m["black"], 56)
    lathe("Shade Inside", [(0.205 * math.sin(math.radians(a)), 0.145 * math.cos(math.radians(a)))
                           for a in (0, 20, 40, 60, 75, 90)], (1.15, 0, 1.70), m["brass"], 56)
    lathe("Bulb", [(0.055 * math.sin(math.pi * i / 12), -0.055 * math.cos(math.pi * i / 12)) for i in range(13)],
          (1.15, 0, 1.745), m["globe"], 24)
    export("lounge_floor_lamp")


def plant(m):
    poly_haven("potted_plant_01", {"leaves": m["tall_leaves"], "pot": m["tall_pot"]}, scale=1.45,
               reduce={"pebbles": 0.08, "stem": 0.4, "leaves": 0.6})
    export("lounge_plant")


def plant_low(m):
    poly_haven("potted_plant_02", {"leaves": m["low_leaves"], "pot": m["low_pot"]}, scale=1.15,
               reduce={"dirt": 0.05})
    export("lounge_plant_low")


def window(m):
    """The frame of the lounge's window (its opening is 3.4 x 2.78 m from 0.42 m
    up, the wall's face at y = 0) with curtains; the city is in the room model."""
    w, z0, z1 = 3.4, 0.42, 3.20
    box("Sill", (w + 0.12, 0.30, 0.045), (0, 0.06, z0 + 0.0), m["walnut"], bevel=0.005, tile=1.2)
    for x in (-w / 2 + 0.03, w / 2 - 0.03):
        box("Jamb", (0.06, 0.09, z1 - z0), (x, 0.15, (z0 + z1) / 2), m["black"], bevel=0.003)
    for z in (z0 + 0.05, z1 - 0.03):
        box("Rail", (w, 0.09, 0.06), (0, 0.15, z), m["black"], bevel=0.003)
    for x in (-w / 6, w / 6):
        box("Mullion", (0.045, 0.07, z1 - z0), (x, 0.15, (z0 + z1) / 2), m["black"], bevel=0.003)
    box("Transom", (w, 0.06, 0.035), (0, 0.15, 2.45), m["black"], bevel=0.003)
    tube("Curtain Rail", [(-w / 2 - 0.55, -0.11, 3.42), (w / 2 + 0.55, -0.11, 3.42)], 0.014, m["brass"], 14)
    for side in (-1, 1):
        a, b = sorted((side * (w / 2 + 0.50), side * (w / 2 - 0.22)))
        drape("Curtain", a, b, -0.11, 0.015, 3.41, m["cream"], pleat=0.115, depth=0.045, seed=3 + side)
    export("lounge_window")


# ── Conference stage ────────────────────────────────────────────────────
def stage_room(m):
    drape("Backdrop", -13.0, 13.0, 4.45, 0.02, 7.6, m["velvet"], pleat=0.24, depth=0.085, seed=11)
    for side in (-1, 1):
        wing = drape("Wing", -2.4, 2.4, 0.0, 0.02, 7.6, m["velvet"], pleat=0.24, depth=0.085, seed=20 + side)
        wing.matrix_world = Matrix.Translation((side * 7.9, 2.9, 0)) @ Matrix.Rotation(math.radians(side * -38), 4, "Z")
    box("Ceiling", (27.0, 18.0, 0.1), (0, -4.2, 7.7), m["void"])
    export("stage_room")


def stage_riser(m):
    w, front, back, h = 9.0, -1.6, 2.6, 0.44
    depth, mid = back - front, (front + back) / 2
    box("Deck", (w - 0.08, depth - 0.08, h - 0.06), (0, mid, (h - 0.06) / 2), m["void"])
    box("Deck Top", (w - 0.04, depth - 0.04, 0.03), (0, mid, h - 0.015), m["graphite"])
    box("Edge Trim", (w, 0.035, 0.045), (0, front + 0.0175, h - 0.0225), m["metal"], bevel=0.003)
    for side in (-1, 1):
        box("Edge Trim", (0.035, depth, 0.045), (side * (w / 2 - 0.0175), mid, h - 0.0225), m["metal"], bevel=0.003)
    for i in range(7):                 # front panels with fine joints
        if i != 3:
            box("Front Panel", (w / 7 - 0.012, 0.02, 0.29), (-w / 2 + (i + 0.5) * w / 7, front + 0.045, 0.185),
                m["graphite"], bevel=0.003)
    box("Edge Light", (w - 0.06, 0.012, 0.016), (0, front + 0.040, h - 0.056), m["led_magenta"])
    for i in range(2):
        z = h - 0.147 * (i + 1)
        y = front - 0.16 - i * 0.32
        box("Step", (1.8, 0.32, z), (0, y, z / 2), m["graphite"], bevel=0.003)
        box("Step Edge", (1.8, 0.022, 0.022), (0, y - 0.151, z - 0.010), m["metal"], bevel=0.002)
    export("stage_riser")


def lectern(m):
    """A slim lectern: an oak front on a black frame under a tilted top."""
    box("Foot", (0.66, 0.50, 0.024), (0, 0.02, 0.012), m["graphite"], bevel=0.006)
    box("Stem", (0.40, 0.20, 1.02), (0, 0.06, 0.53), m["graphite"], bevel=0.006)
    front = box("Front", (0.60, 0.028, 1.02), (0, -0.10, 0.57), m["oak"], tile=0.9, bevel=0.004)
    turn(front, -4, (0, -0.10, 0.06), "X")
    light = box("Light Line", (0.60, 0.010, 0.010), (0, -0.118, 0.80), m["led_magenta"])
    turn(light, -4, (0, -0.10, 0.06), "X")
    top = [box("Top", (0.68, 0.48, 0.030), (0, 0.02, 1.10), m["walnut"], bevel=0.006, tile=0.9),
           box("Lip", (0.68, 0.014, 0.022), (0, 0.253, 1.124), m["metal"], bevel=0.002),
           box("Notes", (0.21, 0.297, 0.004), (-0.07, 0.05, 1.117), m["paper"])]
    turn(top, -12, (0, 0.02, 1.10), "X")
    for x in (-0.21, 0.21):
        neck = smooth_path([(x, -0.14, 1.12), (x, -0.13, 1.28), (x * 0.8, -0.06, 1.42), (x * 0.55, 0.05, 1.47)], 6)
        tube("Mic Neck", neck, 0.0045, m["black"], 8)
        tube("Mic Head", [neck[-1], neck[-1] + Vector((-x * 0.12, 0.06, 0.008))], 0.011, m["graphite"], 12)
    export("stage_lectern")


def screen_frame(m):
    """A 5.2 x 2.925 m screen from 1.25 m up, showing the event's look when no
    slides are on it."""
    w, h, z = 5.2, 2.925, 1.25
    flat_screen("Picture", w, h, (0, -0.010, z), m["screen_event"])
    for x in (-(w / 2 + 0.02), w / 2 + 0.02):
        box("Frame Side", (0.04, 0.05, h + 0.08), (x, 0.0, z + h / 2), m["black"], bevel=0.003)
    for zz in (z - 0.02, z + h + 0.02):
        box("Frame Edge", (w, 0.05, 0.04), (0, 0.0, zz), m["black"], bevel=0.003)
    box("Back Shroud", (w, 0.05, h), (0, 0.03, z + h / 2), m["void"])
    for x in (-1.9, 1.9):
        box("Upright", (0.08, 0.08, z + 1.0), (x, 0.10, (z + 1.0) / 2), m["black"], bevel=0.004)
        box("Foot", (0.12, 0.8, 0.03), (x, 0.10, 0.015), m["black"], bevel=0.005)
    export("stage_screen_frame")


def led_column(m):
    flat_screen("Picture", 1.3, 3.6, (0, -0.062, 0.16), m["screen_stage"])
    box("Cabinet", (1.324, 0.12, 3.624), (0, 0.0, 1.96), m["black"], bevel=0.004)
    for i in range(1, 6):
        box("Cabinet Seam", (1.3, 0.001, 0.0022), (0, -0.0628, 0.16 + 0.6 * i), m["void"])
    box("Foot", (1.36, 0.5, 0.148), (0, 0.04, 0.074), m["graphite"], bevel=0.008)
    export("stage_led_column")


def panel_table(m):
    box("Top", (2.7, 0.76, 0.035), (0, 0, 0.7425), m["walnut"], bevel=0.005, tile=1.1)
    box("Top Edge", (2.62, 0.68, 0.02), (0, 0, 0.715), m["black"])
    box("Body", (2.52, 0.03, 0.62), (0, -0.285, 0.395), m["graphite"])
    slats("Front Slat", -1.26, 1.26, 0.056, (0.030, 0.026), -0.312, 0.085, 0.705, m["oak"], 0.7)
    for side in (-1, 1):
        box("Side", (0.035, 0.62, 0.705), (side * 1.277, -0.005, 0.3525), m["graphite"], bevel=0.003)
    box("Skirt Light", (2.5, 0.012, 0.012), (0, -0.320, 0.072), m["led_magenta"])
    for i, x in enumerate((-0.80, 0.0, 0.80)):
        desk_mic(m, x - 0.05, -0.16, 0.76, 0.27)
        glass(m, x + 0.27, -0.12, 0.76)
        if i != 1:
            bottle(m, x + 0.36, -0.06, 0.76)
        papers(m, x - 0.02, 0.17, 0.76, (4, -7, 3)[i])
        card = bmesh.new()             # a folded name card
        p = [card.verts.new((x - 0.32 + dx, -0.27 + dy, 0.76 + dz)) for dx, dy, dz in (
            (-0.11, -0.035, 0), (0.11, -0.035, 0), (0.11, 0, 0.085), (-0.11, 0, 0.085), (0.11, 0.035, 0),
            (-0.11, 0.035, 0))]
        card.faces.new((p[0], p[1], p[2], p[3]))
        card.faces.new((p[3], p[2], p[4], p[5]))
        finish(mesh_object("Name Card", card), m["paper"])
    export("panel_table")


def stage_chair(m):
    """A conference chair: an upholstered bucket on a slim metal frame."""
    bm = bmesh.new()
    rows = []
    for t in range(15):                # seat to back, one swept section
        s = t / 14
        if s < 0.5:
            y, z = -0.24 + s / 0.5 * 0.40, 0.46 - 0.015 * math.sin(math.pi * s / 0.5)
        else:
            u = (s - 0.5) / 0.5
            a = min(u / 0.3, 1.0) * math.radians(80)
            y, z = 0.16 + 0.11 * math.sin(a) + max(u - 0.3, 0) * 0.09, 0.46 + 0.11 * (1 - math.cos(a)) + max(u - 0.3, 0) * 0.50
        width = 0.245 - 0.03 * max(s - 0.6, 0) / 0.4
        curl = 0.035 + 0.05 * max(s - 0.45, 0)
        row = []
        for k in range(13):
            q = k / 12 * 2 - 1
            lift = curl * abs(q) ** 2.6
            up = (0, -lift, 0) if s > 0.62 else (0, 0, lift)
            row.append(bm.verts.new((q * width, y + up[1], z + up[2])))
        rows.append(row)
    for a, b in zip(rows, rows[1:]):
        for k in range(12):
            bm.faces.new((a[k], a[k + 1], b[k + 1], b[k]))
    shell = finish(mesh_object("Shell", bm), m["felt"], tile=0.8)
    thick = shell.modifiers.new("Upholstery", "SOLIDIFY")
    thick.thickness, thick.offset = 0.045, 0.0
    soft = shell.modifiers.new("Soft Edge", "BEVEL")
    soft.width, soft.segments, soft.limit_method = 0.016, 3, "ANGLE"
    for side in (-1, 1):
        x = side * 0.20
        tube("Frame", smooth_path([(side * 0.23, -0.25, 0.0), (x, -0.19, 0.38), (x, -0.12, 0.425), (x, 0.10, 0.425),
                                   (x, 0.17, 0.38), (side * 0.23, 0.27, 0.0)], 6), 0.010, m["metal"], 12)
    for y in (-0.10, 0.09):
        tube("Cross Bar", [(-0.20, y, 0.425), (0.20, y, 0.425)], 0.009, m["metal"], 10)
    export("stage_chair")


def moving_head(m, x, y, z, tilt, pan, lens):
    """A moving-head lamp hanging from the truss."""
    box("Head Base", (0.30, 0.26, 0.10), (x, y, z - 0.05), m["black"], bevel=0.012)
    parts = [box("Head Arm", (0.035, 0.16, 0.30), (x + side * 0.15, y, z - 0.24), m["black"], bevel=0.012)
             for side in (-1, 1)]
    barrel = [lathe("Head", ((0.0, 0.17), (0.075, 0.165), (0.115, 0.10), (0.12, -0.06), (0.105, -0.17),
                             (0.092, -0.17), (0.088, -0.15)), (x, y, z - 0.30), m["black"], 28),
              cylinder("Head Lens", 0.09, 0.008, (x, y, z - 0.452), m[lens], 28)]
    turn(barrel, tilt, (x, y, z - 0.30), "X")
    turn(parts + barrel, pan, (x, y, 0))


def stage_truss(m):
    """A box truss across the stage with a row of moving heads."""
    length, s = 10.0, 0.3
    for y in (-s / 2, s / 2):
        for z in (0.0, s):
            tube("Chord", [(-length / 2, y, z), (length / 2, y, z)], 0.024, m["metal"], 14)
    bays = int(length / 0.4)
    for i in range(bays):
        a, b = -length / 2 + i * 0.4, -length / 2 + (i + 1) * 0.4
        flip = i % 2 == 0
        for y in (-s / 2, s / 2):
            tube("Brace", [(a, y, 0.0 if flip else s), (b, y, s if flip else 0.0)], 0.009, m["metal"], 8)
        for z in (0.0, s):
            tube("Brace", [(a, -s / 2 if flip else s / 2, z), (b, s / 2 if flip else -s / 2, z)], 0.009, m["metal"], 8)
    for side in (-1, 1):
        tube("Hoist Chain", [(side * 3.6, 0, s), (side * 3.6, 0, 1.75)], 0.012, m["black"], 8)
    for i, x in enumerate((-4.2, -2.52, -0.84, 0.84, 2.52, 4.2)):
        moving_head(m, x, 0.0, -0.03, -34, -x * 5, ("led_magenta", "led_white", "led_blue")[(i if i < 3 else 5 - i)])
    export("stage_truss")


BUILDERS = {
    "news": (news_room, news_desk, news_videowall, news_pillar, news_ceiling),
    "studio": (studio_room, studio_desk, studio_screen),
    "lounge": (lounge_room, armchair, coffee_table, rug, slat_wall, floor_lamp, plant, plant_low, window),
    "stage": (stage_room, stage_riser, lectern, screen_frame, led_column, panel_table, stage_chair, stage_truss),
}

for group, builders in BUILDERS.items():
    for build in builders:
        if not ONLY or group in ONLY or build.__name__ in ONLY:
            reset()
            build(palette())
print("models written to", OUT)
