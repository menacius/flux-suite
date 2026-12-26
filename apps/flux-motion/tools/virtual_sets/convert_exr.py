"""Turns the EXR maps of Poly Haven assets into PNG for import_stock_textures.py
and its HDR panoramas into NumPy arrays for generate_textures.py (Pillow reads
neither). Run with Blender:

    blender -b --factory-startup --python convert_exr.py -- <output folder> <file.exr|file.hdr>...
"""
import os
import sys

import bpy
import numpy as np

out, *files = sys.argv[sys.argv.index("--") + 1:]
os.makedirs(out, exist_ok=True)
for file in files:
    source = bpy.data.images.load(file)
    source.colorspace_settings.name = "Non-Color"
    pixels = np.empty(len(source.pixels), np.float32)
    source.pixels.foreach_get(pixels)
    if file.endswith(".hdr"):
        width, height = source.size
        np.save(os.path.join(out, os.path.splitext(os.path.basename(file))[0] + ".npy"),
                pixels.reshape(height, width, 4)[::-1, :, :3].astype(np.float16))
        continue
    image = bpy.data.images.new("converted", *source.size, alpha=False)
    image.colorspace_settings.name = "Non-Color"
    image.pixels.foreach_set(pixels)
    image.file_format = "PNG"
    image.save(filepath=os.path.join(out, os.path.splitext(os.path.basename(file))[0] + ".png"))
