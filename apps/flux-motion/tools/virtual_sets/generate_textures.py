"""Bakes the picture textures of the built-in Virtual Sets: the LED wall
content and the window view. These are artwork, not materials, so they are
drawn here. The photographic surface materials (wood, marble, concrete,
fabric, metal, ...) come from scanned PBR sets; see import_stock_textures.py.

    python generate_textures.py <output folder>
"""
import os
import sys

import numpy as np
from PIL import Image

OUT = sys.argv[1] if len(sys.argv) > 1 else "textures"
N = 1024
os.makedirs(OUT, exist_ok=True)


# ── helpers ─────────────────────────────────────────────────────────────
def fnoise(shape, beta, seed):
    """Tileable fractal noise, zero mean and unit deviation."""
    g = np.random.default_rng(seed)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    f = np.hypot(fx, fy)
    f[0, 0] = 1
    spec = f ** (-beta) * np.exp(2j * np.pi * g.random(shape))
    spec[0, 0] = 0
    n = np.real(np.fft.ifft2(spec))
    return (n - n.mean()) / n.std()


def norm01(a):
    a = a - a.min()
    return a / max(a.max(), 1e-9)


def mix(c0, c1, t):
    c0 = np.asarray(c0, np.float32)[None, None, :] / 255.0
    c1 = np.asarray(c1, np.float32)[None, None, :] / 255.0
    return c0 + (c1 - c0) * t[..., None]


def save_rgb(name, rgb, quality=90):
    v = np.clip(rgb, 0, 1) * 255.0
    img = Image.fromarray(v.astype(np.uint8), "RGB")
    img.save(os.path.join(OUT, name + ".jpg"), quality=quality, optimize=True)


def save_gray(name, g):
    v = np.clip(g, 0, 1) * 255.0
    Image.fromarray(v.astype(np.uint8), "L").save(os.path.join(OUT, name + ".png"), optimize=True)


def save_normal(name, height, strength):
    """Tangent-space normal map (+Y up, OpenGL) from a tileable height field."""
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5 * strength
    dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5 * strength
    nx, ny, nz = -dx, dy, np.ones_like(height)
    length = np.sqrt(nx * nx + ny * ny + nz * nz)
    rgb = np.stack([nx / length, ny / length, nz / length], -1) * 0.5 + 0.5
    img = Image.fromarray((rgb * 255).astype(np.uint8), "RGB")
    img.resize((N // 2, N // 2), Image.LANCZOS).save(
        os.path.join(OUT, name + ".png"), optimize=True)


yy, xx = np.mgrid[0:N, 0:N].astype(np.float32) / N


# ── emissive backdrops ──────────────────────────────────────────────────
def news_wall():
    """Abstract newsroom wall: deep blue light field, map grid and bokeh."""
    w, h = 2048, 1024
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    u, v = x / w, y / h
    base = mix((6, 18, 52), (18, 78, 170), np.clip(1.1 - v - 0.3 * np.abs(u - 0.5), 0, 1))
    grid = (((u * 48) % 1.0 < 0.03) | ((v * 24) % 1.0 < 0.03)).astype(np.float32)
    base += grid[..., None] * np.array([0.05, 0.12, 0.25])
    rng = np.random.default_rng(111)
    for _ in range(90):
        cx, cy, r = rng.random() * w, rng.random() * h, rng.uniform(10, 60)
        d = np.hypot(x - cx, y - cy) / r
        glow = np.clip(1 - d, 0, 1) ** 1.6 * rng.uniform(0.05, 0.35)
        base += glow[..., None] * np.array([0.35, 0.65, 1.0])
    sweep = np.exp(-((u - 0.62 + 0.25 * v) / 0.05) ** 2) * 0.35
    base += sweep[..., None] * np.array([0.4, 0.8, 1.0])
    img = np.clip(base, 0, 1)
    Image.fromarray((img * 255).astype(np.uint8), "RGB").save(
        os.path.join(OUT, "led_news.jpg"), quality=90, optimize=True)


def stage_wall():
    """Concert/stage LED backdrop: violet-magenta waves with a pixel pitch."""
    w, h = 2048, 1024
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    u, v = x / w, y / h
    waves = 0.5 + 0.5 * np.sin((u * 5.0 + np.sin(v * 6.0 + u * 3.0) * 0.4) * np.pi * 2)
    field = mix((40, 8, 90), (255, 40, 140), np.clip(waves * (1.2 - v), 0, 1))
    field += np.exp(-((v - 0.85) / 0.12) ** 2)[..., None] * np.array([0.9, 0.4, 0.1])
    pitch = (((x % 6) < 5) & ((y % 6) < 5)).astype(np.float32) * 0.25 + 0.75
    img = np.clip(field * pitch[..., None], 0, 1)
    Image.fromarray((img * 255).astype(np.uint8), "RGB").save(
        os.path.join(OUT, "led_stage.jpg"), quality=90, optimize=True)


def city_dusk():
    """Window view for the lounge: city skyline at dusk with lit windows."""
    w, h = 2048, 1024
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    v = y / h
    sky = mix((250, 168, 110), (38, 52, 104), np.clip(1.15 - v * 1.6, 0, 1) ** 0.8)
    rng = np.random.default_rng(121)
    img = sky.copy()
    for layer, (shade, top) in enumerate([(0.32, 0.42), (0.18, 0.52), (0.08, 0.62)]):
        px = 0
        while px < w:
            bw = int(rng.uniform(40, 150))
            bh = rng.uniform(top, 0.95)
            y0 = int(h * (1 - bh) * 0.9 + h * 0.08)
            img[y0:, px:px + bw] = np.array([0.06, 0.07, 0.12]) + shade * 0.25
            for wy in range(y0 + 8, h, 14):
                for wx in range(px + 6, px + bw - 6, 11):
                    if rng.random() < 0.38 - layer * 0.08:
                        img[wy:wy + 6, wx:wx + 5] = np.array([1.0, 0.82, 0.5]) * rng.uniform(0.55, 1.0)
            px += bw + int(rng.uniform(0, 12))
    save_rgb("city_dusk", img)


news_wall()
stage_wall()
city_dusk()
print("textures written to", OUT)
