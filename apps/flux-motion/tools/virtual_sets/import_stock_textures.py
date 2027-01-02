"""Builds the surface materials of the built-in Virtual Sets from scanned PBR
texture sets (colour, normal, roughness, metalness).

Every source is CC0 (public domain), so the results may be shipped: Poly Haven
(polyhaven.com) and ambientCG (ambientcg.com). They live in a local stock
library, not in the repository; only the converted results in
data/virtual-sets/textures are. Run:

    python import_stock_textures.py <stock folder> <converted EXR folder> <output folder> [material...]

The converted EXR folder holds the .exr maps as .png; see convert_exr.py.
`--list-exr <stock folder>` prints the files it needs.

Two kinds of output are written:

* material tiles for the 3D models (one seamless tile per material), and
* sheets for the polished floors, flat layers that show a map once and do not
  repeat it. Their colour is even, so they carry only the wear of the polish.

Every material gets <name>.jpg (colour), <name>_normal.jpg (tangent space,
+Y up), <name>_roughness.jpg and, for metal, <name>_metallic.jpg.
"""
import os
import sys

import numpy as np
from PIL import Image

Image.MAX_IMAGE_PIXELS = None
LIST = sys.argv[1:2] == ["--list-exr"]
STOCK = sys.argv[2 if LIST else 1]
EXR = "" if LIST else sys.argv[2]
OUT = "" if LIST else sys.argv[3]
ONLY = [] if LIST else sys.argv[4:]


def path(relative):
    if relative.endswith(".exr") and not LIST:
        return os.path.join(EXR, os.path.basename(relative)[:-4] + ".png")
    return os.path.join(STOCK, relative)


def poly(name, prefix=None, normal="exr", rough="exr", color="jpg", metal=None, words=("rough", "metal")):
    """The maps of a Poly Haven asset. `words`: how its files name the last two."""
    base = f"Poly Haven/{name}/textures/{prefix or name}_"
    return dict(color=f"{base}diff_1k.{color}", normal=f"{base}nor_gl_1k.{normal}",
                rough=f"{base}{words[0]}_1k.{rough}", metal=f"{base}{words[1]}_1k.{metal}" if metal else None)


def ambient(folder, normal="NormalGL"):
    base = f"Textures/{folder}-JPG/{folder}_"
    return dict(color=base + "Color.jpg", normal=base + normal + ".jpg", rough=base + "Roughness.jpg", metal=None)


def grade(value=1.0, saturation=1.0, tint=(1, 1, 1), contrast=1.0):
    """Repaints a colour map; the scan's grain and weave stay."""
    def apply(a):
        grey = a.mean(-1, keepdims=True)
        a = grey + (a - grey) * saturation
        mean = a.mean((0, 1), keepdims=True)
        return (mean + (a - mean) * contrast) * value * np.array(tint)
    return apply


# name: (source, size of the colour map, size of the data maps, colour change)
TILES = {
    "oak": (ambient("Wood068_2K"), 1024, 1024, grade(0.95, 0.95, (1.02, 0.98, 0.90))),
    "walnut": (ambient("Wood035_8K", "Normal"), 1024, 1024, grade(0.8, 0.9, contrast=0.55)),
    "marble": (ambient("Marble014_2K", "Normal"), 1024, 1024, grade(1.06, 0.18, (1.0, 1.0, 1.01), 1.15)),
    "fabric_cream": (ambient("Fabric032_2K"), 1024, 1024, None),
    "fabric_black": (ambient("Fabric032_2K"), 512, 512, grade(0.34, 0.2)),
    "acoustic_felt": (ambient("Carpet012_2K"), 1024, 1024, grade(0.75, 0.3)),
    "lounge_rug": (ambient("Carpet012_2K"), 1024, 1024, grade(2.9, 0.5, (1.08, 1.0, 0.88), 0.4)),
    "lounge_floor": (poly("wood_floor"), 1024, 1024, grade(0.9, 0.8)),
    "plaster": (poly("beige_wall_001", rough="jpg"), 1024, 1024, grade(1.0, 0.7)),
    # Furniture, plants and vases (build_models.py takes their geometry).
    "chair_wood": (poly("modern_arm_chair_01", "modern_arm_chair_01_legs", "png", "png", "png"), 512, 512, None),
    "chair_leather": (poly("modern_arm_chair_01", "modern_arm_chair_01_pillow", "png", "png", "png"), 1024, 1024, None),
    "plant_tall_leaves": (poly("potted_plant_01", "potted_plant_01_leaves", "png", "png", "png"), 1024, 512, None),
    "plant_tall_pot": (poly("potted_plant_01", "potted_plant_01_pot", "png", "png", "png"), 512, 512, grade(0.75, 0.25)),
    "plant_low_leaves": (poly("potted_plant_02", "potted_plant_02_leaves", "png", "png", "png"), 1024, 512, None),
    "plant_low_pot": (poly("potted_plant_02", "potted_plant_02_pot", "png", "png", "png"), 512, 512, grade(0.75, 0.25)),
    "table_round": (poly("coffee_table_round_01", metal="exr"), 1024, 512, None),
    "vase_tall": (poly("ceramic_vase_01", rough="jpg"), 512, 512, None),
    "vase_wide": (poly("ceramic_vase_02", rough="jpg"), 512, 512, None),
    # The two podcast rooms.
    "brick_warm": (poly("red_bricks_04", rough="jpg"), 1024, 1024, grade(1.18, 0.5, (1.03, 1.0, 0.96), 0.9)),
    "parquet": (poly("herringbone_parquet"), 1024, 1024, grade(1.0, 0.95)),
    "leather_cognac": (poly("leather_white"), 512, 512, grade(1.0, 0.2, (0.88, 0.52, 0.31), 1.6)),
    "cabinet_walnut": (poly("modern_wooden_cabinet"), 1024, 1024, grade(1.25, 0.9)),
    "cabinet_drawers": (poly("drawer_cabinet", rough="jpg", metal="exr", words=("roughness", "metallic")), 1024, 512, None),
    "television": (poly("Television_01", rough="jpg", metal="exr", words=("roughness", "metallic")), 1024, 512, None),
    "boombox": (poly("boombox", metal="exr"), 1024, 512, None),
    "boombox_speakers": (dict(color="Poly Haven/boombox/textures/boombox_speakers_diff_1k.png", normal=None,
                              rough="Poly Haven/boombox/textures/boombox_speakers_rough_1k.png", metal=None), 512, 512, None),
    "ukulele": (poly("Ukulele_01", rough="jpg", metal="exr", words=("roughness", "metallic")), 1024, 512, None),
    "basket": (poly("wicker_basket_02"), 512, 512, None),
    "succulent": (poly("potted_plant_04"), 512, 512, None),
}


# Another colour of a surface above: only the colour map, the rest is shared.
PAINTED = {
    "plaster_olive": ("plaster", grade(1.0, 0.0, (0.60, 0.63, 0.49), 0.8)),
    "plaster_sand": ("plaster", grade(1.0, 0.25, (1.42, 1.30, 1.13), 0.8)),
    "fabric_rust": ("fabric_cream", grade(1.0, 0.0, (0.61, 0.355, 0.26), 1.2)),
    "fabric_mustard": ("fabric_cream", grade(1.0, 0.0, (0.82, 0.60, 0.29), 1.2)),
    "rug_clay": ("lounge_rug", grade(1.0, 0.0, (0.64, 0.38, 0.27), 1.3)),
}


# Scans that shine too much for a lit studio: 0 leaves them, 1 makes them matt.
MATTER = {"chair_leather": 0.45, "oak": 0.4, "fabric_black": 0.7, "fabric_cream": 0.5, "leather_cognac": 0.3,
          "parquet": 0.25}


def read(relative, size, mode):
    image = Image.open(path(relative))
    if image.mode.startswith("I"):  # 16 bits
        image = Image.fromarray((np.asarray(image).astype(np.float32) / 257).astype(np.uint8))
    image = image.convert(mode)
    return image if image.size == (size, size) else image.resize((size, size), Image.LANCZOS)


def save(name, image, quality):
    image.save(os.path.join(OUT, name + ".jpg"), quality=quality, optimize=True)


def tile(name, source, color_size, data_size, change):
    color = read(source["color"], color_size, "RGB")
    if change:
        color = Image.fromarray(np.clip(change(np.asarray(color, np.float32)), 0, 255).astype(np.uint8))
    save(name, color, 88)
    if source["normal"]:
        save(name + "_normal", read(source["normal"], data_size, "RGB"), 90)
    keep = 1 - MATTER.get(name, 0)
    if source["rough"]:
        save(name + "_roughness", read(source["rough"], data_size, "L").point(lambda v: 255 - (255 - v) * keep), 88)
    if source["metal"]:
        save(name + "_metallic", read(source["metal"], data_size, "L"), 88)


def noise(size, beta, seed):
    """Tileable fractal noise, zero mean and unit deviation."""
    g = np.random.default_rng(seed)
    f = np.hypot(np.fft.fftfreq(size)[:, None], np.fft.fftfreq(size)[None, :])
    f[0, 0] = 1
    spectrum = f ** -beta * np.exp(2j * np.pi * g.random((size, size)))
    spectrum[0, 0] = 0
    n = np.real(np.fft.ifft2(spectrum))
    return (n - n.mean()) / n.std()


def polished_floor(name, color, seed, joints=None):
    """A sealed studio floor: one colour, clouds in it and scuffs in its shine.
    The roughness multiplies the layer's. `joints`: slabs along and across."""
    n = 2048
    clouds, fine, scuffs = noise(n, 1.6, seed), noise(n, 0.7, seed + 1), noise(n, 1.1, seed + 2)
    shade = 1 + 0.05 * clouds + 0.035 * fine
    rough = 0.55 + 0.09 * scuffs + 0.05 * clouds
    if joints:
        y, x = np.mgrid[0:n, 0:n] / n
        line = np.zeros((n, n), bool)
        for axis, count in ((x, joints[0]), (y, joints[1])):
            at = (axis * count) % 1.0
            line |= np.minimum(at, 1 - at) * n / count < 1.0
        slab = np.random.default_rng(seed).normal(1, 0.03, joints[::-1])
        shade = shade * slab[(y * joints[1]).astype(int), (x * joints[0]).astype(int)]
        shade[line] *= 0.45
        rough[line] = 1.0
    image = np.clip(shade[..., None] * np.array(color) * 255, 0, 255).astype(np.uint8)
    save(name, Image.fromarray(image), 88)
    save(name + "_roughness", Image.fromarray((np.clip(rough, 0.25, 1) * 255).astype(np.uint8)), 85)


def brushed_metal():
    """Satin finish: hair lines along U in the shine of a plain metal."""
    n = 512
    lines = np.repeat(np.random.default_rng(7).normal(0, 1, (n, 1)), n, 1)
    drift = noise(n, 1.4, 8)
    rough = 0.34 + 0.05 * lines + 0.03 * drift
    save("brushed_metal_roughness", Image.fromarray((np.clip(rough, 0.1, 1) * 255).astype(np.uint8)), 90)


if LIST:
    for source, *_ in TILES.values():
        for file in source.values():
            if file and file.endswith(".exr"):
                print(path(file))
else:
    os.makedirs(OUT, exist_ok=True)
    for name, options in TILES.items():
        if not ONLY or name in ONLY:
            tile(name, *options)
    for name, (surface, paint) in PAINTED.items():
        if not ONLY or name in ONLY:
            source, size, _, change = TILES[surface]
            tile(name, dict(source, normal=None, rough=None, metal=None), size, 0,
                 (lambda a: paint(change(a))) if change else paint)
    if not ONLY:
        brushed_metal()
        polished_floor("news_floor", (0.20, 0.215, 0.245), 11)
        polished_floor("stage_floor", (0.13, 0.13, 0.145), 23)
        polished_floor("studio_floor", (0.60, 0.59, 0.57), 37, (14, 11))
    print("textures written to", OUT)
