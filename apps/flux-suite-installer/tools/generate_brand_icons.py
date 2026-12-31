"""Generate the Flux brand SVGs (app icons + file-type icons) and multi-size ICOs.

Usage: python generate_brand_icons.py [path-to-msedge-or-chrome]
SVGs are written to every location that ships them; ICOs are rendered through
headless Edge/Chrome (transparent background) and packed as PNG-in-ICO.
"""
from pathlib import Path
import struct, subprocess, sys, tempfile

ROOT = Path(__file__).resolve().parents[3]
APPS = {  # name: (light, dark)
    "suite": ("#ff6b5f", "#e8372b"),
    "encoder": ("#4fc08a", "#2f8f63"),
    "motion": ("#9a6bff", "#6a2ee8"),
    "broadcaster": ("#5aa2ff", "#2269dd"),
    "vision": ("#ffb454", "#d9780f"),
}
SIZES = (16, 24, 32, 48, 64, 128, 256)


def grad(i, c):
    return (f'<linearGradient id="{i}" x1="0" y1="0" x2="1" y2="1">'
            f'<stop offset="0" stop-color="{c[0]}"/><stop offset="1" stop-color="{c[1]}"/></linearGradient>')


def app_svg(accent, third=None):
    third = third or accent
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
<defs>
<linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#2a2a35"/><stop offset="1" stop-color="#0f0f14"/></linearGradient>
{grad("ac", accent)}
{grad("ac3", third)}
<linearGradient id="hl" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".16"/><stop offset=".5" stop-color="#fff" stop-opacity="0"/></linearGradient>
</defs>
<rect x="8" y="8" width="240" height="240" rx="56" fill="url(#bg)"/>
<rect x="9" y="9" width="238" height="238" rx="55" fill="url(#hl)" stroke="#fff" stroke-opacity=".12" stroke-width="2"/>
<rect x="64" y="66" width="130" height="30" rx="15" fill="url(#ac)"/>
<rect x="64" y="113" width="100" height="30" rx="15" fill="url(#ac)"/>
<rect x="64" y="160" width="46" height="30" rx="15" fill="url(#ac3)"/>
</svg>
'''


def mime_svg(accent, filled):
    paper = "url(#ac)" if filled else "url(#pp)"
    bar = "#fff" if filled else "url(#ac)"
    stroke = '#fff" stroke-opacity=".25' if filled else "#d4d6dd"
    fold = ('#000" fill-opacity=".22', "") if filled else ("#c9ccd6", "")
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
<defs>
{grad("ac", accent)}
<linearGradient id="pp" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#eceef3"/></linearGradient>
</defs>
<path d="M60 14h96l56 56v158a14 14 0 0 1-14 14H60a14 14 0 0 1-14-14V28a14 14 0 0 1 14-14z" fill="{paper}" stroke="{stroke}" stroke-width="3"/>
<path d="M156 14l56 56h-42a14 14 0 0 1-14-14z" fill="{fold[0]}"/>
<rect x="76" y="108" width="104" height="20" rx="10" fill="{bar}"/>
<rect x="76" y="140" width="80" height="20" rx="10" fill="{bar}"/>
<rect x="76" y="172" width="36" height="20" rx="10" fill="{bar}"/>
</svg>
'''


def write(rel, text):
    p = ROOT / rel
    p.write_text(text, encoding="utf-8", newline="\n")
    return p


def render_ico(svg: Path, ico: Path, browser: str):
    pngs = []
    with tempfile.TemporaryDirectory() as tmp:
        for s in SIZES:
            html = Path(tmp) / f"{s}.html"
            html.write_text(f'<body style="margin:0;background:transparent"><img src="{svg.as_uri()}" width={s} height={s} style="display:block">')
            png = Path(tmp) / f"{s}.png"
            subprocess.run([browser, "--headless", "--disable-gpu", "--allow-file-access-from-files",
                            "--hide-scrollbars", "--default-background-color=00000000",
                            f"--screenshot={png}", f"--window-size={s},{s}", html.as_uri()],
                           check=True, capture_output=True)
            pngs.append(png.read_bytes())
    head = struct.pack("<HHH", 0, 1, len(SIZES))
    offset = 6 + 16 * len(SIZES)
    entries, body = b"", b""
    for s, data in zip(SIZES, pngs):
        entries += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
        body += data
    ico.write_bytes(head + entries + body)


def main():
    browser = sys.argv[1] if len(sys.argv) > 1 else r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
    inst = "apps/flux-suite-installer/resources/icons/"
    suite, enc, mot = (app_svg(APPS[k]) for k in ("suite", "encoder", "motion"))
    write(inst + "flux-suite.svg", suite)
    write(inst + "flux-encoder.svg", enc)
    write(inst + "flux-motion.svg", mot)
    write(inst + "flux-motion-obs.svg", app_svg(APPS["motion"], APPS["suite"]))
    write("packages/flux-common/resources/icons/flux-motion.svg", mot)
    write("apps/flux-motion/data/icons/flux-motion-icon.svg", mot)
    write("apps/flux-encoder/resources/flux-encoder-icon.svg", enc)
    write(inst + "mime-flux-encoder-queue.svg", mime_svg(APPS["encoder"], False))
    write(inst + "mime-flux-motion-title-graphics.svg", mime_svg(APPS["motion"], False))
    write(inst + "mime-flux-motion-project.svg", mime_svg(APPS["motion"], True))
    render_ico(ROOT / (inst + "flux-suite.svg"), ROOT / (inst + "flux-suite.ico"), browser)
    render_ico(ROOT / (inst + "flux-encoder.svg"), ROOT / "apps/flux-encoder/resources/flux-encoder.ico", browser)
    render_ico(ROOT / (inst + "flux-motion.svg"), ROOT / "apps/flux-motion/data/icons/flux-motion-icon.ico", browser)
    broadcaster(browser)
    vision(browser)


def broadcaster(browser):
    """Flux Broadcaster only (python -c "import generate_brand_icons as g; g.broadcaster(<browser>)")."""
    svg = write("apps/flux-broadcaster/resources/flux-broadcaster-icon.svg", app_svg(APPS["broadcaster"]))
    render_ico(svg, ROOT / "apps/flux-broadcaster/resources/flux-broadcaster.ico", browser)


def vision(browser):
    """Flux Vision only."""
    svg = write("apps/flux-vision/resources/flux-vision-icon.svg", app_svg(APPS["vision"]))
    render_ico(svg, ROOT / "apps/flux-vision/resources/flux-vision.ico", browser)
    inst = "apps/flux-suite-installer/resources/icons/"
    write(inst + "flux-vision.svg", app_svg(APPS["vision"]))
    write(inst + "mime-flux-vision-project.svg", mime_svg(APPS["vision"], True))


if __name__ == "__main__":
    main()
