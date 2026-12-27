"""Draws the pictures of the built-in Virtual Sets: what the LED walls show and
the views out of the windows. The photographic surface materials come from
scanned PBR sets; see import_stock_textures.py.

    python generate_textures.py <Blue Marble map> <venice_sunset.npy> <output folder>

The world map is NASA's Blue Marble (public domain); the panorama is Poly
Haven's venice_sunset (CC0), converted by convert_exr.py.
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

Image.MAX_IMAGE_PIXELS = None
EARTH, PANORAMA, OUT = sys.argv[1:4]
os.makedirs(OUT, exist_ok=True)


def field(w, h):
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    return x / w, y / h


def ramp(stops, t):
    """Colours (0-255) at positions, blended smoothly."""
    at = [s[0] for s in stops]
    return np.stack([np.interp(t, at, [s[1][i] / 255 for s in stops]) for i in range(3)], -1).astype(np.float32)


def blur(a, radius):
    """Gaussian blur of a float picture, by the Fourier transform."""
    if a.ndim == 3:
        return np.stack([blur(a[..., i], radius) for i in range(a.shape[-1])], -1)
    pad = int(radius * 3)
    a = np.pad(a, pad, mode="edge")
    gain = np.exp(-2 * (np.pi * radius) ** 2 * (np.fft.fftfreq(a.shape[0])[:, None] ** 2 +
                                                np.fft.rfftfreq(a.shape[1])[None, :] ** 2))
    return np.fft.irfft2(np.fft.rfft2(a) * gain, a.shape)[pad:-pad, pad:-pad]


def save(name, a, quality=90):
    # A little noise keeps the soft gradients free of bands.
    grain = np.random.default_rng(5).normal(0, 0.6 / 255, a.shape[:2])[..., None]
    Image.fromarray((np.clip(a + grain, 0, 1) * 255 + 0.5).astype(np.uint8)).save(
        os.path.join(OUT, name + ".jpg"), quality=quality, optimize=True)


def screen(base, light):
    return 1 - (1 - np.clip(base, 0, 1)) * (1 - np.clip(light, 0, 1))


def news_wall():
    """World map in dots of light over deep blue, for the curved video wall."""
    w, h = 2560, 912
    u, v = field(w, h)
    base = ramp([(0, (5, 12, 38)), (0.45, (12, 46, 120)), (0.75, (16, 66, 158)), (1, (6, 18, 56))],
                0.5 + 0.42 * np.cos((u - 0.5) * 2.6) - 0.35 * v)
    # Wide soft beams.
    for at, width, slope, power in ((0.2, 0.05, 0.22, 0.10), (0.34, 0.012, 0.22, 0.16), (0.71, 0.08, -0.18, 0.10),
                                    (0.86, 0.015, -0.18, 0.15)):
        beam = np.exp(-((u - at - slope * (v - 0.5)) / width) ** 2) * power
        base = screen(base, beam[..., None] * np.array([0.35, 0.7, 1.0]))
    # Land, sampled on a grid of dots.
    earth = Image.open(EARTH)
    earth.draft("RGB", (5400, 2700))
    earth = np.asarray(earth.convert("RGB").resize((1440, 720), Image.BOX), np.float32)
    land = (earth[..., 0] > earth[..., 2] * 0.92) | (earth.min(-1) > 150)
    pitch, dots = 9, Image.new("L", (w * 2, h * 2))
    draw = ImageDraw.Draw(dots)
    rng = np.random.default_rng(3)
    for row in range(h // pitch):
        for col in range(w // pitch):
            x, y = (col + 0.5) * pitch, (row + 0.5) * pitch
            lat, lon = 82 - y / h * 140, x / w * 360 - 180
            if lat < -57 or not land[min(int((90 - lat) * 4), 719), int((lon + 180) * 4) % 1440]:
                continue
            r = 2.5 * 2
            draw.ellipse((x * 2 - r, y * 2 - r, x * 2 + r, y * 2 + r), fill=int(rng.uniform(95, 200)))
    dots = np.asarray(dots.resize((w, h), Image.LANCZOS), np.float32) / 255
    base = screen(base, dots[..., None] * np.array([0.36, 0.78, 1.0]) + blur(dots, 14)[..., None] * np.array([0.1, 0.35, 0.8]))
    # Routes between cities.
    lines = Image.new("L", (w * 2, h * 2))
    draw = ImageDraw.Draw(lines)

    def place(lat, lon):
        return np.array([(lon + 180) / 360 * w * 2, (82 - lat) / 140 * h * 2])
    cities = [place(*c) for c in ((38, 24), (51, 0), (40.7, -74), (34, -118), (-23, -46), (35.7, 139.7), (1.3, 103.8),
                                  (-33.9, 151), (25, 55), (-1.3, 36.8), (55.7, 37.6), (19, 73))]
    for i, j in ((0, 1), (0, 2), (0, 8), (0, 10), (1, 2), (2, 3), (2, 4), (8, 11), (11, 6), (6, 5), (6, 7), (0, 9), (5, 3)):
        a, b = cities[i], cities[j]
        mid = (a + b) / 2 - np.array([0, np.linalg.norm(b - a) * 0.22])
        t = np.linspace(0, 1, 90)[:, None]
        draw.line([tuple(p) for p in (1 - t) ** 2 * a + 2 * t * (1 - t) * mid + t * t * b], fill=150, width=3)
    for x, y in cities:
        draw.ellipse((x - 9, y - 9, x + 9, y + 9), fill=255)
        draw.ellipse((x - 24, y - 24, x + 24, y + 24), outline=170, width=3)
    lines = np.asarray(lines.resize((w, h), Image.LANCZOS), np.float32) / 255
    base = screen(base, lines[..., None] * np.array([0.75, 0.93, 1.0]) + 1.6 * blur(lines, 6)[..., None] * np.array([0.25, 0.6, 1.0]))
    save("led_news", base * 0.95)


def silk(w, h, scale, seed):
    """Folded light, as slow silk: 0..1."""
    u, v = field(w, h)
    x, y = u * w / h * scale, v * scale
    rng = np.random.default_rng(seed)
    for i in range(5):
        a, f = rng.uniform(0, 2 * np.pi, 2), 0.9 + i * 0.55
        x = x + 0.55 / (i + 1) * np.sin(y * f + a[0])
        y = y + 0.55 / (i + 1) * np.sin(x * f * 0.8 + a[1])
    return 0.5 + 0.5 * np.sin(x * 1.7 + y * 0.9)


def stage_walls():
    """One event look for the wide screen and the two columns."""
    colors = [(0, (14, 8, 44)), (0.35, (62, 22, 128)), (0.62, (170, 34, 132)), (0.84, (255, 104, 96)), (1, (255, 196, 140))]
    for name, w, h, scale, seed in (("led_stage", 740, 2048, 5.2, 9), ("led_stage_wide", 2048, 1152, 3.0, 4)):
        s = silk(w, h, scale, seed)
        u, v = field(w, h)
        a = ramp(colors, np.clip(s ** 1.7 * (0.62 + 0.45 * v), 0, 1))
        fold = np.clip(np.gradient(s, axis=1) * w * 0.05, -0.12, 0.3)
        save(name, np.clip(a * (1 + fold[..., None]), 0, 1))


def city_night():
    """City at night from a high window, out of focus as a camera sees it."""
    w, h = 2048, 1268
    u, v = field(w, h)
    a = ramp([(0, (9, 14, 34)), (0.35, (22, 30, 62)), (0.55, (66, 56, 82)), (0.66, (128, 84, 78)), (1, (40, 32, 44))], v)
    rng = np.random.default_rng(121)
    lights = np.zeros((h, w, 3), np.float32)
    warm = np.array([[1.0, 0.72, 0.38], [1.0, 0.84, 0.6], [0.95, 0.95, 1.0], [1.0, 0.6, 0.28]])
    for layer in range(4):
        near = layer / 3
        shade = np.array([0.105, 0.09, 0.13]) * (1 - near) + np.array([0.02, 0.022, 0.035]) * near
        x = -40
        while x < w:
            bw = int(rng.uniform(50, 120) * (1 + 1.3 * near))
            top = int(h * (0.62 - rng.gamma(2.0, 0.055) * (1.35 - 0.35 * near) + 0.13 * near))
            x0, x1 = max(x, 0), min(x + bw, w)
            if x1 > x0:
                a[top:, x0:x1] = shade * rng.uniform(0.85, 1.15)
                lights[top:, x0:x1] = 0
                sx, sy = int(9 + 9 * near), int(13 + 12 * near)
                lit = rng.uniform(0.12, 0.4)
                for wy in range(top + sy, h - sy, sy):
                    whole = rng.random() < 0.05
                    for wx in range(x0 + 5, x1 - sx, sx):
                        if whole or rng.random() < lit:
                            lights[wy:wy + sy // 2, wx:wx + int(sx * 0.6)] = warm[rng.integers(4)] * rng.uniform(0.15, 0.75)
            x += bw + int(rng.uniform(0, 26))
        # Haze between the rows of buildings.
        a = a * 0.88 + np.array([0.24, 0.17, 0.19]) * 0.12 * np.exp(-((v - 0.68) / 0.2) ** 2)[..., None] + a * 0.02
    # Street lamps and cars: points that open into discs.
    points = np.zeros((h, w, 3), np.float32)
    for _ in range(110):
        px, py = int(rng.random() * w), int(h * rng.uniform(0.74, 0.99))
        points[py:py + 3, px:px + 3] = warm[rng.integers(4)] * rng.uniform(8, 30) if rng.random() < 0.8 \
            else np.array([1.0, 0.12, 0.08]) * rng.uniform(8, 24)

    def discs(image, r):
        k = np.hypot(*np.mgrid[-r:r + 1, -r:r + 1]) <= r
        pad = np.zeros((h, w), np.float32)
        pad[:2 * r + 1, :2 * r + 1] = k / k.sum()
        kernel = np.fft.rfft2(np.roll(pad, (-r, -r), (0, 1)))
        return np.stack([np.fft.irfft2(np.fft.rfft2(image[..., i]) * kernel, (h, w)) for i in range(3)], -1)
    picture = discs(a ** 2.2 + lights * 1.5, 5) + discs(points, 13)
    save("city_night", np.clip(picture, 0, None) ** (1 / 2.2))


def panorama_morning():
    """Open water and a far shore under a low sun."""
    a = np.load(PANORAMA).astype(np.float32)
    h, w = a.shape[:2]
    # Free of the quay and its people.
    a = a[int(h * 0.355):int(h * 0.560), int(w * 0.312):int(w * 0.722)]
    a = np.nan_to_num(a, nan=1e3, posinf=1e3).clip(0, 1e3)  # the sun's own disc
    a = np.stack([np.asarray(Image.fromarray(a[..., i]).resize((2560, 960), Image.LANCZOS)) for i in range(3)], -1)
    a = np.clip(a / np.percentile(a, 80) * 0.62, 0, None)
    a = a * (1 + a / 9) / (1 + a)  # rolls the sun off
    grey = a.mean(-1, keepdims=True)
    a = np.clip((grey + (a - grey) * 1.2) * 1.45, 0, None)
    # The sun and its glitter burn out to white, not to yellow.
    peak = a.max(-1, keepdims=True)
    burnt = np.clip((peak - 0.85) / 0.35, 0, 1)
    a = a * (1 - burnt) + burnt * np.minimum(peak, 1) * np.array([1.0, 0.95, 0.84])
    save("panorama_morning", np.clip(a, 0, 1) ** (1 / 2.2))


def news_loop():
    """Calm branding for the upright display of the news studio."""
    w, h = 740, 1480
    u, v = field(w, h)
    a = ramp([(0, (245, 247, 250)), (0.5, (214, 224, 236)), (1, (178, 196, 218))], np.clip(v + 0.25 * (u - 0.5), 0, 1))
    for at, width, color in ((0.30, 0.16, (200, 16, 38)), (0.47, 0.035, (232, 52, 66)), (0.78, 0.20, (18, 44, 88)),
                             (0.945, 0.02, (70, 112, 176))):
        t = v + (u - 0.5) * 0.42
        inside = 1 / (1 + np.exp(np.clip((np.abs(t - at) - width / 2) * h * 0.9, -50, 50)))
        shine = 0.82 + 0.3 * u
        a = a * (1 - inside[..., None]) + inside[..., None] * shine[..., None] * np.array(color) / 255
    save("led_studio", a)


for draw_ in (news_wall, stage_walls, city_night, panorama_morning, news_loop):
    draw_()
print("pictures written to", OUT)
