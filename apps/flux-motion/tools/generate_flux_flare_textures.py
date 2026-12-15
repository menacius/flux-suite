"""Bakes the optical textures of Flux Flare from simulated lens apertures.

Every picture here is computed (diffraction, defocus, aberration, noise), so the
set is Flux's own and reproducible from a fixed seed.
"""
import os, sys
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

OUT = sys.argv[1] if len(sys.argv) > 1 else "tex"
os.makedirs(OUT, exist_ok=True)
rng = np.random.default_rng(7)


def save(name, rgb, gamma=2.2):
    v = np.clip(rgb, 0, 1) ** (1 / gamma)
    v = v * 255 + rng.random(v.shape) - 0.5
    Image.fromarray(np.clip(v, 0, 255).astype(np.uint8)).save(os.path.join(OUT, name + ".png"))


def grid(n):
    y, x = np.mgrid[-n // 2:n // 2, -n // 2:n // 2].astype(np.float32)
    return x, y, np.hypot(x, y)


def fnoise(shape, beta, seed):
    """Periodic fractal noise, zero mean and unit deviation."""
    g = np.random.default_rng(seed)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    f = np.hypot(fx, fy)
    f[0, 0] = 1
    spec = f ** (-beta) * np.exp(2j * np.pi * g.random(shape))
    spec[0, 0] = 0
    n = np.real(np.fft.ifft2(spec))
    return (n - n.mean()) / n.std()


def spectral_weights(lams):
    mu = np.array([610.0, 545.0, 455.0])
    sd = np.array([45.0, 42.0, 35.0])
    w = np.exp(-0.5 * ((lams[:, None] - mu) / sd) ** 2)
    return w / w.sum(0)


def aperture(n, radius, blades=0, dust=0, dust_size=(1, 4), fibres=0, irregular=0.0, seed=1):
    g = np.random.default_rng(seed)
    big = n * 2
    img = Image.new("L", (big, big), 0)
    d = ImageDraw.Draw(img)
    c, r = big / 2, radius * 2
    if blades:
        a = np.linspace(0, 2 * np.pi, blades, endpoint=False) + 0.13
        a += g.normal(0, irregular, blades)
        rr = r * (1 + g.normal(0, irregular * 0.5, blades))
        d.polygon([(c + rr[i] * np.cos(a[i]), c + rr[i] * np.sin(a[i])) for i in range(blades)], fill=255)
    else:
        d.ellipse([c - r, c - r, c + r, c + r], fill=255)
    for _ in range(dust):
        rho, th = r * np.sqrt(g.random()), g.random() * 2 * np.pi
        s = g.uniform(*dust_size) * 2
        x, y = c + rho * np.cos(th), c + rho * np.sin(th)
        d.ellipse([x - s, y - s, x + s, y + s], fill=int(g.uniform(0, 110)))
    for _ in range(fibres):
        x, y = c + g.uniform(-r, r), c + g.uniform(-r, r)
        th = g.random() * np.pi
        pts = [(x, y)]
        for _ in range(6):
            th += g.normal(0, 0.25)
            x, y = x + np.cos(th) * r * 0.09, y + np.sin(th) * r * 0.09
            pts.append((x, y))
        d.line(pts, fill=int(g.uniform(20, 140)), width=int(g.integers(1, 4)))
    return np.asarray(img.resize((n, n), Image.LANCZOS), np.float32) / 255.0


def starburst(ap, size=1024, curve=0.42, smear=7.0, gain=1.0, falloff=1.6, isolate=0.0):
    """Polychromatic far field of the aperture: the glare a bright point makes."""
    n = ap.shape[0]
    psf = np.abs(np.fft.fftshift(np.fft.fft2(ap))) ** 2
    psf = psf.astype(np.float32) / psf.max()
    psf = ndimage.gaussian_filter(psf, 0.7)
    lams = np.linspace(430, 670, 28)
    w = spectral_weights(lams)
    x, y, _ = grid(size)
    out = np.zeros((size, size, 3), np.float32)
    for i, lam in enumerate(lams):
        s = 550.0 / lam
        coords = np.array([y * s + n / 2, x * s + n / 2])
        out += ndimage.map_coordinates(psf, coords, order=1, mode="constant")[..., None] * w[i]
    # smear along the radius so speckle becomes continuous streaking light
    nr, na = size // 2, 2048
    rr = np.arange(nr, dtype=np.float32)
    th = np.linspace(0, 2 * np.pi, na, endpoint=False)
    pc = np.array([size / 2 + rr[None, :] * np.sin(th)[:, None], size / 2 + rr[None, :] * np.cos(th)[:, None]])
    r = np.hypot(x, y)
    ang = (np.arctan2(y, x) % (2 * np.pi)) / (2 * np.pi) * na
    for c in range(3):
        polar = ndimage.map_coordinates(out[..., c], pc, order=1)
        polar = ndimage.gaussian_filter(polar, (0.6, smear), mode=("wrap", "nearest"))
        out[..., c] = ndimage.map_coordinates(polar, np.array([ang, r]), order=1, mode="grid-wrap")
    if isolate:
        # take away part of the even haze so the individual rays stand out
        ri = np.minimum(r.astype(np.int32), size)
        for c in range(3):
            order = ndimage.median(out[..., c], labels=ri, index=np.arange(size + 1))
            base = ndimage.gaussian_filter1d(np.nan_to_num(order), 3)[ri]
            near = np.clip((r - size * 0.015) / (size * 0.14), 0, 1)
            out[..., c] = np.clip(out[..., c] - isolate * near * base, 0, None)
    lum = out.mean(-1)
    ring = lum[(r > size * 0.07) & (r < size * 0.2)]
    ref = np.percentile(ring, 99.0)
    k = np.clip(out / ref, 0, None)
    lk = k.mean(-1, keepdims=True) + 1e-9
    out = k * (lk ** curve / lk) * 0.62 * gain
    t = np.clip(r / (size * 0.5), 0, 1)
    out *= ((1 - t) ** falloff * (1 - 0.7 * np.exp(-(r / (size * 0.03)) ** 2)))[..., None]
    out *= np.clip((size * 0.49 - r) / (size * 0.06), 0, 1)[..., None]
    return soft_core(out, r, size)


def soft_core(out, r, size):
    """The central lobe of the far field is the hot core's job: clipped flat it
    left a disc with a hard rim that showed on dim lights as a dark ring.
    Continue the halo's own falloff inward and roll it off into white."""
    lum = out.mean(-1)
    step = size // 64
    radii = np.arange(0, size // 2, step)
    profile = np.array([lum[(r >= a) & (r < a + step)].mean() for a in radii])
    start = int(np.argmax(profile < 0.7))          # first ring under the lobe
    a0, a1 = radii[start] + step / 2, radii[start] * 2.5 + step / 2
    v0 = profile[start]
    v1 = profile[min(len(profile) - 1, int(round(a1 / step)))]
    power = np.log(max(v0, 1e-6) / max(v1, 1e-6)) / np.log(a1 / a0)
    model = v0 * (a0 / np.maximum(r, 1.0)) ** power
    scale = np.where(r < a0, np.minimum(1.0, model / np.maximum(lum, 1e-9)), 1.0)
    out = out * scale[..., None]
    knee = 0.4
    over = np.maximum(out - knee, 0.0)
    return np.where(out > knee, knee + (1 - knee) * (1 - np.exp(-over / (1 - knee))), out)


def ghost(seed, blades, irregular, z, rim, mottle, dust, blur):
    """Near field of a dusty aperture: a defocused internal reflection."""
    n, rad = 1024, 205.0
    ap = aperture(n, rad, blades, dust, (1.5, 9), dust // 8, irregular, seed)
    ap = ndimage.gaussian_filter(ap, 1.5)
    fx = np.fft.fftfreq(n)[None, :]
    fy = np.fft.fftfreq(n)[:, None]
    f2 = (fx * fx + fy * fy).astype(np.float32)
    spec = np.fft.fft2(ap)
    x, y, r = grid(n)
    lams = np.linspace(440, 660, 9)
    w = spectral_weights(lams)
    out = np.zeros((n, n, 3), np.float32)
    for i, lam in enumerate(lams):
        u = np.fft.ifft2(spec * np.exp(-1j * np.pi * z * (lam / 550.0) * f2))
        inten = (np.abs(u) ** 2).astype(np.float32)
        s = 1.0 + (lam - 550.0) / 550.0 * 0.13      # lateral colour at the rim
        coords = np.array([y / s + n / 2, x / s + n / 2])
        out += ndimage.map_coordinates(inten, coords, order=1)[..., None] * w[i]
    body = ndimage.gaussian_filter(ap, 7)
    edge = np.clip(body - ndimage.gaussian_filter(ap, 30), 0, None)
    edge /= edge.max() + 1e-9
    side = np.clip(0.55 + 0.75 * (x * 0.8 + y * 0.35) / rad, 0.05, 1.4)
    shade = 0.38 + 0.62 * np.clip(r / rad, 0, 1) ** 2.2
    noise = 1 + mottle * (0.55 * fnoise((n, n), 2.1, seed + 1) + 0.18 * fnoise((n, n), 1.0, seed + 2))
    grain = 1 + 0.05 * fnoise((n, n), 0.35, seed + 3)
    lum = out * (shade * np.clip(noise, 0.15, 2.2) * grain)[..., None]
    lum += (edge ** 2 * side * rim)[..., None] * out
    for c in range(3):
        lum[..., c] = ndimage.gaussian_filter(lum[..., c], blur)
    lum = lum[n // 2 - 256:n // 2 + 256, n // 2 - 256:n // 2 + 256]
    lum /= np.percentile(lum, 99.6) * 1.05
    _, _, rr = grid(512)
    return lum * np.clip((254 - rr) / 20, 0, 1)[..., None]


def caustic(seed):
    """Point image through a strongly aberrated pupil."""
    n, rad = 1024, 120.0
    x, y, r = grid(n)
    px, py = x / rad, y / rad
    rho2 = px * px + py * py
    ap = ndimage.gaussian_filter(aperture(n, rad, 0, 60, (1, 5), 25, 0, seed), 1.0)
    phase = 26 * (rho2 * rho2) - 21 * rho2 + 17 * (3 * rho2 - 2) * px + 8 * (px * px - py * py) + \
        1.4 * fnoise((n, n), 2.4, seed)
    lams = np.linspace(445, 655, 9)
    w = spectral_weights(lams)
    out = np.zeros((n, n, 3), np.float32)
    for i, lam in enumerate(lams):
        i2 = np.abs(np.fft.fftshift(np.fft.fft2(ap * np.exp(1j * phase * 550.0 / lam)))) ** 2
        out += i2.astype(np.float32)[..., None] * w[i]
    lum = out.mean(-1)
    cy, cx = ndimage.center_of_mass(lum)
    ys, xs = np.mgrid[-256:256, -256:256].astype(np.float32)
    ext = np.sqrt((lum * ((x + n / 2 - cx) ** 2 + (y + n / 2 - cy) ** 2)).sum() / lum.sum())
    k = ext * 2.4 / 256
    res = np.stack([ndimage.map_coordinates(out[..., c], np.array([ys * k + cy, xs * k + cx]), order=1)
                    for c in range(3)], -1)
    for c in range(3):
        res[..., c] = ndimage.gaussian_filter(res[..., c], 1.4)
    res /= np.percentile(res, 99.3)
    res = res ** 0.8
    return res * np.clip((254 - np.hypot(xs, ys)) / 60, 0, 1)[..., None]


def streak(seed, filaments, spread):
    """Anamorphic streak: many uneven filaments instead of one clean line."""
    w, h = 2048, 256
    g = np.random.default_rng(seed)
    x = np.linspace(-1, 1, w)
    y = np.linspace(-1, 1, h)
    out = np.zeros((h, w, 3), np.float32)
    for i in range(filaments):
        off = g.normal(0, spread) if i else 0.0
        width = abs(g.normal(0, 0.035)) + 0.007
        centre = g.normal(0, 0.12)
        length = g.uniform(0.18, 0.75) if i else 0.8
        env = 1.0 / (1 + ((x - centre) / (length * 0.45)) ** 2) * np.clip(1 - np.abs(x), 0, 1) ** 0.9
        n1 = fnoise((1, w), 1.2, seed * 100 + i)[0]
        env *= np.clip(1 + 0.34 * n1, 0.1, 2.2)
        wob = off + 0.006 * fnoise((1, w), 2.0, seed * 100 + i + 50)[0]
        prof = np.exp(-((y[:, None] - wob[None, :]) / width) ** 2)
        tint = 1 + g.normal(0, 0.16, 3)
        amp = g.uniform(0.08, 0.75) if i else 1.0
        out += (prof * env[None, :])[..., None] * tint * amp
    veil = np.exp(-(y / 0.3) ** 2)[:, None] * (1.0 / (1 + (x / 0.25) ** 2) * np.clip(1 - np.abs(x), 0, 1))[None, :]
    out += veil[..., None] * 0.12
    out *= np.clip((1 - np.abs(y)) * 4, 0, 1)[:, None, None]
    return out / np.percentile(out, 99.7)


def halo_fibres(seed):
    """Polar strip (angle across, radius down) of a fibrous, spectral halo."""
    w, h = 2048, 256
    v = np.linspace(-1, 1, h)
    fine = fnoise((1, w), 0.55, seed)[0]
    coarse = fnoise((1, w), 1.7, seed + 1)[0]
    amp = np.clip(0.75 + 0.28 * fine + 0.45 * coarse, 0.03, 2.2)
    jitter = 0.10 * fnoise((1, w), 1.8, seed + 2)[0] + 0.035 * fnoise((1, w), 0.7, seed + 3)[0]
    width = np.clip(0.2 + 0.05 * fnoise((1, w), 1.3, seed + 4)[0], 0.08, 0.4)
    t = (v[:, None] - jitter[None, :]) / width[None, :]
    lams = np.linspace(440, 660, 15)
    wt = spectral_weights(lams)
    out = np.zeros((h, w, 3), np.float32)
    for i, lam in enumerate(lams):
        shift = (lam - 550) / 110 * 1.15
        out += (np.exp(-(t - shift) ** 2 * 1.1) * amp[None, :])[..., None] * wt[i]
    grain = 1 + 0.16 * fnoise((h, w), 0.8, seed + 5)
    out *= grain[..., None]
    out *= np.clip((1 - np.abs(v)) * 3, 0, 1)[:, None, None]
    return out / np.percentile(out, 99.5)


def lens_dirt(seed):
    w, h = 2048, 1024
    g = np.random.default_rng(seed)
    out = np.zeros((h, w), np.float32)
    # Two layers the lens settings scale apart: red holds the dust (specks),
    # green the dirt (hairs, scratches, smudges).
    # specks at several focus depths
    for count, rmin, rmax, blur, amp in ((90, 14, 46, 2.5, 0.20), (420, 4, 15, 1.4, 0.34),
                                         (2600, 0.7, 3.2, 0.6, 0.55), (26, 40, 100, 14, 0.07)):
        layer = Image.new("L", (w, h), 0)
        d = ImageDraw.Draw(layer)
        for _ in range(count):
            x, y = g.uniform(0, w), g.uniform(0, h)
            r = rmin + (rmax - rmin) * g.random() ** 2.2
            m = int(g.integers(7, 14))
            a = np.linspace(0, 2 * np.pi, m, endpoint=False)
            rr = r * (1 + g.normal(0, 0.16, m))
            d.polygon([(x + rr[i] * np.cos(a[i]), y + rr[i] * np.sin(a[i])) for i in range(m)],
                      fill=int(g.uniform(50, 255)))
        a = np.asarray(layer, np.float32) / 255
        a = ndimage.gaussian_filter(a, blur)
        if rmin >= 4:
            inner = ndimage.gaussian_filter(a, max(2.0, rmin * 0.4))
            a = a * 0.5 + np.clip(a - inner, 0, None) * 1.6
        out += a * amp
    dust = out
    out = np.zeros((h, w), np.float32)
    # hairs and hairline scratches
    layer = Image.new("L", (w * 2, h * 2), 0)
    d = ImageDraw.Draw(layer)
    for k in range(300):
        x, y = g.uniform(0, w * 2), g.uniform(0, h * 2)
        th = g.random() * 2 * np.pi
        hair = k < 45
        pts = [(x, y)]
        for _ in range(int(g.integers(6, 22))):
            th += g.normal(0, 0.32 if hair else 0.03)
            x, y = x + np.cos(th) * 11, y + np.sin(th) * 11
            pts.append((x, y))
        d.line(pts, fill=int(g.uniform(40, 220 if hair else 130)), width=int(g.integers(1, 4 if hair else 2)))
    out += np.asarray(layer.resize((w, h), Image.LANCZOS), np.float32) / 255 * 0.7
    smudge = ndimage.zoom(fnoise((h // 4, w // 4), 2.2, seed + 3), 4, order=1)
    patchy = np.clip(0.8 + 0.5 * ndimage.zoom(fnoise((h // 8, w // 8), 1.8, seed + 4), 8, order=1), 0.05, 1.8)
    dust = dust * patchy
    out *= patchy
    out += np.clip(smudge - 0.7, 0, None) * 0.03
    out += np.clip(fnoise((h, w), 0.6, seed + 5), 0, None) * 0.012
    return np.stack([np.clip(dust, 0, 1), np.clip(out, 0, 1), np.zeros_like(out)], -1)


def main():
    rays = starburst(aperture(2048, 330, 0, 130, (1, 7), 70, 0, 11), smear=11, falloff=1.1, isolate=0.78, curve=0.62)
    star = starburst(aperture(2048, 300, 6, 40, (1, 4), 6, 0.025, 12), smear=3, falloff=1.2, curve=0.46, isolate=0.5)
    shimmer = starburst(aperture(2048, 360, 0, 1500, (0.8, 3.5), 160, 0, 13), smear=16, falloff=1.4, curve=0.7, isolate=0.72)
    spikes = starburst(aperture(2048, 320, 17, 60, (1, 4), 12, 0.04, 14), smear=5, falloff=1.2, curve=0.5, isolate=0.75)
    for name, t in (("burst_rays", rays), ("burst_star", star), ("burst_shimmer", shimmer), ("burst_spikes", spikes)):
        save(name, t)
        print(name)
    a = ghost(21, 7, 0.035, 700.0, 0.75, 0.26, 90, 3.6)
    b = ghost(22, 0, 0.0, 1100.0, 0.5, 0.34, 130, 4.5)
    c = ghost(23, 0, 0.0, 500.0, 2.2, 0.18, 70, 2.4)
    d = ghost(24, 9, 0.06, 2600.0, 0.25, 0.5, 180, 10.0)
    save("ghosts", np.concatenate([np.concatenate([a, b], 1), np.concatenate([c, d], 1)], 0))
    print("ghosts")
    save("caustic", caustic(31)); print("caustic")
    save("streak", streak(41, 34, 0.17)); print("streak")
    save("halo", halo_fibres(51)); print("halo")
    save("dirt", lens_dirt(61)); print("dirt")


main()
