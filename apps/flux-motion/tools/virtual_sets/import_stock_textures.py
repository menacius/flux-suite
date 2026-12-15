"""Builds the surface materials of the built-in Virtual Sets from scanned PBR
texture sets (colour, normal, roughness, metalness).

The sources live in a local stock library (H:\\Stocks\\Textures on the
authoring machine) and are not part of the repository; only the converted
results in data/virtual-sets/textures are. Run:

    python import_stock_textures.py <stock folder> <output folder>

Two kinds of output are written:

* material tiles for the 3D models (one seamless tile per material), and
* surface sheets for the big flat layers (floors, walls, rug). Layer maps
  cover a layer once and do not repeat, so each sheet repeats the scanned
  tile at its real-world size, squeezed to fit the layer's proportions.

Every material gets <name>.jpg (colour), <name>_normal.jpg (tangent space,
+Y up), <name>_roughness.jpg and, for metal, <name>_metallic.jpg.
"""
import io
import math
import os
import sys
import zipfile

import numpy as np
from PIL import Image

Image.MAX_IMAGE_PIXELS = None

STOCK = sys.argv[1] if len(sys.argv) > 1 else r"H:\Stocks\Textures"
OUT = sys.argv[2] if len(sys.argv) > 2 else "textures"
os.makedirs(OUT, exist_ok=True)

# The renderer packs every map of a material into 1024-pixel tiles, so larger
# pictures would only cost loading time. Sheets are square for the same
# reason: a sheet is stretched over its layer, whatever the layer's shape.
TILE_COLOR, TILE_DATA = 1024, 1024      # material tiles for the models
SHEET_COLOR, SHEET_DATA = 1024, 1024    # surface sheets for floors and walls


# ── reading ─────────────────────────────────────────────────────────────
def _open(spec, want):
    """spec: a path, or (zip path, text the member name contains)."""
    if isinstance(spec, tuple):
        archive = zipfile.ZipFile(os.path.join(STOCK, spec[0]))
        names = [n for n in archive.namelist()
                 if spec[1] in n and n.lower().endswith((".jpg", ".png"))]
        if not names:
            raise FileNotFoundError(spec)
        image = Image.open(io.BytesIO(archive.read(names[0])))
    else:
        image = Image.open(os.path.join(STOCK, spec))
    if image.format == "JPEG":
        image.draft("RGB", (want * 2, want * 2))
    return image


def read(spec, size, mode):
    image = _open(spec, size).convert(mode)
    if image.width != size or image.height != size:
        image = image.resize((size, size), Image.LANCZOS)
    return image


# ── materials ───────────────────────────────────────────────────────────
class Source:
    def __init__(self, color, normal, rough, metal=None, gloss=False):
        self.color, self.normal, self.rough, self.metal, self.gloss = \
            color, normal, rough, metal, gloss

    def maps(self, color_size, data_size, tint=None):
        color = read(self.color, color_size, "RGB")
        if tint:
            color = tint(color)
        normal = read(self.normal, data_size, "RGB")
        rough = read(self.rough, data_size, "L")
        if self.gloss:
            rough = Image.eval(rough, lambda v: 255 - v)
        metal = read(self.metal, data_size, "L") if self.metal else None
        return color, normal, rough, metal


def hsv_tint(hue, saturation, value):
    """Repaints a scanned colour map: new hue, at least `saturation`, scaled
    brightness. The scan's grain and weave stay."""
    def apply(image):
        h, s, v = [np.asarray(c, np.float32) for c in image.convert("HSV").split()]
        h = np.full_like(h, hue * 255.0 / 360.0)
        s = np.maximum(s, saturation * 255.0)
        v = np.clip(v * value, 0, 255)
        merged = np.stack([h, s, v], -1).astype(np.uint8)
        return Image.fromarray(merged, "HSV").convert("RGB")
    return apply


def save(name, color, normal, rough, metal):
    color.save(os.path.join(OUT, name + ".jpg"), quality=86, optimize=True)
    normal.save(os.path.join(OUT, name + "_normal.jpg"), quality=92, optimize=True)
    rough.save(os.path.join(OUT, name + "_roughness.jpg"), quality=90, optimize=True)
    if metal is not None:
        metal.save(os.path.join(OUT, name + "_metallic.jpg"), quality=90, optimize=True)


def tile(name, source, tint=None):
    save(name, *source.maps(TILE_COLOR, TILE_DATA, tint))


def repeat(image, reps_x, reps_y, width, height):
    """`image` repeated reps_x by reps_y times over a width x height sheet."""
    tile_w = max(1, math.ceil(width / reps_x))
    tile_h = max(1, math.ceil(height / reps_y))
    small = np.asarray(image.resize((tile_w, tile_h), Image.LANCZOS))
    u = (np.arange(width) / width * reps_x) % 1.0
    v = (np.arange(height) / height * reps_y) % 1.0
    columns = np.minimum((u * tile_w).astype(int), tile_w - 1)
    rows = np.minimum((v * tile_h).astype(int), tile_h - 1)
    return Image.fromarray(small[rows][:, columns])


def sheet(name, source, width_m, height_m, tile_m, tint=None):
    """A sheet for a width_m x height_m layer repeating the tile every tile_m."""
    reps_x, reps_y = width_m / tile_m, height_m / tile_m

    color, normal, rough, metal = source.maps(SHEET_COLOR, SHEET_DATA, tint)
    cw = ch = SHEET_COLOR
    dw = dh = SHEET_DATA
    save(name,
         repeat(color, reps_x, reps_y, cw, ch),
         repeat(normal, reps_x, reps_y, dw, dh),
         repeat(rough, reps_x, reps_y, dw, dh),
         repeat(metal, reps_x, reps_y, dw, dh) if metal else None)


P = "Poliigon Textures/"
oak = Source("Wood068_2K-JPG/Wood068_2K_Color.jpg", "Wood068_2K-JPG/Wood068_2K_NormalGL.jpg",
             "Wood068_2K-JPG/Wood068_2K_Roughness.jpg")
walnut = Source("Wood035_8K-JPG/Wood035_8K_Color.jpg", "Wood035_8K-JPG/Wood035_8K_Normal.jpg",
                "Wood035_8K-JPG/Wood035_8K_Roughness.jpg")
marble = Source(P + "Marble/Marble 003/Marble03_COL_6K.jpg", P + "Marble/Marble 003/Marble03_NRM_6K.jpg",
                P + "Marble/Marble 003/Marble03_GLOSS_6K.jpg", gloss=True)
granite_dark = Source(P + "Marble/Marble 004/Marble04_COL_6K.jpg", P + "Marble/Marble 004/Marble04_NRM_6K.jpg",
                      P + "Marble/Marble 004/Marble04_GLOSS_6K.jpg", gloss=True)
granite_flecked = Source(P + "Marble/Marble 005/Marble05_COL_6K.jpg", P + "Marble/Marble 005/Marble05_NRM_6K.jpg",
                         P + "Marble/Marble 005/Marble05_GLOSS_6K.jpg", gloss=True)
metal = Source((P + "Metal/MetalAluminumScratched005.zip", "_COL_4K"),
               (P + "Metal/MetalAluminumScratched005.zip", "_NRM_4K"),
               (P + "Metal/MetalAluminumScratched005.zip", "_ROUGHNESS_4K"),
               (P + "Metal/MetalAluminumScratched005.zip", "_METALNESS_4K_METALNESS.jpg"))
concrete = Source(("[4K]Concrete08.zip", "_col"), ("[4K]Concrete08.zip", "_nrm"),
                  ("[4K]Concrete08.zip", "_rgh"))
fabric = Source("Fabric032_2K-JPG/Fabric032_2K_Color.jpg", "Fabric032_2K-JPG/Fabric032_2K_NormalGL.jpg",
                "Fabric032_2K-JPG/Fabric032_2K_Roughness.jpg")
carpet = Source("Carpet012_2K-JPG/Carpet012_2K_Color.jpg", "Carpet012_2K-JPG/Carpet012_2K_NormalGL.jpg",
                "Carpet012_2K-JPG/Carpet012_2K_Roughness.jpg")

# Materials of the 3D models.
tile("oak", oak)
tile("walnut", walnut)
tile("marble", marble)
tile("brushed_metal", metal)
tile("concrete", concrete)
tile("fabric_cream", fabric)
tile("fabric_teal", carpet, hsv_tint(182, 0.62, 1.55))
tile("acoustic_felt", carpet)

# Big flat layers: (name, source, layer width m, height m, tile size m).
sheet("news_floor", granite_dark, 20, 16, 2.4)
sheet("news_wall", concrete, 24, 8, 4.0)
sheet("lounge_floor", granite_flecked, 16, 12, 2.0)
sheet("lounge_rug", carpet, 4.6, 3.4, 1.2, hsv_tint(28, 0.28, 2.1))
sheet("lounge_wall", concrete, 18, 5.2, 4.0)
sheet("stage_floor", granite_dark, 22, 18, 2.4)
sheet("stage_wall", carpet, 24, 9, 1.8)
print("textures written to", OUT)
