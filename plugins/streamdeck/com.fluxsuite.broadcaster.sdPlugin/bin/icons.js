"use strict";

/* The plugin's own glyphs, on a 24 x 24 grid: drawn here for the key images
 * made while running, and written to imgs/ by tools/make-icons.js. */

const stroke = (d) => `<path d="${d}" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>`;
const fill = (d) => `<path d="${d}" fill="currentColor"/>`;
const circle = (cx, cy, r) => `<circle cx="${cx}" cy="${cy}" r="${r}" fill="none" stroke="currentColor" stroke-width="2"/>`;
const dot = (cx, cy, r) => `<circle cx="${cx}" cy="${cy}" r="${r}" fill="currentColor"/>`;

const GLYPHS = {
    stream: dot(12, 12, 2.4) + stroke("M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2"),
    record: circle(12, 12, 9) + dot(12, 12, 4.5),
    replay: stroke("M4 12a8 8 0 1 0 2.5-5.8M4 4v4h4") + fill("M10 8.5v7l6-3.5z"),
    "replay-save": stroke("M12 3v11M7.5 10l4.5 4.5 4.5-4.5M4 17v3h16v-3"),
    output: stroke("M4 5h10M4 5v14h10M10 12h11M17 8l4 4-4 4"),
    scene: stroke("M3 5h18v14H3zM3 10h18M8 5l-2 5M14 5l-2 5M20 5l-2 5"),
    source: stroke("M2 12s3.6-6.5 10-6.5S22 12 22 12s-3.6 6.5-10 6.5S2 12 2 12z") + dot(12, 12, 3),
    "source-off": stroke("M2 12s3.6-6.5 10-6.5S22 12 22 12s-3.6 6.5-10 6.5S2 12 2 12zM4 4l16 16"),
    filter: stroke("M3 5h18l-7 8v6l-4-2v-4z"),
    "filter-off": stroke("M3 5h18l-7 8v6l-4-2v-4zM4 3l16 18"),
    speaker: fill("M4 9h4l5-4.5v15L8 15H4z") + stroke("M16.5 8.5a5 5 0 0 1 0 7M19 6a8.5 8.5 0 0 1 0 12"),
    muted: fill("M4 9h4l5-4.5v15L8 15H4z") + stroke("M16 9.5l5 5M21 9.5l-5 5"),
    volume: stroke("M6 3v8M6 17v4M12 3v2M12 11v10M18 3v10M18 19v2") + circle(6, 14, 2.5) + circle(12, 8, 2.5) + circle(18, 16, 2.5),
    media: fill("M5 5v14l9-7z") + stroke("M17 5v14M21 5v14"),
    playlist: stroke("M3 6h12M3 11h12M3 16h7") + fill("M15 13v8l6-4z"),
    slideshow: stroke("M6 4h15v12H6zM3 8v12h14M9 13l3-3 3 3 2-2 4 4") + dot(10.5, 8, 1.3),
    studio: stroke("M3 6h8v12H3zM13 6h8v12h-8z"),
    transition: stroke("M4 6h6v12H4zM14 6h6v12h-6M9 12h9M15 9l3 3-3 3"),
    "scene-transition": stroke("M3 18L21 6M3 6h6M3 12h3M15 18h6M18 12h3"),
    collection: stroke("M7 7h13v10H7zM4 4h13M4 4v10"),
    profile: circle(12, 8, 4) + stroke("M4 21a8 8 0 0 1 16 0"),
    camera: stroke("M3 7h11v10H3zM14 11l7-4v10l-7-4z"),
    "camera-adjust": stroke("M4 8V4h4M16 4h4v4M20 16v4h-4M8 20H4v-4M12 7v10M7 12h10"),
    graphic: stroke("M3 4h18v16H3zM6 14h12M6 17h8"),
};

const svg = (name, color, background) =>
    `<svg xmlns="http://www.w3.org/2000/svg" width="144" height="144" viewBox="0 0 144 144">`
    + (background ? `<rect width="144" height="144" fill="${background}"/>` : "")
    + `<g transform="translate(36 24) scale(3)" color="${color}">${GLYPHS[name]}</g></svg>`;

/* A key image made while running: the glyph high on the key, so that the
 * title has the bottom. */
function keyImage(name, { color = "#d8d8dd", background = "#1e1e21", border = "" } = {}) {
    const frame = border ? `<rect x="4" y="4" width="136" height="136" rx="16" fill="none" stroke="${border}" stroke-width="8"/>` : "";
    const image = svg(name, color, background).replace("</svg>", `${frame}</svg>`);
    return `data:image/svg+xml;base64,${Buffer.from(image).toString("base64")}`;
}

module.exports = { GLYPHS, svg, keyImage };
