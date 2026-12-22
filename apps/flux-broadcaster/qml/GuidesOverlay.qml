import QtQuick

/* Guides drawn over a picture (safe margins and grids): the ids in `guides`,
 * each as `styles` says (GuideCatalog.styles). Nothing in it takes the pointer. */
Canvas {
    id: overlay
    property var guides: []
    property var styles: ({})
    enabled: false
    onGuidesChanged: requestPaint()
    onStylesChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const w = width, h = height
        if (w < 2 || h < 2)
            return
        const base = { color: "#ffffff", opacity: 0.85, width: 1, dotted: false }
        for (const id of guides) {
            const lines = linesOf(id, w, h)
            if (lines.length === 0)
                continue
            const look = Object.assign({}, base, styles[id] || {})
            const color = Qt.color(look.color)
            const line = Math.max(0.5, Number(look.width))
            const alpha = Math.max(0, Math.min(1, Number(look.opacity)))
            /* A dark line under the coloured one: seen on any picture. */
            stroke(ctx, lines, line + 2, Qt.rgba(0, 0, 0, 0.45 * alpha), look.dotted, line)
            stroke(ctx, lines, line, Qt.rgba(color.r, color.g, color.b, alpha), look.dotted, line)
        }
    }

    function stroke(ctx, lines, lineWidth, color, dotted, unit) {
        ctx.lineWidth = lineWidth
        ctx.strokeStyle = color
        ctx.beginPath()
        for (const l of lines) {
            if (!dotted) {
                ctx.moveTo(l[0], l[1])
                ctx.lineTo(l[2], l[3])
                continue
            }
            /* Dashes by hand: the canvas has no line dash. */
            const dx = l[2] - l[0], dy = l[3] - l[1]
            const length = Math.hypot(dx, dy)
            const dash = 3 * unit + 2, gap = 3 * unit + 3
            for (let at = 0; at < length; at += dash + gap) {
                const to = Math.min(at + dash, length)
                ctx.moveTo(l[0] + dx * at / length, l[1] + dy * at / length)
                ctx.lineTo(l[0] + dx * to / length, l[1] + dy * to / length)
            }
        }
        ctx.stroke()
    }

    /* The segments of a guide, [x1, y1, x2, y2]. */
    function linesOf(id, w, h) {
        const lines = []
        const box = (x, y, bw, bh) => {
            lines.push([x, y, x + bw, y], [x + bw, y, x + bw, y + bh], [x + bw, y + bh, x, y + bh], [x, y + bh, x, y])
        }
        /* The part of the picture a given shape keeps, centred. */
        const crop = ratio => {
            const bw = Math.min(w, h * ratio), bh = bw / ratio
            box((w - bw) / 2, (h - bh) / 2, bw, bh)
        }
        const grid = n => {
            for (let i = 1; i < n; ++i)
                lines.push([w * i / n, 0, w * i / n, h], [0, h * i / n, w, h * i / n])
        }
        switch (id) {
        case "action": box(w * 0.035, h * 0.035, w * 0.93, h * 0.93); break
        case "title": box(w * 0.05, h * 0.05, w * 0.90, h * 0.90); break
        case "vertical": crop(9 / 16); break
        case "portrait45": crop(4 / 5); break
        case "square": crop(1); break
        case "classic": crop(4 / 3); break
        case "thirds": grid(3); break
        case "grid4": grid(4); break
        case "grid6": grid(6); break
        case "grid10": grid(10); break
        case "golden": {
            const a = 0.381966, b = 0.618034
            lines.push([w * a, 0, w * a, h], [w * b, 0, w * b, h], [0, h * a, w, h * a], [0, h * b, w, h * b])
            break
        }
        case "center": {
            lines.push([w / 2, 0, w / 2, h], [0, h / 2, w, h / 2])
            break
        }
        case "diagonals": lines.push([0, 0, w, h], [w, 0, 0, h]); break
        }
        return lines
    }
}
