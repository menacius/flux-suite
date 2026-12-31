"""Draws the pictures of the built-in Virtual Sets: what the LED walls show and
the views out of the windows. The photographic surface materials come from
scanned PBR sets; see import_stock_textures.py.

    python generate_textures.py <Blue Marble map> <venice_sunset.npy> <output folder> [picture...]

The world map is NASA's Blue Marble (public domain); the panorama is Poly
Haven's venice_sunset (CC0), converted by convert_exr.py. The pictures of the
podcast rooms are cut from more Poly Haven panoramas (CC0) in the same folder:
lakeside_sunrise, autumn_forest_01, kiara_8_sunset, garden_nook and
small_harbour_sunset (each _1k); the painting is the canvas of its fancy_picture_frame_01
(fancy_picture_frame_01_canvas_diff_1k.png, copied there too).
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

Image.MAX_IMAGE_PIXELS = None
EARTH, PANORAMA, OUT = sys.argv[1:4]
ONLY = sys.argv[4:]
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


def slabs(a, u, v, items, lean):
    """Slanted sheets of light: position, width, colour, strength."""
    w = a.shape[1]
    for at, width, color, power in items:
        t = u + (v - 0.5) * lean - at
        inside = 1 / (1 + np.exp(np.clip((np.abs(t) - width / 2) * w * 0.8, -50, 50)))
        shine = 0.55 + 0.45 * np.clip(t / width + 0.5, 0, 1)
        # Laid over the base: added to blue, red would turn to magenta.
        cover = (inside * power)[..., None]
        a = a * (1 - cover) + cover * shine[..., None] * np.array(color, np.float32) / 255
    return a


def news_centre():
    """The evening news look, for the news centre's screen and its header."""
    blue, sky, red = (38, 110, 220), (130, 190, 255), (214, 18, 48)
    for name, w, h, lean, items in (
            ("led_centre", 2048, 1152, 0.42, ((0.16, 0.20, blue, 0.45), (0.33, 0.012, sky, 0.8), (0.52, 0.26, blue, 0.35),
                                              (0.72, 0.045, red, 0.95), (0.785, 0.010, (255, 255, 255), 0.85),
                                              (0.93, 0.18, blue, 0.5))),
            ("led_ribbon", 3072, 256, 0.06, ((0.06, 0.10, blue, 0.5), (0.145, 0.006, sky, 0.8), (0.235, 0.022, red, 0.95),
                                             (0.262, 0.003, (255, 255, 255), 0.8), (0.765, 0.022, red, 0.95),
                                             (0.738, 0.003, (255, 255, 255), 0.8), (0.855, 0.006, sky, 0.8),
                                             (0.94, 0.10, blue, 0.5)))):
        u, v = field(w, h)
        a = ramp([(0, (4, 14, 44)), (0.5, (14, 52, 128)), (1, (5, 18, 56))], np.clip(0.5 + 0.75 * (u - 0.5) + 0.2 * (v - 0.5), 0, 1))
        save(name, slabs(a, u, v, items, lean))


def affairs_wall():
    """Two sides of one subject: blue and red light meet on a ring."""
    w, h = 2560, 1052
    u, v = field(w, h)
    x, y = (u - 0.5) * w / h, v - 0.56
    a = ramp([(0, (10, 46, 132)), (0.36, (10, 26, 78)), (0.5, (22, 14, 34)), (0.64, (82, 12, 26)), (1, (146, 20, 30))], u)
    a = a * (0.45 + 0.75 * np.exp(-((v - 0.45) / 0.5) ** 2))[..., None]
    side = ramp([(0, (92, 156, 255)), (0.47, (92, 156, 255)), (0.53, (255, 104, 92)), (1, (255, 104, 92))], u)
    r, angle = np.hypot(x, y), np.arctan2(y, x)
    light = np.zeros((h, w), np.float32)
    # Rings around the middle, each open in other places.
    for i, (radius, width, power) in enumerate(((0.30, 0.004, 0.9), (0.37, 0.022, 0.38), (0.50, 0.003, 0.6),
                                                (0.62, 0.040, 0.20), (0.80, 0.004, 0.5), (0.96, 0.060, 0.14))):
        ring = 1 / (1 + np.exp(np.clip((np.abs(r - radius) - width / 2) * h * 0.8, -50, 50)))
        light += ring * power * np.clip(0.55 + 0.75 * np.cos(2 * angle + i * 1.3), 0.08, 1)
    # Fine slanted lines, stronger to the edges.
    lines = 0.5 + 0.5 * np.cos((x + 0.35 * y) * 2 * np.pi * 26)
    light += 0.10 * lines ** 8 * np.clip(np.abs(x) - 0.42, 0, 1)
    a = screen(a, light[..., None] * side)
    a = screen(a, 0.9 * blur(light, 26)[..., None] * side)
    save("led_affairs", a)


def agency_screens():
    """What a newsroom watches, five pictures of 16:9 next to each other."""
    w, h = 768, 432
    rng = np.random.default_rng(8)
    pictures = []
    u, v = field(w, h)

    def sheet(top, bottom):
        a = ramp([(0, top), (1, bottom)], v)
        image = Image.fromarray((a * 255).astype(np.uint8))
        return image, ImageDraw.Draw(image)
    # A chart of the markets.
    image, draw = sheet((8, 20, 34), (4, 10, 18))
    for i in range(1, 6):
        draw.line((40, i * 66, w - 40, i * 66), fill=(30, 48, 66), width=2)
    walk = np.cumsum(rng.normal(0.4, 6.5, 80))
    walk = 330 - (walk - walk.min()) / np.ptp(walk) * 240
    line = [(40 + i * (w - 80) / 79, y) for i, y in enumerate(walk)]
    draw.polygon([(40, 380), *line, (w - 40, 380)], fill=(12, 62, 60))
    draw.line(line, fill=(70, 226, 170), width=6)
    pictures.append(image)
    # A weather map in bands of temperature.
    s = silk(w, h, 1.5, 5)
    a = ramp([(0, (32, 92, 176)), (0.35, (60, 170, 180)), (0.6, (236, 206, 92)), (0.85, (238, 128, 54)), (1, (206, 60, 40))],
             np.round(s * 7) / 7)
    pictures.append(Image.fromarray((a * 215).astype(np.uint8)))
    # The desk's own picture.
    pictures.append(Image.open(os.path.join(OUT, "led_centre.jpg")).resize((w, h), Image.LANCZOS))
    # The running order of the bulletin.
    image, draw = sheet((26, 32, 44), (18, 22, 32))
    draw.rectangle((0, 0, w, 54), fill=(170, 20, 40))
    for i in range(8):
        y = 74 + i * 43
        draw.rectangle((30, y, w - 30, y + 34), fill=(52, 64, 86) if i != 2 else (36, 112, 84))
        draw.rectangle((44, y + 11, 100, y + 22), fill=(150, 166, 190))
        draw.rectangle((130, y + 11, 130 + int(rng.uniform(200, 460)), y + 22), fill=(206, 214, 228))
    pictures.append(image)
    # The harbour at night, live from outside.
    city = Image.open(os.path.join(OUT, "city_night.jpg"))
    image = city.crop((300, 420, 300 + 1200, 420 + 675)).resize((w, h), Image.LANCZOS)
    draw = ImageDraw.Draw(image)
    draw.rectangle((0, h - 76, w, h - 26), fill=(18, 44, 96))
    draw.rectangle((0, h - 76, 150, h - 26), fill=(190, 20, 40))
    draw.rectangle((176, h - 58, 600, h - 44), fill=(226, 232, 242))
    pictures.append(image)
    strip = np.concatenate([np.asarray(p, np.float32) / 255 for p in pictures], 1)
    save("led_agency", strip)


def view(name, x0, y0, x1, y1, w, h, exposure=1.0, saturation=1.0, focus=0.0):
    """A part of a panorama as a camera would take it, 0..1."""
    a = np.nan_to_num(np.load(os.path.join(os.path.dirname(PANORAMA), name + "_1k.npy")).astype(np.float32), nan=1e3, posinf=1e3)
    height, width = a.shape[:2]
    a = a[int(height * y0):int(height * y1), int(width * x0):int(width * x1)].clip(0, 1e3)
    a = np.stack([np.asarray(Image.fromarray(a[..., i]).resize((w, h), Image.BICUBIC)) for i in range(3)], -1).clip(0)
    a = a / max(np.percentile(a, 70), 1e-4) * 0.5 * exposure
    a = a * (1 + a / 9) / (1 + a)
    grey = a.mean(-1, keepdims=True)
    a = np.clip(grey + (a - grey) * saturation, 0, 1) ** (1 / 2.2)
    return blur(a, focus) if focus else a


def font(name, size):
    return ImageFont.truetype(os.path.join(os.environ.get("WINDIR", "C:/Windows"), "Fonts", name), size)


def printed(a, seed, contrast=0.9, paper=(0.95, 0.925, 0.87)):
    """Ink on paper: soft blacks, warm whites and grain."""
    grain = np.random.default_rng(seed).normal(0, 0.028, a.shape[:2])[..., None]
    return np.clip(0.055 + (np.clip(a, 0, 1) * contrast + grain) * np.array(paper), 0, 1)


def mono(a, strength=1.0):
    grey = (a * np.array([0.4, 0.42, 0.18])).sum(-1, keepdims=True)
    grey = np.clip(0.5 + (grey - 0.5) * 1.25, 0, 1)
    return a * (1 - strength) + grey * strength


def prints():
    """What hangs on the walls of the podcast rooms and the sleeves of their
    records, in one sheet; build_models.py cuts it (PRINTS)."""
    sheet = np.ones((1536, 2048, 3), np.float32)

    def put(x, y, a):
        sheet[y:y + a.shape[0], x:x + a.shape[1]] = a

    def lay(w, h, ground, paint):
        image = ground if isinstance(ground, Image.Image) else Image.new("RGB", (w, h), ground)
        paint(ImageDraw.Draw(image))
        return np.asarray(image, np.float32) / 255
    put(0, 0, printed(mono(view("lakeside_sunrise", 0.50, 0.33, 0.80, 0.73, 768, 512, 0.8)), 1))
    put(768, 0, printed(view("autumn_forest_01", 0.17, 0.08, 0.36, 0.65, 512, 768, 0.75, 0.75), 2))
    put(0, 512, printed(view("small_harbour_sunset", 0.40, 0.30, 0.78, 0.68, 768, 512, 0.8, 0.8), 3))

    def poster(draw):
        heavy, plain = "framd.ttf", "georgia.ttf"
        for i, line in enumerate(("Tuesday", "night", "sessions")):
            draw.text((40, 48 + i * 128), line, font=font(heavy, 118), fill=(158, 52, 30))
        draw.rectangle((40, 474, 472, 480), fill=(44, 36, 32))
        for i, line in enumerate(("Four bands, one room", "Doors at eight", "Bring a friend")):
            draw.text((40, 506 + i * 58), line, font=font(plain, 42), fill=(44, 36, 32))
    put(1280, 0, printed(lay(512, 768, (238, 224, 196), poster), 4))

    def title(text, size, xy, ink, face="georgiab.ttf"):
        return lambda draw: draw.text(xy, text, font=font(face, size), fill=ink)

    def picture(a):
        return Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8))
    put(1792, 0, printed(lay(256, 256, picture(mono(view("kiara_8_sunset", 0.55, 0.30, 0.72, 0.64, 256, 256, 0.7))),
                             title("Slow Water", 38, (18, 16), (242, 226, 190))), 5))

    def stripes(draw):
        for i, color in enumerate(((150, 48, 28), (196, 92, 36), (226, 152, 58), (238, 204, 128))):
            draw.rectangle((0, 116 + i * 24, 256, 128 + i * 24), fill=color)
        draw.text((18, 24), "Low Tide", font=font("framd.ttf", 48), fill=(240, 220, 180))
    put(1792, 256, printed(lay(256, 256, (36, 58, 56), stripes), 6))

    def names(draw):
        for i, line in enumerate(("Marta", "& the", "Evenings")):
            draw.text((18, 34 + i * 58), line, font=font("georgiaz.ttf", 48), fill=(52, 30, 22))
    put(1792, 512, printed(lay(256, 256, (222, 162, 64), names), 7))
    put(768, 768, printed(lay(512, 512, picture(view("kiara_8_sunset", 0.52, 0.25, 0.75, 0.71, 512, 512, 0.8, 1.05)),
                              title("Kitchen Radio", 60, (34, 406), (250, 232, 200))), 8))
    save("podcast_prints", sheet[:1280])


def podcast_views():
    """The painting on the living room's screen, the old television's picture
    and the garden behind the living room's window."""
    canvas = Image.open(os.path.join(os.path.dirname(PANORAMA), "fancy_picture_frame_01_canvas_diff_1k.png")).convert("RGB")
    canvas = canvas.crop((34, 250, 990, 788)).resize((1280, 720), Image.LANCZOS)
    a = np.asarray(canvas, np.float32) / 255
    save("podcast_painting", np.clip((a - 0.06) * 1.12, 0, 1) * np.array([1.0, 0.95, 0.86]))
    w, h = 640, 480
    u, v = field(w, h)
    a = view("kiara_8_sunset", 0.46, 0.22, 0.78, 0.62, w, h, 0.8, 1.0, 1.4)
    a = a * np.array([1.0, 0.86, 0.66]) + np.array([0.05, 0.04, 0.03])
    a = a * (0.95 + 0.05 * np.cos(v * h * np.pi / 2))[..., None]
    corner = np.clip(1.12 - 1.5 * ((u - 0.5) ** 2 + (v - 0.5) ** 2), 0, 1)
    save("podcast_television", a * corner[..., None])
    save("garden_view", np.clip(view("garden_nook", 0.05, 0.18, 0.50, 0.66, 1024, 640, 1.9, 0.85, 5.0), 0, 1) * np.array([1.0, 0.95, 0.82]))


for draw_ in (news_wall, stage_walls, city_night, panorama_morning, news_loop, news_centre, affairs_wall, agency_screens,
              prints, podcast_views):
    if not ONLY or draw_.__name__ in ONLY:
        draw_()
print("pictures written to", OUT)
