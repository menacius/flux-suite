"""Builds the 3D models of the built-in Virtual Sets in Blender.

Run with Blender 4.2 or later (tested with 4.5 LTS and 5.3):

    blender -b --factory-startup --python build_models.py -- <models folder> <Poly Haven folder> [model...]

The lounge's armchair, the plants, the round table, the vases, the walnut and
the drawer cabinet, the television, the boombox, the ukulele and the basket are
Poly Haven models (CC0); everything else is built here.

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


def repainted(name, color, base, strength=1.0, rough=None):
    """A scanned surface in another colour, or as matt as `rough`."""
    return material(name, tex=color + ".jpg", normal=base + "_normal.jpg", normal_strength=strength,
                    rough=rough, rough_tex=None if rough else base + "_roughness.jpg")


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
        "screen_centre": material("Centre Wall", (0.0, 0.0, 0.0), 1.0, emit_tex="led_centre.jpg", emit_strength=0.9),
        "screen_ribbon": material("Header Screen", (0.0, 0.0, 0.0), 1.0, emit_tex="led_ribbon.jpg", emit_strength=0.9),
        "screen_affairs": material("Affairs Wall", (0.0, 0.0, 0.0), 1.0, emit_tex="led_affairs.jpg", emit_strength=0.9),
        "screen_agency": material("Agency Screens", (0.0, 0.0, 0.0), 1.0, emit_tex="led_agency.jpg", emit_strength=0.8),
        "office_wall": material("Office Wall", (0.20, 0.23, 0.28), 0.85),
        "panel_blue": material("Panel Blue", (0.02, 0.04, 0.09), 0.5, emit=(0.03, 0.16, 0.62), emit_strength=0.8),
        "panel_red": material("Panel Red", (0.09, 0.02, 0.02), 0.5, emit=(0.62, 0.035, 0.045), emit_strength=0.8),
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
        "brick": scanned("Brick Wall", "brick_warm", 1.0),
        "parquet": scanned("Herringbone Parquet", "parquet", 0.7),
        "olive": repainted("Olive Plaster", "plaster_olive", "plaster"),
        "sand": repainted("Sand Plaster", "plaster_sand", "plaster"),
        "rust": repainted("Rust Fabric", "fabric_rust", "fabric_cream", 0.7, 0.92),
        "mustard": repainted("Mustard Fabric", "fabric_mustard", "fabric_cream", 0.7, 0.92),
        "rug_clay": repainted("Clay Rug", "rug_clay", "lounge_rug"),
        "cognac": scanned("Cognac Leather", "leather_cognac", 0.8),
        "cabinet": scanned("Walnut Cabinet", "cabinet_walnut"),
        "drawers": scanned("Drawer Cabinet", "cabinet_drawers", metal="cabinet_drawers_metallic.jpg"),
        "television": scanned("Television", "television", metal="television_metallic.jpg"),
        "tv_picture": material("Television Picture", (0.0, 0.0, 0.0), 0.12, emit_tex="podcast_television.jpg", emit_strength=0.8),
        "boombox": scanned("Boombox", "boombox", metal="boombox_metallic.jpg"),
        "speakers": material("Boombox Speakers", tex="boombox_speakers.jpg", rough_tex="boombox_speakers_roughness.jpg"),
        "ukulele": scanned("Ukulele", "ukulele", metal="ukulele_metallic.jpg"),
        "basket": scanned("Wicker Basket", "basket"),
        "succulent": scanned("Succulent", "succulent"),
        "prints": material("Prints", rough=0.75, tex="podcast_prints.jpg"),
        "painting": material("Framed Screen", (0.0, 0.0, 0.0), 0.55, emit_tex="podcast_painting.jpg", emit_strength=0.55),
        "garden": material("Garden View", (0.0, 0.0, 0.0), 1.0, emit_tex="garden_view.jpg", emit_strength=1.8),
        "shade": material("Linen Shade", (0.80, 0.70, 0.55), 0.95, emit=(1.0, 0.56, 0.25), emit_strength=1.15),
        "bulb": material("Warm Bulb", (0.9, 0.8, 0.6), 0.4, emit=(1.0, 0.66, 0.34), emit_strength=6.0),
        "white_wall": material("Warm White", (0.74, 0.70, 0.63), 0.9),
        "iron": material("Powder-coated Iron", (0.030, 0.029, 0.028), 0.55),
        "foam": material("Microphone Foam", (0.020, 0.020, 0.021), 0.98),
        "vinyl": material("Vinyl", (0.012, 0.012, 0.013), 0.22),
        "glaze_green": material("Green Glaze", (0.045, 0.10, 0.075), 0.16),
        "glaze_clay": material("Clay Glaze", (0.42, 0.17, 0.085), 0.42),
        "glaze_cream": material("Cream Glaze", (0.66, 0.58, 0.45), 0.30),
        "paint_green": material("Green Paint", (0.085, 0.125, 0.085), 0.55),
        "paint_cream": material("Cream Paint", (0.60, 0.51, 0.38), 0.55),
        "leaf": material("Strelitzia Leaf", (0.045, 0.115, 0.032), 0.42),
        "stalk": material("Strelitzia Stalk", (0.11, 0.17, 0.05), 0.55),
        "soil": material("Potting Soil", (0.035, 0.024, 0.016), 0.98),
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


# ── News centre ─────────────────────────────────────────────────────────
def office_desk(m, x, y, rng):
    """A journalist's place seen from behind: two lit monitors, a chair."""
    box("Office Top", (1.75, 0.80, 0.03), (x, y, 0.735), m["solid"], bevel=0.004)
    for side in (-1, 1):
        box("Office Leg", (0.04, 0.72, 0.72), (x + side * 0.82, y, 0.36), m["graphite"])
    box("Office Screen Wall", (1.75, 0.03, 0.42), (x, y + 0.40, 0.92), m["felt"], tile=1.2)
    for side in (-1, 1):
        px, yaw = x + side * 0.33, side * -9
        u = rng.randrange(5) / 5
        parts = [box("Monitor", (0.60, 0.03, 0.35), (px, y + 0.18, 1.06), m["black"], bevel=0.004),
                 flat_screen("Monitor Picture", 0.58, 0.33, (px, y + 0.163, 0.895),
                             m["screen_agency"], u, u + 0.2),
                 box("Monitor Neck", (0.05, 0.03, 0.16), (px, y + 0.21, 0.83), m["black"]),
                 box("Monitor Foot", (0.22, 0.16, 0.012), (px, y + 0.20, 0.756), m["black"])]
        turn(parts, yaw, (px, y + 0.18, 0))
    box("Keyboard", (0.42, 0.13, 0.015), (x - 0.05, y - 0.16, 0.757), m["plastic"])
    if rng.random() < 0.6:
        mug(m, x + 0.62, y - 0.1, 0.75, rng.choice(("ceramic", "book0", "book1")))
    if rng.random() < 0.7:
        papers(m, x - 0.6, y - 0.1, 0.75, rng.uniform(-20, 20))
    cx, cy = x + rng.uniform(-0.25, 0.25), y - 0.72
    parts = [box("Chair Seat", (0.48, 0.46, 0.07), (cx, cy, 0.47), m["graphite"], bevel=0.02),
             box("Chair Back", (0.45, 0.05, 0.52), (cx, cy - 0.25, 0.84), m["graphite"], bevel=0.02),
             cylinder("Chair Post", 0.028, 0.38, (cx, cy, 0.25), m["metal"], 16)]
    parts += [turn(box("Chair Foot", (0.03, 0.30, 0.03), (cx, cy + 0.15, 0.07), m["black"]), 72 * i, (cx, cy, 0))
              for i in range(5)]
    turn(parts, rng.uniform(-25, 25), (cx, cy, 0))


def wall_clock(m, x, y, z, hour, minute, r=0.21):
    disc = [cylinder("Clock Rim", r, 0.04, (x, y, z), m["metal"], 48),
            cylinder("Clock Face", r * 0.93, 0.044, (x, y, z), m["lacquer"], 48)]
    turn(disc, 90, (x, y, z), "X")
    for i in range(12):
        turn(box("Clock Mark", (0.010, 0.004, 0.035), (x, y - 0.024, z + r * 0.78), m["void"]), 30 * i, (x, y, z), "Y")
    for length, width, angle in ((0.50, 0.016, 30 * hour + minute / 2), (0.74, 0.011, 6 * minute)):
        turn(box("Clock Hand", (width, 0.004, r * length), (x, y - 0.028, z + r * length / 2), m["void"]), angle,
             (x, y, z), "Y")


def centre_room(m):
    """The studio before a working newsroom, with a glazed front between them."""
    rng = random.Random(24)
    glass_y, back = 4.7, 12.4
    # The newsroom.
    box("Newsroom Back Wall", (19.0, 0.12, 4.6), (0, back + 0.06, 2.3), m["office_wall"])
    for side in (-1, 1):
        box("Newsroom Side Wall", (0.12, back - glass_y + 0.2, 4.6), (side * 8.6, (back + glass_y) / 2, 2.3), m["office_wall"])
    for i in range(5):                 # displays of agencies and channels
        x = -5.0 + 2.5 * i
        box("Agency Display", (2.26, 0.06, 1.29), (x, back - 0.04, 2.05), m["black"], bevel=0.005)
        flat_screen("Agency Picture", 2.2, 1.2375, (x, back - 0.0715, 1.431),
                    m["screen_agency"], i / 5, (i + 1) / 5)
    for x, hour, minute in ((-3.75, 20, 0), (-1.25, 18, 0), (1.25, 13, 0), (3.75, 3, 0)):
        wall_clock(m, x, back - 0.03, 3.05, hour % 12, minute)
    for row in range(3):
        for x in (-6.3, -4.4, -2.5, 2.5, 4.4, 6.3) if row % 2 else (-5.4, -3.5, -1.6, 1.6, 3.5, 5.4):
            office_desk(m, x, 6.7 + 1.85 * row, rng)
    for x in (-7.4, 7.4):
        for y in (6.6, 10.2):
            cylinder("Column", 0.24, 4.6, (x, y, 2.3), m["paint"], 40)
    box("Newsroom Ceiling", (19.0, back - glass_y, 0.1), (0, (back + glass_y) / 2, 4.05), m["paint"])
    for y in (5.9, 7.7, 9.5, 11.3):
        box("Newsroom Light", (13.5, 0.09, 0.04), (0, y, 3.98), m["led_white"])
    # The glazed front, slim black frames up to the header.
    for i in range(11):
        box("Front Mullion", (0.05, 0.12, 3.05), (-6.5 + 1.3 * i, glass_y, 1.525), m["black"], bevel=0.003)
    for z, h in ((0.06, 0.12), (2.98, 0.10)):
        box("Front Rail", (13.05, 0.14, h), (0, glass_y, z), m["black"], bevel=0.003)
    box("Header Body", (13.4, 0.36, 1.22), (0, glass_y - 0.02, 3.64), m["black"], bevel=0.006)
    flat_screen("Header Picture", 13.2, 1.05, (0, glass_y - 0.202, 3.72 - 0.525), m["screen_ribbon"])
    box("Header Light", (13.3, 0.02, 0.022), (0, glass_y - 0.21, 3.055), m["led_red"])
    # The wall above the header, up to the studio's ceiling.
    box("Header Wall", (15.0, 0.12, 1.2), (0, glass_y + 0.16, 4.75), m["graphite"])
    # Flanks of the studio.
    for side in (-1, 1):
        parts = [box("Flank Wall", (6.6, 0.12, 5.2), (side * 9.8, glass_y + 0.02, 2.6), m["graphite"])]
        for i in range(8):
            x = side * (6.95 + 0.72 * i)
            parts += [box("Flank Panel", (0.62, 0.07, 4.9), (x, glass_y - 0.07, 2.55), m["walnut"], bevel=0.006, tile=1.4,
                          upright=True),
                      box("Flank Light", (0.028, 0.02, 4.9), (x + side * 0.36, glass_y - 0.05, 2.55),
                          m["led_white" if i % 3 else "led_red"])]
        turn(parts, side * -52, (side * 6.6, glass_y, 0))
    box("Studio Ceiling", (22.0, 12.6, 0.1), (0, -1.6, 5.25), m["void"])
    for y in (-2.6, -0.4, 1.8, 3.7):
        tube("Pipe", [(-9.0, y, 4.85), (9.0, y, 4.85)], 0.025, m["black"], 10)
        for x in (-6, -2, 2, 6):
            tube("Pipe Hanger", [(x, y, 4.85), (x, y, 5.2)], 0.012, m["black"], 8)
    for x, y, aim in ((-5.0, 1.8, (-1.4, 1.1, 1.1)), (-2.6, 3.7, (-1.4, 1.1, 1.1)), (0.6, 3.7, (-0.3, 1.1, 1.1)),
                      (2.4, 1.8, (-0.3, 1.1, 1.1)), (4.8, 1.8, (2.0, 2.2, 1.2)), (-6.5, 3.7, (-7.5, 4.4, 1.5)),
                      (6.5, 3.7, (7.5, 4.4, 1.5)), (3.4, 3.7, (2.0, 2.2, 1.2))):
        spotlight(m, (x, y, 4.82), aim)
    # A low round stage under the desk, with a line of light.
    c = (-0.9, 0.95)
    sector("Stage Deck", 0.02, 3.02, -180, 180, 0.0, 0.055, c, m["gloss"], segments=160)
    sector("Stage Light", 3.02, 3.034, -180, 180, 0.012, 0.030, c, m["led_red"], segments=160)
    sector("Stage Rim", 2.96, 3.03, -180, 180, 0.040, 0.060, c, m["metal"], segments=160)
    export("centre_room")


def centre_desk(m):
    """An arrow-shaped desk whose two wings carry screens."""
    def outline(front, back, wide):
        return [(-wide, 0.45 - front), (0, -0.05 - front), (wide, 0.45 - front), (wide - 0.14, 1.0 + back),
                (0, 0.55 + back), (-wide + 0.14, 1.0 + back)]
    slab("Plinth", outline(-0.10, -0.08, 1.78), 0.0, 0.08, m["void"])
    slab("Body", outline(0.0, -0.03, 1.88), 0.08, 0.90, m["lacquer"], bevel=0.006)
    slab("Top Gap", outline(-0.015, -0.03, 1.87), 0.90, 0.915, m["led_red"])
    slab("Top", outline(0.07, 0.02, 1.98), 0.915, 0.965, m["gloss"], bevel=0.008)
    tilt = math.degrees(math.atan2(0.5, 1.9))
    for side in (-1, 1):
        a = side * tilt
        x, y = side * 0.94, 0.45 - 0.5 * (1 - 0.94 / 1.88)
        n = (math.sin(math.radians(a)), -math.cos(math.radians(a)))
        at = (x + n[0] * 0.012, y + n[1] * 0.012)
        parts = [box("Wing Frame", (1.72, 0.03, 0.56), (*at, 0.50), m["black"], bevel=0.004),
                 flat_screen("Wing Picture", 1.68, 0.52, (at[0], at[1] - 0.017, 0.24), m["screen_ribbon"],
                             0.12 if side < 0 else 0.52, 0.48 if side < 0 else 0.88)]
        turn(parts, a, (*at, 0))
    for x, y, yaw in ((-1.05, 0.62, 12), (0.42, 0.42, -10)):
        papers(m, x, y, 0.965, yaw)
    for x, y, yaw in ((-0.52, 0.44, 10), (1.02, 0.60, -14)):
        tablet(m, x, y, 0.965, yaw)
    mug(m, -1.45, 0.68, 0.965)
    mug(m, 1.44, 0.68, 0.965)
    export("centre_desk")


def centre_screen(m):
    """The presenter's screen, 3.0 x 1.6875 m from 0.75 m up, on the floor."""
    flat_screen("Picture", 3.0, 1.6875, (0, -0.064, 0.75), m["screen_centre"])
    box("Cabinet", (3.05, 0.11, 1.74), (0, -0.007, 1.594), m["black"], bevel=0.006)
    box("Base", (3.05, 0.42, 0.66), (0, 0.05, 0.33), m["graphite"], bevel=0.008)
    box("Base Light", (3.0, 0.012, 0.018), (0, -0.166, 0.60), m["led_red"])
    box("Back Frame", (2.6, 0.16, 1.5), (0, 0.12, 1.5), m["void"])
    export("centre_screen")


# ── Current affairs ─────────────────────────────────────────────────────
def affairs_room(m):
    """A curved wall with the main screen, windows on the city and lit panels."""
    c = (0.0, -0.5)
    height = 5.3
    curved_screen("Main Picture", 6.0, -29, 29, 0.75, 3.25, c, m["screen_affairs"])
    sector("Main Back", 6.03, 6.25, -29.5, 29.5, 0.0, 3.46, c, m["black"], concave=True)
    sector("Main Base", 5.82, 6.25, -29.5, 29.5, 0.0, 0.62, c, m["walnut"], concave=True, bevel=0.006, tile=1.4)
    sector("Base Light", 5.90, 5.915, -29.3, 29.3, 0.62, 0.64, c, m["led_warm"], concave=True)
    sector("Main Edge", 5.94, 6.05, -29.5, 29.5, 3.25, 3.32, c, m["black"], concave=True, bevel=0.004)
    sector("Fascia", 5.86, 6.25, -78, 78, 3.42, height, c, m["graphite"], concave=True, segments=96)
    sector("Fascia Light", 5.90, 5.915, -78, 78, 3.395, 3.42, c, m["led_white"], concave=True, segments=96)
    for side in (-1, 1):
        # A window on the city between the screen and the panels.
        lo, hi = sorted((side * 30.5, side * 47.5))
        curved_screen("City", 8.6, lo - 12.5, hi + 12.5, 0.0, 3.9, c, m["city"], 24)
        sector("Window Sill", 5.92, 6.2, lo, hi, 0.0, 0.50, c, m["walnut"], concave=True, bevel=0.005, tile=1.4)
        sector("Window Head", 5.95, 6.2, lo, hi, 3.32, 3.42, c, m["black"], concave=True)
        for k in range(4):
            bar = box("Window Bar", (0.05, 0.10, 2.92), (0, c[1] + 6.05, 1.90), m["black"], bevel=0.003)
            turn(bar, -(lo + (hi - lo) * k / 3), (*c, 0))
        # Lit panels behind walnut fins, blue on one side and red on the other.
        lo, hi = sorted((side * 48.5, side * 78))
        sector("Panel Back", 6.12, 6.25, lo, hi, 0.0, 3.42, c, m["black"], concave=True)
        sector("Panel Light", 6.10, 6.12, lo, hi, 0.14, 3.36, c, m["panel_blue" if side < 0 else "panel_red"], concave=True)
        for k in range(17):
            fin = box("Panel Fin", (0.05, 0.22, 3.28), (0, c[1] + 6.0, 1.75), m["walnut"], tile=0.9, bevel=0.003,
                      upright=True)
            turn(fin, -(lo + (hi - lo) * k / 16), (*c, 0))
        sector("Panel Foot", 5.86, 6.25, lo, hi, 0.0, 0.12, c, m["black"], concave=True)
        box("Side Wall", (0.1, 9.0, 5.4), (side * 7.6, -2.6, 2.7), m["graphite"])
    box("Ceiling", (16.0, 13.0, 0.1), (0, -0.5, 5.3), m["void"])
    # Two rings of light over the table.
    for r, z in ((2.35, 4.05), (1.45, 4.35)):
        o = (0.0, 1.5)
        sector("Ring", r - 0.08, r + 0.08, -180, 180, z, z + 0.13, o, m["black"], segments=128)
        sector("Ring Light", r - 0.05, r + 0.05, -180, 180, z - 0.012, z, o, m["led_white"], segments=128)
        sector("Ring Light", r + 0.08, r + 0.092, -180, 180, z + 0.03, z + 0.10, o, m["led_white"], segments=128)
        for a in (45, 135, 225, 315):
            x, y = r * math.sin(math.radians(a)), o[1] + r * math.cos(math.radians(a))
            tube("Ring Wire", [(x, y, z + 0.13), (x, y, 5.27)], 0.003, m["metal"], 6)
    for y in (-2.2, 0.2, 3.4):
        tube("Pipe", [(-7.4, y, 4.98), (7.4, y, 4.98)], 0.025, m["black"], 10)
    for x, y, aim in ((-4.2, -2.2, (-1.5, 2.2, 1.2)), (4.2, -2.2, (1.5, 2.2, 1.2)), (-4.6, 3.4, (-2.4, 1.3, 1.2)),
                      (4.6, 3.4, (2.4, 1.3, 1.2)), (-1.8, 3.4, (0, 2.5, 1.2)), (1.8, 3.4, (0, 2.5, 1.2))):
        spotlight(m, (x, y, 4.95), aim)
    # The round stage, 10 cm high.
    o = (0.0, 1.3)
    sector("Stage Top", 0.02, 3.75, -180, 180, 0.03, 0.10, o, m["oak"], segments=160, tile=1.6)
    sector("Stage Side", 0.02, 3.72, -180, 180, 0.0, 0.03, o, m["void"], segments=160)
    sector("Stage Light", 3.72, 3.735, -180, 180, 0.006, 0.026, o, m["led_white"], segments=160)
    sector("Stage Edge", 3.70, 3.765, -180, 180, 0.075, 0.104, o, m["metal"], segments=160)
    export("affairs_room")


def affairs_table(m):
    """A horseshoe open to the cameras: the host at its middle, two guests on
    each side. Its circle is centred 0.6 m before the model's origin."""
    c = (0.0, -0.6)
    span = 68
    sector("Plinth", 2.12, 2.52, -span + 2, span - 2, 0.0, 0.07, c, m["void"], concave=True)
    sector("Body", 2.10, 2.55, -span, span, 0.07, 0.69, c, m["graphite"], concave=True)
    for i in range(89):
        a = -span + 1 + (2 * span - 2) * i / 88
        turn(box("Front Slat", (0.030, 0.035, 0.57), (0, c[1] + 2.082, 0.375), m["walnut"], tile=0.8, upright=True), -a,
             (*c, 0))
    sector("Front Light", 2.085, 2.10, -span, span, 0.672, 0.690, c, m["led_warm"], concave=True)
    sector("Foot Light", 2.105, 2.118, -span + 2, span - 2, 0.030, 0.050, c, m["led_white"], concave=True)
    sector("Top Edge", 2.02, 2.76, -span - 1, span + 1, 0.690, 0.705, c, m["black"], concave=True)
    sector("Top", 1.99, 2.79, -span - 1.6, span + 1.6, 0.705, 0.745, c, m["marble"], concave=True, tile=1.7, bevel=0.007)
    for k, a in enumerate((-53, -27, 0, 27, 53)):
        def at(r, offset):
            t = math.radians(a + offset)
            return c[0] + r * math.sin(t), c[1] + r * math.cos(t)
        papers(m, *at(2.48, 1.5), 0.745, -a + (5, -8, 3, 9, -4)[k])
        glass(m, *at(2.36, -7.5), 0.745)
        if k != 2:
            bottle(m, *at(2.28, -9.5), 0.745)
        else:
            tablet(m, *at(2.42, 8.5), 0.745, -8)
    export("affairs_table")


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


def stage_chair(m, name="stage_chair", cover="felt", frame="metal"):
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
    shell = finish(mesh_object("Shell", bm), m[cover], tile=0.8)
    thick = shell.modifiers.new("Upholstery", "SOLIDIFY")
    thick.thickness, thick.offset = 0.045, 0.0
    soft = shell.modifiers.new("Soft Edge", "BEVEL")
    soft.width, soft.segments, soft.limit_method = 0.016, 3, "ANGLE"
    for side in (-1, 1):
        x = side * 0.20
        tube("Frame", smooth_path([(side * 0.23, -0.25, 0.0), (x, -0.19, 0.38), (x, -0.12, 0.425), (x, 0.10, 0.425),
                                   (x, 0.17, 0.38), (side * 0.23, 0.27, 0.0)], 6), 0.010, m[frame], 12)
    for y in (-0.10, 0.09):
        tube("Cross Bar", [(-0.20, y, 0.425), (0.20, y, 0.425)], 0.009, m[frame], 10)
    export(name)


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


# ── The podcast rooms ───────────────────────────────────────────────────
# Pictures in podcast_prints.jpg (2048 x 1280): left, top, width, height.
PRINTS = {"lake": (0, 0, 768, 512), "forest": (768, 0, 512, 768), "poster": (1280, 0, 512, 768),
          "harbour": (0, 512, 768, 512), "slow_water": (1792, 0, 256, 256), "low_tide": (1792, 256, 256, 256),
          "marta": (1792, 512, 256, 256), "kitchen_radio": (768, 768, 512, 512)}


def print_(m, key, w, h, loc, inset=0.012):
    """A print facing -Y, its lower edge in the middle at `loc`; crops the
    longer side to the shape asked for."""
    left, top, pw, ph = PRINTS[key]
    pw, ph, left, top = pw * (1 - 2 * inset), ph * (1 - 2 * inset), left + pw * inset, top + ph * inset
    if w / h < pw / ph:
        left, pw = left + (pw - ph * w / h) / 2, ph * w / h
    else:
        top, ph = top + (ph - pw * h / w) / 2, pw * h / w
    obj = flat_screen("Print", w, h, loc, m["prints"], left / 2048, (left + pw) / 2048)
    for corner in obj.data.uv_layers.active.data:
        corner.uv.y = 1 - (top + ph * (1 - corner.uv.y)) / 1280
    return obj


def framed(m, key, w, h, loc, wood="oak", mount=0.05, depth=0.022, edge=0.016):
    """A print behind a mount in a slim frame, w x h outside, centred at `loc`
    with its back on the wall."""
    x, y, z = loc
    front = y - depth
    parts = [box("Mount", (w - edge, 0.004, h - edge), (x, y - depth * 0.45, z), m["paper"]),
             print_(m, key, w - 2 * (edge + mount), h - 2 * (edge + mount),
                    (x, y - depth * 0.45 - 0.0025, z - h / 2 + edge + mount))]
    for side in (-1, 1):
        parts += [box("Frame", (edge, depth, h), (x + side * (w - edge) / 2, front + depth / 2, z), m[wood], bevel=0.0015,
                      tile=0.8, upright=True),
                  box("Frame", (w - 2 * edge, depth, edge), (x, front + depth / 2, z + side * (h - edge) / 2), m[wood],
                      bevel=0.0015, tile=0.8)]
    return parts


def sleeve(m, key, x, y, z, lean=0.0, yaw=0.0):
    """A record sleeve standing on the point, leaning back by `lean` degrees."""
    parts = [box("Sleeve", (0.315, 0.004, 0.315), (x, y + 0.002, z + 0.1575), m["paper"]),
             print_(m, key, 0.313, 0.313, (x, y - 0.0006, z + 0.001))]
    turn(parts, -lean, (x, y, z), "X")
    turn(parts, yaw, (x, y, z))


def soft(name, size, loc, mat, radius=0.05, puff=(0, 0, 0), seed=0, tile=0.8, creases=0.004, cuts=14):
    """An upholstered block: rounded edges, faces that swell by `puff` metres
    along each axis and the uneven surface of a filling."""
    from mathutils import noise
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=2.0)
    bmesh.ops.subdivide_edges(bm, edges=bm.edges[:], cuts=cuts, use_grid_fill=True)
    half = [s / 2 for s in size]
    radius = min(radius, *(h * 0.98 for h in half))
    for v in bm.verts:
        t = [math.copysign(abs(c) ** 0.7, c) for c in v.co]      # more of the grid at the edges
        p = Vector([t[i] * half[i] for i in range(3)])
        core = Vector([max(-(half[i] - radius), min(half[i] - radius, p[i])) for i in range(3)])
        out = p - core
        q = core + (out.normalized() * radius if out.length > 1e-9 else out)
        for i in range(3):
            j, k = (i + 1) % 3, (i + 2) % 3
            swell = max(0.0, 1 - t[j] ** 2) * max(0.0, 1 - t[k] ** 2)
            q[i] += puff[i] * swell * t[i]
        if creases:
            n = noise.noise_vector(q * 5.5 + Vector((seed * 7.3, seed * 3.1, seed)))
            q += out.normalized() * n.x * creases if out.length > 1e-9 else Vector()
        v.co = q + Vector(loc)
    return finish(mesh_object(name, bm), mat, tile=tile)


def tapered_leg(name, top, foot, z, mat, r0=0.022, r1=0.013):
    """A turned leg from (x, y, z) down to the floor at `foot`."""
    bm = bmesh.new()
    rows = []
    for (x, y), h, r in ((foot, 0.0, r1), (top, z, r0)):
        rows.append([bm.verts.new((x + r * math.cos(2 * math.pi * k / 24), y + r * math.sin(2 * math.pi * k / 24), h))
                     for k in range(24)])
    for k in range(24):
        j = (k + 1) % 24
        bm.faces.new((rows[0][k], rows[0][j], rows[1][j], rows[1][k]))
    bm.faces.new(rows[0][::-1])
    bm.faces.new(rows[1])
    return finish(mesh_object(name, bm), mat, tile=0.7)


def aim(parts, loc, target):
    """Turns parts built up the Z axis from the origin to point at `target`."""
    to = (Vector(target) - Vector(loc)).normalized()
    m4 = Matrix.Translation(loc) @ Vector((0, 0, 1)).rotation_difference(to).to_matrix().to_4x4()
    for part in parts:
        part.matrix_world = m4 @ part.matrix_world


def studio_mic(m, loc, target):
    """A broadcast microphone at `loc` with its foam towards `target`."""
    parts = [lathe("Mic Body", ((0.0, -0.105), (0.021, -0.104), (0.027, -0.096), (0.029, -0.02), (0.031, 0.004), (0.031, 0.018),
                                (0.0, 0.018)), (0, 0, 0), m["graphite"], 36),
             lathe("Mic Ring", ((0.0295, -0.034), (0.0325, -0.033), (0.0325, -0.022), (0.0295, -0.021)), (0, 0, 0), m["metal"], 36),
             lathe("Mic Foam", ((0.0, 0.010), (0.034, 0.012), (0.041, 0.024), (0.0425, 0.050), (0.041, 0.082), (0.034, 0.102),
                                (0.020, 0.112), (0.0, 0.115)), (0, 0, 0), m["foam"], 40)]
    for side in (-1, 1):
        parts.append(box("Mic Yoke", (0.004, 0.020, 0.075), (side * 0.0345, 0, -0.052), m["iron"], bevel=0.0015))
    parts.append(box("Mic Yoke", (0.073, 0.020, 0.004), (0, 0, -0.112), m["iron"], bevel=0.0015))
    aim(parts, loc, target)


def drum_shade(m, x, y, z, r0, r1, h):
    """A linen shade, open above and below, with the bulb in it."""
    lathe("Shade", ((r0, 0.0), (r1, h), (r1 - 0.004, h), (r0 - 0.004, 0.0), (r0, 0.0)), (x, y, z), m["shade"], 64)
    for r, zz in ((r0 + 0.0008, z), (r1 + 0.0008, z + h - 0.008)):
        lathe("Shade Trim", ((r, 0.0), (r, 0.008)), (x, y, zz), m["cream"], 64)
    lathe("Bulb", [(0.032 * math.sin(math.pi * i / 12), -0.032 * math.cos(math.pi * i / 12)) for i in range(13)],
          (x, y, z + h * 0.45), m["bulb"], 24)


def pot_with_soil(m, x, y, z, r, h, mat):
    lathe("Pot", ((0.0, 0.0), (r * 0.78, 0.0), (r * 0.84, 0.012), (r, h), (r * 0.93, h), (r * 0.90, h - 0.04), (0.0, h - 0.04)),
          (x, y, z), m[mat], 48)
    cylinder("Soil", r * 0.905, 0.01, (x, y, z + h - 0.038), m["soil"], 32)


def headphones(m, x, y, z, yaw):
    """Closed headphones lying on their cups, the band to the back."""
    parts = []
    for side in (-1, 1):
        cup = [lathe("Ear Cup", ((0.0, 0.0), (0.036, 0.0), (0.042, 0.006), (0.043, 0.024), (0.0, 0.024)), (0, 0, 0), m["graphite"], 32),
               lathe("Ear Pad", ((0.020, 0.024), (0.036, 0.023), (0.044, 0.031), (0.042, 0.042), (0.032, 0.046), (0.022, 0.042),
                                 (0.020, 0.024)), (0, 0, 0), m["cognac"], 32)]
        for part in cup:
            part.matrix_world = (Matrix.Translation((x + side * 0.075, y, z + 0.045)) @ Matrix.Rotation(math.radians(-90 * side), 4, "Y")
                                 @ Matrix.Translation((0, 0, -0.023)))
        parts += cup
    arc = [(x + 0.092 * math.cos(math.pi * i / 16), y + 0.045 + 0.115 * math.sin(math.pi * i / 16), z + 0.048 + 0.02 * math.sin(math.pi * i / 16))
           for i in range(17)]
    arc = [(x + 0.092, y, z + 0.046)] + arc + [(x - 0.092, y, z + 0.046)]
    parts.append(tube("Head Band", arc, 0.008, m["cognac"], 10))
    turn(parts, yaw, (x, y, 0))


def turntable(m, x, y, z):
    box("Plinth", (0.45, 0.35, 0.075), (x, y, z + 0.0525), m["walnut"], bevel=0.005, tile=1.1)
    for dx in (-0.18, 0.18):
        for dy in (-0.13, 0.13):
            cylinder("Foot", 0.022, 0.018, (x + dx, y + dy, z + 0.009), m["black"], 20)
    top = z + 0.09
    cx, cy = x - 0.05, y
    cylinder("Platter", 0.152, 0.014, (cx, cy, top + 0.007), m["metal"], 64, bevel=0.002)
    cylinder("Record", 0.149, 0.003, (cx, cy, top + 0.0155), m["vinyl"], 64)
    cylinder("Record Label", 0.050, 0.001, (cx, cy, top + 0.0175), m["glaze_clay"], 40)
    cylinder("Spindle", 0.0035, 0.016, (cx, cy, top + 0.024), m["metal"], 12)
    cylinder("Arm Base", 0.022, 0.034, (x + 0.165, y + 0.11, top + 0.017), m["metal"], 28, bevel=0.002)
    tube("Tone Arm", smooth_path([(x + 0.165, y + 0.145, top + 0.040), (x + 0.165, y + 0.11, top + 0.040),
                                  (x + 0.160, y - 0.06, top + 0.034), (x + 0.10, y - 0.105, top + 0.024)], 6), 0.004, m["metal"], 10)
    box("Head Shell", (0.018, 0.034, 0.008), (x + 0.095, y - 0.112, top + 0.022), m["black"], bevel=0.001)


def records(m, rng, x0, x1, y, z, depth=0.315):
    """A row of record sleeves, spines to the front."""
    x = x0
    while x < x1 - 0.008:
        t = rng.uniform(0.003, 0.0075)
        box("Sleeve", (t, depth, 0.315 - rng.uniform(0, 0.004)), (x + t / 2, y + rng.uniform(-0.004, 0.004), z + 0.1575),
            m[rng.choice(("book0", "book1", "book2", "book3", "book4", "book4", "book5", "book6", "paper"))])
        x += t + 0.0006


# Solo podcast: a brick den in the evening.
def den_room(m):
    w, y, h, front = 6.8, 2.75, 2.85, -6.2
    depth, mid = y - front, (y + front) / 2
    box("Floor", (w, depth, 0.1), (0, mid, -0.05), m["floor"], tile=2.0)
    box("Brick Wall", (w, 0.2, h), (0, y + 0.1, h / 2), m["brick"], tile=2.25)
    for side in (-1, 1):
        box("Side Wall", (0.2, depth, h), (side * (w / 2 + 0.1), mid, h / 2), m["olive"], tile=2.4)
        box("Skirting", (0.018, depth, 0.13), (side * (w / 2 - 0.009), mid, 0.065), m["walnut"], tile=1.4)
    box("Skirting", (w, 0.018, 0.13), (0, y - 0.009, 0.065), m["walnut"], tile=1.4)
    box("Ceiling", (w, depth, 0.1), (0, mid, h + 0.05), m["white_wall"])
    for y0 in (1.9, 0.3, -1.3, -2.9):
        box("Beam", (w, 0.15, 0.19), (0, y0, h - 0.095), m["walnut"], tile=1.4, bevel=0.008)
    # Pictures and the ukulele between the drawers and the show's name.
    framed(m, "lake", 0.66, 0.50, (-0.98, y, 1.86), "walnut", 0.055)
    framed(m, "poster", 0.40, 0.58, (-0.33, y, 1.82), "oak", 0.0)
    poly_haven("Ukulele_01", {"Ukulele": m["ukulele"]}, (3.02, y - 0.035, 1.38), 1.15)
    side = framed(m, "harbour", 0.78, 0.60, (0, 0, 1.62), "oak", 0.06)
    for part in side:                  # on the right wall
        part.matrix_world = Matrix.Translation((w / 2, 0.75, 0)) @ Matrix.Rotation(math.radians(-90), 4, "Z") @ part.matrix_world
    export("den_room")


def den_shelf(m):
    """The drawer cabinet with what gathers on its two shelves."""
    rng = random.Random(12)
    poly_haven("drawer_cabinet", {"drawer_cabinet": m["drawers"]}, reduce={"drawer_cabinet": 0.45})
    records(m, rng, -0.50, -0.02, 0.05, 1.135, 0.31)
    poly_haven("boombox", {"boombox_speakers": m["speakers"], "boombox": m["boombox"]}, (0.27, 0.06, 1.132), 0.60, 8,
               skip=("antenna",))
    bookshelf_row(m, rng, -0.50, -0.10, 0.04, 1.452, 0.27)
    pot_with_soil(m, 0.10, 0.02, 1.452, 0.055, 0.10, "glaze_clay")
    lathe("Bowl", ((0.0, 0.0), (0.05, 0.0), (0.12, 0.07), (0.113, 0.07), (0.045, 0.012), (0.0, 0.012)), (0.34, 0.03, 1.452),
          m["glaze_green"], 40)
    sleeve(m, "kitchen_radio", 0.30, 0.10, 1.768, 10)
    for i in range(3):
        box("Book", (0.27 - 0.02 * i, 0.19, 0.030), (-0.30, 0.02, 1.783 + 0.030 * i), m[f"book{(3, 0, 2)[i]}"], bevel=0.002)
    poly_haven("potted_plant_04", {"potted_plant_04": m["succulent"]}, (-0.30, 0.02, 1.858), 0.85)
    # Leaves over the pot on the middle shelf.
    grow(m, 0.10, 0.02, 1.52, 9, 0.17, 0.11, 0.055, 4)
    export("den_shelf")


def grow(m, x, y, z, count, height, reach, width, seed, stalk=0.0022):
    """A small plant: leaves on thin stalks around the point."""
    rng = random.Random(seed)
    for i in range(count):
        a = 2 * math.pi * (i / count) + rng.uniform(-0.35, 0.35)
        far, high = reach * rng.uniform(0.6, 1.1), height * rng.uniform(0.6, 1.1)
        out = Vector((math.cos(a), math.sin(a), 0))
        path = smooth_path([Vector((x, y, z)), Vector((x, y, z)) + out * far * 0.35 + Vector((0, 0, high * 0.7)),
                            Vector((x, y, z)) + out * far + Vector((0, 0, high))], 5)
        tube("Stalk", path, stalk, m["stalk"], 6)
        leaf(m, path[-1], out, width * rng.uniform(2.0, 2.6), width * rng.uniform(0.85, 1.15), rng.uniform(-35, 10), 0.35)


def leaf(m, base, out, length, width, pitch, droop, rows=14, across=6):
    """One leaf from `base` along `out`, folded at its rib and hanging at the
    tip. `pitch`: degrees above level where it starts."""
    side = Vector((-out.y, out.x, 0)).normalized()
    bm = bmesh.new()
    grid, p, angle = [], Vector(base), math.radians(pitch)
    for i in range(rows + 1):
        t = i / rows
        half = width / 2 * (math.sin(math.pi * min(1.0, t * 0.97 + 0.03) ** 0.72) ** 0.8)
        ahead = out * math.cos(angle) + Vector((0, 0, math.sin(angle)))
        up = Vector((0, 0, math.cos(angle))) - out * math.sin(angle)
        grid.append([bm.verts.new(p + side * half * q + up * (abs(q) * half * 0.35 + 0.02 * half * math.sin(t * 40 + q * 3)))
                     for q in (2 * k / across - 1 for k in range(across + 1))])
        p = p + ahead * (length / rows)
        angle -= droop * 2.2 / rows
    for a, b in zip(grid, grid[1:]):
        for k in range(across):
            bm.faces.new((a[k], a[k + 1], b[k + 1], b[k]))
    obj = finish(mesh_object("Leaf", bm), m["leaf"])
    thick = obj.modifiers.new("Leaf", "SOLIDIFY")
    thick.thickness = 0.0012
    return obj


def den_cabinet(m):
    """The slatted walnut cabinet with the turntable and the records."""
    rng = random.Random(5)
    poly_haven("modern_wooden_cabinet", {"modern_wooden_cabinet": m["cabinet"]}, reduce={"modern_wooden_cabinet": 0.6})
    z = 0.68
    turntable(m, -0.28, 0.0, z)
    sleeve(m, "marta", -0.74, 0.13, z, 12, 0)
    sleeve(m, "low_tide", -0.60, 0.09, z, 15, 0)
    mug(m, 0.12, -0.10, z, "glaze_cream")
    for i in range(2):
        box("Book", (0.25 - 0.03 * i, 0.18, 0.028), (0.18, 0.08, z + 0.014 + 0.028 * i), m[f"book{(5, 4)[i]}"], bevel=0.002)
    export("den_cabinet")


def den_television(m):
    """The old portable television; its tube shows a picture or a scene."""
    for obj in poly_haven("Television_01", {"Television": m["television"]}):
        me, mw = obj.data, obj.matrix_world
        me.materials.append(m["tv_picture"])
        uv = me.uv_layers.active.data
        tube_ = []
        for polygon in me.polygons:
            points = [mw @ me.vertices[i].co for i in polygon.vertices]
            uvs = [uv[i].uv for i in polygon.loop_indices]
            if all(p.y < -0.165 and 0.10 < p.z < 0.41 and p.x < 0.14 for p in points) and \
                    all(0.03 < q.x < 0.36 and 0.05 < q.y < 0.30 for q in uvs) and abs(polygon.normal.y) > 0.8:
                tube_.append((polygon, points))
        spread = [[f(p[i] for _, points in tube_ for p in points) for f in (min, max)] for i in (0, 2)]
        print("television tube", len(tube_), spread)
        for polygon, points in tube_:
            polygon.material_index = len(me.materials) - 1
            for loop, p in zip(polygon.loop_indices, points):
                uv[loop].uv = [(p[i] - low) / (high - low) for i, (low, high) in zip((0, 2), spread)]
    export("den_television")


def table_lamp(m):
    """A glazed lamp with a linen shade."""
    lathe("Lamp Base", ((0.0, 0.0), (0.062, 0.0), (0.066, 0.008), (0.060, 0.016), (0.074, 0.05), (0.088, 0.10), (0.082, 0.155),
                        (0.052, 0.205), (0.026, 0.235), (0.022, 0.26), (0.0, 0.26)), (0, 0, 0), m["glaze_green"], 56)
    cylinder("Lamp Neck", 0.010, 0.10, (0, 0, 0.30), m["brass"], 20)
    drum_shade(m, 0, 0, 0.30, 0.165, 0.125, 0.215)
    export("podcast_table_lamp")


def tripod_lamp(m):
    """A floor lamp on three oak legs."""
    top = 1.22
    for a in (90, 210, 330):
        x, y = math.cos(math.radians(a)), math.sin(math.radians(a))
        tapered_leg("Lamp Leg", (0.030 * x, 0.030 * y), (0.27 * x, 0.27 * y), top, m["oak"], 0.013, 0.010)
    cylinder("Lamp Hub", 0.050, 0.035, (0, 0, top - 0.005), m["brass"], 32, bevel=0.003)
    cylinder("Lamp Neck", 0.010, 0.14, (0, 0, top + 0.07), m["brass"], 20)
    drum_shade(m, 0, 0, top + 0.05, 0.235, 0.195, 0.29)
    export("podcast_floor_lamp")


def plank_desk(m, w, d, count, paint):
    """An oak desk whose front is closed with `count` painted boards."""
    z = 0.76
    box("Top", (w, d, 0.042), (0, 0, z - 0.021), m["oak"], bevel=0.007, tile=1.05)
    for side in (-1, 1):
        for y in (-d / 2 + 0.07, d / 2 - 0.07):
            box("Leg", (0.055, 0.055, z - 0.042), (side * (w / 2 - 0.075), y, (z - 0.042) / 2), m["oak"], bevel=0.005, tile=0.8,
                upright=True)
        box("Side Rail", (0.030, d - 0.19, 0.085), (side * (w / 2 - 0.075), 0, z - 0.09), m["oak"], bevel=0.003, tile=0.8)
    span = w - 0.205
    for i in range(count):             # tongue-and-groove boards
        box("Board", (span / count - 0.004, 0.018, 0.56), (-span / 2 + (i + 0.5) * span / count, -d / 2 + 0.075, z - 0.325),
            m[paint], bevel=0.0035)
    box("Board Back", (span, 0.006, 0.55), (0, -d / 2 + 0.088, z - 0.325), m["void"])
    return z


def notebook(m, x, y, z, yaw, cover="book3"):
    """A notebook open at a clean page, with a pen on it."""
    parts = [box("Notebook", (0.17, 0.235, 0.014), (x, y, z + 0.007), m[cover], bevel=0.002),
             box("Pages", (0.160, 0.228, 0.004), (x, y, z + 0.016), m["paper"]),
             tube("Pen", [(x + 0.03, y - 0.07, z + 0.0225), (x + 0.045, y + 0.065, z + 0.0225)], 0.0045, m["brass"], 10)]
    turn(parts, yaw, (x, y, 0))


def laptop(m, lx, ly, z, yaw):
    base = [box("Laptop", (0.312, 0.222, 0.014), (lx, ly, z + 0.009), m["metal"], bevel=0.004)]
    lid = [box("Laptop Lid", (0.312, 0.006, 0.212), (lx, ly - 0.111, z + 0.122), m["metal"], bevel=0.0025),
           flat_screen("Sticker", 0.075, 0.075, (lx + 0.075, ly - 0.1145, z + 0.135), m["prints"], 1796 / 2048, 2044 / 2048)]
    for corner in lid[1].data.uv_layers.active.data:
        corner.uv.y = 1 - (260 + 248 * (1 - corner.uv.y)) / 1280
    turn(lid, 16, (lx, ly - 0.111, z + 0.016), "X")
    turn(base + lid, yaw, (lx, ly, 0))


def den_desk(m):
    """The desk of the den and what lies on it."""
    z = plank_desk(m, 1.86, 0.78, 11, "paint_green")
    notebook(m, 0.02, 0.17, z, 8)
    laptop(m, 0.55, 0.05, z, 24)
    mug(m, -0.36, 0.02, z, "glaze_clay")
    headphones(m, -0.60, -0.10, z, 28)
    pot_with_soil(m, 0.80, -0.20, z, 0.050, 0.085, "glaze_cream")
    grow(m, 0.80, -0.20, z + 0.05, 8, 0.13, 0.08, 0.042, 9, 0.0018)
    export("den_desk")


def den_chair(m):
    stage_chair(m, "den_chair", "cognac", "iron")


def den_rug(m):
    rug_with_bands(m, 3.0, 2.1, "rug_clay", "rug")
    export("den_rug")


def rug_with_bands(m, w, d, field_, band):
    """A woven rug with two bands across each end and knotted fringes."""
    box("Rug", (w, d, 0.012), (0, 0, 0.006), m[field_], bevel=0.004, tile=1.0)
    for side in (-1, 1):
        for at, width in ((0.16, 0.055), (0.27, 0.022)):
            box("Band", (width, d - 0.004, 0.0016), (side * (w / 2 - at), 0, 0.0126), m[band], tile=1.0)
        rng = random.Random(3)
        count = int(d / 0.022)
        for i in range(count):
            y = -d / 2 + (i + 0.5) * d / count
            tube("Fringe", [(side * (w / 2 - 0.005), y, 0.006), (side * (w / 2 + 0.03), y + rng.uniform(-0.006, 0.006), 0.004),
                            (side * (w / 2 + 0.065), y + rng.uniform(-0.012, 0.012), 0.003)], 0.0028, m["cream"], 5)


def mic_arm(m, name, side, clamp, elbow, back=0.0):
    """A low studio arm clamped to the desk at the end on its `side`, `clamp`
    metres from the middle, its microphone below and beside the speaker's
    mouth. The origin is the desk's floor point."""
    z = 0.76

    def at(x, y, h):
        return (side * x, y - back, z + h)
    x, y = clamp, 0.18
    box("Clamp", (0.055, 0.075, 0.012), at(x, y, 0.006), m["iron"], bevel=0.003)
    cylinder("Post", 0.013, 0.16, at(x, y, 0.09), m["iron"], 24, bevel=0.002)
    cylinder("Post Joint", 0.021, 0.036, at(x, y, 0.175), m["iron"], 28, bevel=0.003)
    ex, ey = elbow
    tube("Arm", [at(x, y, 0.185), at(ex, ey, 0.190)], 0.0115, m["iron"], 18)
    tube("Arm", [at(ex, ey, 0.212), at(0.235, 0.160, 0.205)], 0.0100, m["iron"], 18)
    cylinder("Elbow", 0.019, 0.058, at(ex, ey, 0.200), m["iron"], 28, bevel=0.003)
    cylinder("Tip Joint", 0.014, 0.040, at(0.235, 0.160, 0.212), m["iron"], 24, bevel=0.002)
    studio_mic(m, at(0.165, 0.215, 0.275), at(0.01, 0.56, 0.47))
    tube("Mic Mount", smooth_path([at(0.235, 0.160, 0.225), at(0.232, 0.150, 0.232), at(0.214, 0.117, 0.224)], 4), 0.006,
         m["iron"], 10)
    middle = ((0.235 + ex) / 2, (0.12 + ey) / 2)
    cable = smooth_path([at(0.215, 0.105, 0.216), at(0.27, 0.10, 0.170), at(*middle, 0.168), at(ex, ey, 0.172),
                         at((x + ex) / 2, (y + ey) / 2, 0.160), at(x - 0.02, y - 0.02, 0.12), at(x - 0.03, y + 0.02, 0.004),
                         at(x - 0.02, 0.33, 0.004)], 8)
    tube("Cable", cable, 0.0032, m["black"], 8)
    export(name)


def desk_mic_arm(m):
    mic_arm(m, "podcast_mic_arm", -1, 0.80, (0.52, -0.02))


def desk_mic_left(m):
    mic_arm(m, "podcast_mic_left", -1, 0.515, (0.43, -0.06), 0.05)


def desk_mic_right(m):
    mic_arm(m, "podcast_mic_right", 1, 0.515, (0.43, -0.06), 0.05)


# Podcast with guests: a living room on a sunny afternoon.
def living_room(m):
    left, right, y, h, front = -3.7, 4.3, 3.0, 2.95, -6.4
    depth, mid, w, cx = y - front, (y + front) / 2, right - left, (left + right) / 2
    box("Floor", (w, depth, 0.1), (cx, mid, -0.05), m["parquet"], tile=1.7)
    box("Back Wall", (w, 0.2, h), (cx, y + 0.1, h / 2), m["sand"], tile=2.4)
    box("Side Wall", (0.2, depth, h), (right + 0.1, mid, h / 2), m["sand"], tile=2.4)
    y0, y1, z0, z1 = -0.35, 2.15, 0.45, 2.45     # the window to the garden
    for a, b, lo, hi in ((front, y0, 0, h), (y1, y, 0, h), (y0, y1, 0, z0), (y0, y1, z1, h)):
        box("Window Wall", (0.2, b - a, hi - lo), (left - 0.1, (a + b) / 2, (lo + hi) / 2), m["sand"], tile=2.4)
    box("Sill", (0.27, y1 - y0 + 0.10, 0.035), (left - 0.065, (y0 + y1) / 2, z0 + 0.005), m["oak"], bevel=0.004)
    for at in (y0 + 0.03, (y0 + y1) / 2, y1 - 0.03):
        box("Window Frame", (0.06, 0.055, z1 - z0), (left - 0.12, at, (z0 + z1) / 2), m["white_wall"], bevel=0.003)
    for at in (z0 + 0.045, 1.72, z1 - 0.03):
        box("Window Frame", (0.055, y1 - y0, 0.05), (left - 0.12, (y0 + y1) / 2, at), m["white_wall"], bevel=0.003)
    # Beside the window, so that the sun comes past it.
    view_ = flat_screen("Garden", 5.6, 3.5, (0, 0, -0.4), m["garden"])
    view_.matrix_world = Matrix.Translation((left - 1.5, 4.1, 0)) @ Matrix.Rotation(math.radians(90), 4, "Z")
    tube("Curtain Rail", [(left + 0.10, y0 - 0.50, 2.62), (left + 0.10, y1 + 0.55, 2.62)], 0.012, m["brass"], 14)
    for a, b, seed in ((y1 - 0.12, y1 + 0.46, 4), (y0 - 0.42, y0 + 0.10, 6)):
        cloth = drape("Curtain", -(b - a) / 2, (b - a) / 2, 0.0, 0.015, 2.61, m["cream"], pleat=0.105, depth=0.040, seed=seed)
        cloth.matrix_world = Matrix.Translation((left + 0.10, (a + b) / 2, 0)) @ Matrix.Rotation(math.radians(90), 4, "Z")
    for size, loc in (((w, 0.018, 0.12), (cx, y - 0.009, 0.06)), ((0.018, depth, 0.12), (right - 0.009, mid, 0.06)),
                      ((0.018, depth, 0.12), (left + 0.009, mid, 0.06))):
        box("Skirting", size, loc, m["white_wall"], bevel=0.003)
    box("Ceiling", (w, depth, 0.1), (cx, mid, h + 0.05), m["white_wall"])
    framed(m, "harbour", 0.62, 0.48, (-0.52, y, 1.86), "oak", 0.05)
    framed(m, "forest", 0.36, 0.48, (-0.52 + 0.62 / 2 + 0.36 / 2 + 0.05, y, 1.86), "oak", 0.04)
    export("living_room")


def seat(m, name, places, cover, pillows):
    """An upholstered sofa: deep cushions between soft arms on
    turned oak legs. A place is 0.80 m wide."""
    inner = 0.80 * places
    total = inner + 0.40
    fabric = m[cover]
    soft("Frame", (total - 0.06, 0.80, 0.20), (0, 0.02, 0.24), fabric, 0.045, creases=0.001)
    back = soft("Back", (total - 0.10, 0.20, 0.56), (0, 0.36, 0.52), fabric, 0.085, (0, 0.015, 0.01), 2, creases=0.002)
    turn(back, -7, (0, 0.36, 0.30), "X")
    for side in (-1, 1):
        soft("Arm", (0.20, 0.86, 0.44), (side * (total / 2 - 0.10), -0.01, 0.38), fabric, 0.085, (0.012, 0.01, 0.018), 5 + side)
    for i in range(places):
        x = (i - (places - 1) / 2) * 0.80
        soft("Seat Cushion", (0.79, 0.68, 0.17), (x, -0.09, 0.415), fabric, 0.055, (0.004, 0.018, 0.030), 11 + i)
        cushion = soft("Back Cushion", (0.77, 0.17, 0.46), (x, 0.215, 0.70), fabric, 0.075, (0.006, 0.050, 0.018), 21 + i)
        turn(cushion, -11, (x, 0.215, 0.48), "X")
    for x in (-(total / 2 - 0.13), total / 2 - 0.13):
        for y in (-0.31, 0.33):
            tapered_leg("Leg", (x, y), (x * 1.02, y * 1.06), 0.15, m["oak"])
    for x, y, z, size, color, yaw in pillows:
        pillow = soft("Pillow", (size, 0.12, size), (x, y, z), m[color], 0.055, (0.0, 0.055, 0.0), int(yaw) + 31, creases=0.007)
        for v in pillow.data.vertices:         # drawn-in sides, full corners
            dx, dz = (v.co.x - x) / (size / 2), (v.co.z - z) / (size / 2)
            v.co.x -= 0.022 * dx * max(0.0, 1 - dz * dz)
            v.co.z -= 0.022 * dz * max(0.0, 1 - dx * dx)
        turn(pillow, -20, (x, y, z), "X")
        turn(pillow, yaw, (x, y, z))
    export(name)


def living_sofa(m):
    seat(m, "living_sofa", 2, "rust", ((-0.66, 0.06, 0.70, 0.40, "mustard", -14), (0.67, 0.07, 0.69, 0.38, "cream", 17)))


def host_desk(m):
    """Three desks of one kind: the host's, with notes and headphones."""
    z = plank_desk(m, 1.36, 0.68, 8, "paint_cream")
    notebook(m, 0.03, 0.13, z, 6, "book0")
    mug(m, 0.36, -0.02, z, "glaze_green")
    headphones(m, 0.52, 0.10, z, -24)
    for i, (size, k) in enumerate((((0.24, 0.17, 0.024), 5), ((0.21, 0.15, 0.020), 2))):
        turn(box("Book", size, (-0.40, -0.17, z + (0.012, 0.034)[i]), m[f"book{k}"], bevel=0.002), (10, -6)[i], (-0.40, -0.17, 0))
    export("living_desk_host")


def guest_desk_1(m):
    z = plank_desk(m, 1.25, 0.68, 7, "paint_cream")
    mug(m, 0.30, 0.02, z, "glaze_clay")
    notebook(m, 0.02, 0.14, z, -7, "book3")
    export("living_desk_guest_1")


def guest_desk_2(m):
    z = plank_desk(m, 1.25, 0.68, 7, "paint_cream")
    mug(m, 0.24, -0.02, z, "glaze_cream")
    turn([box("Papers", (0.21, 0.297, 0.003), (-0.02, 0.10, z + 0.0015), m["paper"])], 5, (-0.02, 0.10, 0))
    pot_with_soil(m, -0.49, -0.19, z, 0.050, 0.085, "glaze_green")
    grow(m, -0.49, -0.19, z + 0.05, 8, 0.12, 0.08, 0.042, 17, 0.0018)
    export("living_desk_guest_2")


def living_shelf(m):
    """A low open bookcase in oak."""
    rng = random.Random(23)
    w, d, t = 1.76, 0.34, 0.028
    levels = (0.10, 0.52, 0.92, 1.30)
    box("Shelf Back", (w - 0.02, 0.012, levels[-1] - levels[0]), (0, d / 2 - 0.006, (levels[0] + levels[-1]) / 2), m["oak"], tile=1.2)
    for z in levels:
        box("Shelf", (w, d, t), (0, 0, z), m["oak"], bevel=0.003, tile=1.1)
    uprights = {0: (-w / 2 + t / 2, -0.26, 0.34, w / 2 - t / 2), 1: (-w / 2 + t / 2, 0.06, w / 2 - t / 2),
                2: (-w / 2 + t / 2, -0.38, 0.40, w / 2 - t / 2)}
    for row, columns in uprights.items():
        lo, hi = levels[row] + t / 2, levels[row + 1] - t / 2
        for x in columns:
            box("Upright", (t, d - 0.004, hi - lo), (x, 0, (lo + hi) / 2), m["oak"], tile=1.1, upright=True, bevel=0.002)
    for x in (-w / 2 + 0.10, w / 2 - 0.10):
        for y in (-0.11, 0.11):
            tapered_leg("Foot", (x, y), (x, y), 0.088, m["oak"], 0.018, 0.014)
    at = [z + t / 2 for z in levels]
    records(m, rng, -0.83, -0.42, 0.0, at[0], 0.30)
    poly_haven("wicker_basket_02", {"wicker_basket": m["basket"]}, (0.02, 0.0, at[0]), 1.15, 0, {"wicker": 0.35}, ("lid",))
    bookshelf_row(m, rng, 0.38, 0.80, 0.03, at[0], 0.34)
    bookshelf_row(m, rng, -0.84, -0.22, 0.03, at[1], 0.33)
    lathe("Vase", ((0.0, 0.0), (0.05, 0.0), (0.085, 0.06), (0.080, 0.13), (0.035, 0.20), (0.030, 0.235), (0.040, 0.25), (0.030, 0.25),
                   (0.0, 0.20)), (-0.08, 0.0, at[1]), m["glaze_clay"], 44)
    poly_haven("boombox", {"boombox_speakers": m["speakers"], "boombox": m["boombox"]}, (0.46, 0.03, at[1]), 0.72, 0, skip=("antenna",))
    bookshelf_row(m, rng, -0.82, -0.44, 0.03, at[2], 0.31)
    lathe("Bowl", ((0.0, 0.0), (0.06, 0.0), (0.15, 0.09), (0.142, 0.09), (0.055, 0.014), (0.0, 0.014)), (-0.16, 0.0, at[2]),
          m["glaze_green"], 44)
    bookshelf_row(m, rng, 0.04, 0.36, 0.03, at[2], 0.32)
    pot_with_soil(m, 0.62, 0.0, at[2], 0.065, 0.11, "glaze_cream")
    grow(m, 0.62, 0.0, at[2] + 0.07, 9, 0.13, 0.11, 0.055, 14)
    # On top: a sleeve, a trailing plant in clay and a pile of books.
    sleeve(m, "marta", -0.60, 0.07, at[3], 14)
    sleeve(m, "slow_water", -0.24, 0.08, at[3], 12)
    pot_with_soil(m, 0.60, 0.0, at[3], 0.095, 0.17, "glaze_clay")
    grow(m, 0.60, 0.0, at[3] + 0.12, 15, 0.27, 0.21, 0.085, 21, 0.0032)
    for i in range(3):
        turn(box("Book", (0.26 - 0.02 * i, 0.19, 0.030), (0.19, 0.0, at[3] + 0.015 + 0.030 * i), m[f"book{(2, 0, 4)[i]}"], bevel=0.002),
             (4, -8, 6)[i], (0.19, 0.0, 0))
    export("living_shelf")


def living_screen(m):
    """A 1.28 x 0.72 m screen in an oak frame that hangs like a picture. The
    origin is the middle of its back on the wall."""
    w, h = 1.28, 0.72
    flat_screen("Picture", w, h, (0, -0.030, -h / 2), m["painting"])
    box("Panel", (w, 0.026, h), (0, -0.0135, 0), m["black"])
    for side in (-1, 1):
        box("Frame", (0.026, 0.040, h + 0.052), (side * (w / 2 + 0.013), -0.020, 0), m["oak"], bevel=0.002, tile=0.8, upright=True)
        box("Frame", (w, 0.040, 0.026), (0, -0.020, side * (h / 2 + 0.013)), m["oak"], bevel=0.002, tile=0.8)
    export("living_screen")


def living_plant(m):
    """A strelitzia taller than a sitter, in a cream pot."""
    rng = random.Random(8)
    pot_with_soil(m, 0, 0, 0, 0.21, 0.36, "glaze_cream")
    for i in range(11):
        a = 2 * math.pi * i * 0.382 + rng.uniform(-0.2, 0.2)
        inner = i / 10
        out = Vector((math.cos(a), math.sin(a), 0))
        root = Vector((0, 0, 0.32)) + out * 0.05
        high, far = 1.25 - 0.62 * inner + rng.uniform(-0.05, 0.05), 0.14 + 0.24 * inner
        path = smooth_path([root, root + out * far * 0.35 + Vector((0, 0, high * 0.55)), root + out * far + Vector((0, 0, high))], 8)
        tube("Stalk", path, 0.0085, m["stalk"], 10)
        leaf(m, path[-1], out, rng.uniform(0.46, 0.60), rng.uniform(0.20, 0.25), 74 - 38 * inner, 0.62, 22, 8)
    export("living_plant")


def living_rug(m):
    rug_with_bands(m, 3.7, 2.6, "rug", "rug_clay")
    export("living_rug")


BUILDERS = {
    "news": (news_room, news_desk, news_videowall, news_pillar, news_ceiling),
    "studio": (studio_room, studio_desk, studio_screen),
    "centre": (centre_room, centre_desk, centre_screen),
    "affairs": (affairs_room, affairs_table),
    "lounge": (lounge_room, armchair, coffee_table, rug, slat_wall, floor_lamp, plant, plant_low, window),
    "stage": (stage_room, stage_riser, lectern, screen_frame, led_column, panel_table, stage_chair, stage_truss),
    "podcast": (desk_mic_arm, desk_mic_left, desk_mic_right, table_lamp, tripod_lamp),
    "den": (den_room, den_shelf, den_cabinet, den_television, den_desk, den_chair, den_rug),
    "living": (living_room, living_sofa, host_desk, guest_desk_1, guest_desk_2, living_shelf, living_screen, living_plant,
               living_rug),
}

for group, builders in BUILDERS.items():
    for build in builders:
        if not ONLY or group in ONLY or build.__name__ in ONLY:
            reset()
            build(palette())
print("models written to", OUT)
