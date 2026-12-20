import QtQuick
import Flux.Broadcaster

/* The sources on the monitor of the edited scene, as in OBS's preview: click
 * to select (Ctrl: one more), drag to move, drag a handle to size it (Alt:
 * crop), arrows to nudge (Shift: by 10). With snapping on, what is dragged
 * catches on the edges and the middles of the canvas (Ctrl: not this time);
 * with the shape locked a source keeps its aspect (Shift: the other way). */
Item {
    id: editor
    /* The Sources dock: Del, Ctrl+C and the like work here too. */
    property var sources

    readonly property var canvas: EngineController.canvases[EngineController.viewCanvasIndex] || ({ width: 1920, height: 1080 })
    readonly property real zoom: width / Math.max(1, canvas.width)
    readonly property bool snapping: AppSettings.values.previewSnap !== false
    readonly property bool lockAspect: AppSettings.values.previewAspectLock !== false
    /* Something to act on: a chosen source with a picture, not locked. */
    readonly property bool hasSelection: rects.some(r => r.selected && !r.locked)
    /* The canvas lines caught on, in canvas pixels; -1: none. */
    property real guideX: -1
    property real guideY: -1
    readonly property var rects: {
        /* Read so that the list follows them. */
        EngineController.layers; EngineController.selection; EngineController.layer
        return visible && EngineController.layout !== "follows" ? EngineController.layerRects() : []
    }

    /* A point of the editor in a layer's own frame: from its middle, in canvas pixels. */
    function local(r, x, y) {
        const a = -r.rotation * Math.PI / 180
        const dx = x / zoom - (r.x + r.width / 2), dy = y / zoom - (r.y + r.height / 2)
        return Qt.point(dx * Math.cos(a) - dy * Math.sin(a), dx * Math.sin(a) + dy * Math.cos(a))
    }
    function handleAt(x, y) {
        const reach = 8 / zoom
        for (const r of rects) {
            if (!r.selected || r.locked || r.index !== EngineController.selectedLayer)
                continue
            const p = local(r, x, y)
            for (const h of [[-1, -1], [0, -1], [1, -1], [-1, 0], [1, 0], [-1, 1], [0, 1], [1, 1]])
                if (Math.abs(p.x - h[0] * r.width / 2) <= reach && Math.abs(p.y - h[1] * r.height / 2) <= reach)
                    return { rect: r, hx: h[0], hy: h[1] }
        }
        return null
    }
    function layerAt(x, y) {
        for (const r of rects) { /* top first */
            const p = local(r, x, y)
            if (!r.locked && Math.abs(p.x) <= r.width / 2 && Math.abs(p.y) <= r.height / 2)
                return r
        }
        return null
    }
    /* The box around the chosen ones, turns counted. */
    function boundsOfSelection() {
        const chosen = EngineController.layerRects().filter(r => r.selected && !r.locked)
        if (chosen.length === 0)
            return null
        const boxes = chosen.map(r => {
            const a = r.rotation * Math.PI / 180
            const w = Math.abs(r.width * Math.cos(a)) + Math.abs(r.height * Math.sin(a))
            const h = Math.abs(r.width * Math.sin(a)) + Math.abs(r.height * Math.cos(a))
            return { x: r.x + (r.width - w) / 2, y: r.y + (r.height - h) / 2, width: w, height: h }
        })
        const left = Math.min(...boxes.map(r => r.x)), top = Math.min(...boxes.map(r => r.y))
        return { x: left, y: top, width: Math.max(...boxes.map(r => r.x + r.width)) - left,
                 height: Math.max(...boxes.map(r => r.y + r.height)) - top }
    }
    /* The nearest of the canvas's edges and middle to one of `points`, within
     * reach: { by: how far to move, line }, or null. */
    function snapTo(points, extent) {
        let best = null
        for (const at of points)
            for (const line of [0, extent / 2, extent])
                if (Math.abs(line - at) <= 10 / zoom && (!best || Math.abs(line - at) < Math.abs(best.by)))
                    best = { by: line - at, line: line }
        return best
    }

    Keys.onPressed: (event) => {
        const step = (event.modifiers & Qt.ShiftModifier) ? 10 : 1
        const moves = { [Qt.Key_Left]: [-step, 0], [Qt.Key_Right]: [step, 0], [Qt.Key_Up]: [0, -step], [Qt.Key_Down]: [0, step] }
        const move = moves[event.key]
        if (move && EngineController.selectedLayer >= 0) {
            EngineController.moveSelectedBy(move[0], move[1])
            EngineController.finishEdit()
            event.accepted = true
        } else if (editor.sources) {
            event.accepted = editor.sources.handleKey(event)
        }
    }

    Repeater {
        model: editor.rects.filter(r => r.selected)
        delegate: Item {
            id: outline
            required property var modelData
            x: modelData.x * editor.zoom
            y: modelData.y * editor.zoom
            width: modelData.width * editor.zoom
            height: modelData.height * editor.zoom
            rotation: modelData.rotation
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.width: 1
                border.color: outline.modelData.locked ? Theme.muted : Theme.live
            }
            Repeater {
                model: outline.modelData.locked || outline.modelData.index !== EngineController.selectedLayer
                       ? [] : [[0, 0], [0.5, 0], [1, 0], [0, 0.5], [1, 0.5], [0, 1], [0.5, 1], [1, 1]]
                delegate: Rectangle {
                    required property var modelData
                    width: 8; height: 8
                    x: modelData[0] * outline.width - 4
                    y: modelData[1] * outline.height - 4
                    color: Theme.live
                    border.color: Theme.bright
                }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        property var grab: null
        cursorShape: {
            if (grab)
                return grab.hx === undefined ? Qt.SizeAllCursor : cursorShape
            const h = containsMouse ? editor.handleAt(mouseX, mouseY) : null
            if (!h)
                return Qt.ArrowCursor
            return h.hx === 0 ? Qt.SizeVerCursor : h.hy === 0 ? Qt.SizeHorCursor
                 : h.hx === h.hy ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
        }
        onPressed: (event) => {
            editor.forceActiveFocus()
            const handle = editor.handleAt(event.x, event.y)
            if (handle) {
                grab = { x: event.x, y: event.y, hx: handle.hx, hy: handle.hy, rect: handle.rect,
                         done: { left: 0, top: 0, right: 0, bottom: 0 }, moved: false }
                return
            }
            const hit = editor.layerAt(event.x, event.y)
            if (!hit) {
                EngineController.selectedLayer = -1
                return
            }
            if (event.modifiers & Qt.ControlModifier)
                EngineController.toggleSelected(hit.index)
            else if (!hit.selected)
                EngineController.selectedLayer = hit.index
            const box = editor.boundsOfSelection()
            grab = box ? { x: event.x, y: event.y, box: box, dx: 0, dy: 0, moved: false } : null
        }
        onPositionChanged: (event) => {
            if (!grab)
                return
            if (!grab.moved && Math.abs(event.x - grab.x) < 3 && Math.abs(event.y - grab.y) < 3)
                return
            grab.moved = true
            const totalX = (event.x - grab.x) / editor.zoom, totalY = (event.y - grab.y) / editor.zoom
            if (grab.hx === undefined) {
                let dx = totalX, dy = totalY
                let across = null, down = null
                if (editor.snapping && !(event.modifiers & Qt.ControlModifier)) {
                    const left = grab.box.x + dx, top = grab.box.y + dy
                    across = editor.snapTo([left, left + grab.box.width / 2, left + grab.box.width], editor.canvas.width)
                    down = editor.snapTo([top, top + grab.box.height / 2, top + grab.box.height], editor.canvas.height)
                    dx += across ? across.by : 0
                    dy += down ? down.by : 0
                }
                editor.guideX = across ? across.line : -1
                editor.guideY = down ? down.line : -1
                EngineController.moveSelectedBy(dx - grab.dx, dy - grab.dy)
                grab.dx = dx
                grab.dy = dy
                return
            }
            /* A handle: in the layer's own frame. */
            const r = grab.rect
            const a = r.rotation * Math.PI / 180
            const lx = totalX * Math.cos(a) + totalY * Math.sin(a)
            const ly = -totalX * Math.sin(a) + totalY * Math.cos(a)
            if (event.modifiers & Qt.AltModifier) {
                const want = { left: grab.hx < 0 ? lx : 0, right: grab.hx > 0 ? -lx : 0,
                               top: grab.hy < 0 ? ly : 0, bottom: grab.hy > 0 ? -ly : 0 }
                EngineController.cropLayerBy(r.index, want.left - grab.done.left, want.top - grab.done.top,
                                             want.right - grab.done.right, want.bottom - grab.done.bottom)
                grab.done = want
                return
            }
            let w = Math.max(4, r.width + grab.hx * lx), h = Math.max(4, r.height + grab.hy * ly)
            const keep = editor.lockAspect !== !!(event.modifiers & Qt.ShiftModifier)
            let scale = 1
            if (keep) {
                scale = grab.hx !== 0 && grab.hy !== 0 ? Math.max(w / r.width, h / r.height)
                      : grab.hx !== 0 ? w / r.width : h / r.height
                w = r.width * scale
                h = r.height * scale
            }
            /* The dragged edges catch on the canvas, for an unturned source. */
            let across = null, down = null
            if (editor.snapping && r.rotation === 0 && !(event.modifiers & Qt.ControlModifier)) {
                if (grab.hx !== 0)
                    across = editor.snapTo([grab.hx > 0 ? r.x + w : r.x + r.width - w], editor.canvas.width)
                if (grab.hy !== 0)
                    down = editor.snapTo([grab.hy > 0 ? r.y + h : r.y + r.height - h], editor.canvas.height)
                if (keep && across && down) { /* one shape: the nearer of the two */
                    if (Math.abs(across.by) <= Math.abs(down.by)) down = null
                    else across = null
                }
                if (across) w = Math.max(4, w + grab.hx * across.by)
                if (down) h = Math.max(4, h + grab.hy * down.by)
                if (keep && across) h = r.height * w / r.width
                if (keep && down) w = r.width * h / r.height
            }
            editor.guideX = across ? across.line : -1
            editor.guideY = down ? down.line : -1
            /* The opposite side stays where it is. */
            const ox = grab.hx * (w - r.width) / 2, oy = grab.hy * (h - r.height) / 2
            const cx = r.x + r.width / 2 + ox * Math.cos(a) - oy * Math.sin(a)
            const cy = r.y + r.height / 2 + ox * Math.sin(a) + oy * Math.cos(a)
            EngineController.setLayerRect(r.index, cx - w / 2, cy - h / 2, w, h)
        }
        onReleased: {
            if (grab && grab.moved)
                EngineController.finishEdit()
            grab = null
            editor.guideX = -1
            editor.guideY = -1
        }
    }

    Rectangle {
        visible: editor.guideX >= 0
        x: Math.min(editor.width - 1, editor.guideX * editor.zoom)
        width: 1
        height: editor.height
        color: Theme.accent
    }
    Rectangle {
        visible: editor.guideY >= 0
        y: Math.min(editor.height - 1, editor.guideY * editor.zoom)
        width: editor.width
        height: 1
        color: Theme.accent
    }
}
