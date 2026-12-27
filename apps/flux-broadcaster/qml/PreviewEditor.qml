import QtQuick
import Flux.Broadcaster

/* The sources on the monitor of the edited scene, handled as in OBS's
 * preview: click to select (again: the one under it; Ctrl: one more or less),
 * drag from an empty place to select what the box touches (Shift: also,
 * Ctrl: the others, Alt: not those), drag to move, drag a handle to size
 * (Shift: free or in shape, the other way; Alt: crop), the round handle to
 * turn (Shift: by 15 degrees, Ctrl: freely), arrows to nudge (Shift: by 10).
 * With snapping on, what is dragged catches on the canvas and on the other
 * sources (Ctrl: not this time). A source with a bounding box moves and sizes
 * its box. It covers the room around the picture too, for the handles of a
 * source that goes past the canvas. */
Item {
    id: editor
    /* The Sources dock: Del, Ctrl+C and the like work here too, and its menu. */
    property var sources
    /* Where the canvas shows, in the editor. */
    property rect picture: Qt.rect(0, 0, width, height)
    signal menuRequested()

    readonly property var canvas: EngineController.canvases[EngineController.viewCanvasIndex] || ({ width: 1920, height: 1080 })
    readonly property real zoom: picture.width / Math.max(1, canvas.width)
    readonly property var settings: AppSettings.values
    readonly property bool snapping: settings.previewSnap !== false
    readonly property bool lockAspect: settings.previewAspectLock !== false
    readonly property bool locked: settings.previewLocked === true
    /* Something to act on: a chosen source with a picture, not locked. */
    readonly property bool hasSelection: rects.some(r => r.selected && !r.locked)
    /* The canvas lines caught on, in canvas pixels; -1: none. */
    property real guideX: -1
    property real guideY: -1
    /* The layers the mouse is over, or its box touches. */
    property var hovered: []
    readonly property var rects: {
        /* Read so that the list follows them. */
        EngineController.layers; EngineController.selection; EngineController.layer
        return visible && EngineController.layout !== "follows" ? EngineController.layerRects() : []
    }
    readonly property int turnReach: 24 /* the round handle, over the top edge */

    function toCanvas(x, y) { return Qt.point((x - picture.x) / zoom, (y - picture.y) / zoom) }
    /* A canvas point in a layer's own frame: from its middle. */
    function local(r, p) {
        const a = -r.rotation * Math.PI / 180
        const dx = p.x - (r.x + r.width / 2), dy = p.y - (r.y + r.height / 2)
        return Qt.point(dx * Math.cos(a) - dy * Math.sin(a), dx * Math.sin(a) + dy * Math.cos(a))
    }
    function handleAt(x, y) {
        const reach = 7 / zoom, at = toCanvas(x, y)
        for (const r of rects) {
            if (!r.selected || r.locked)
                continue
            const p = local(r, at)
            if (Math.abs(p.x) <= reach && Math.abs(p.y + r.height / 2 + turnReach / zoom) <= reach)
                return { rect: r, turn: true }
            for (const h of [[-1, -1], [1, -1], [-1, 1], [1, 1], [0, -1], [-1, 0], [1, 0], [0, 1]])
                if (Math.abs(p.x - h[0] * r.width / 2) <= reach && Math.abs(p.y - h[1] * r.height / 2) <= reach)
                    return { rect: r, turn: false, hx: h[0], hy: h[1] }
        }
        return null
    }
    /* Those under a point, top first; a locked one is passed through. */
    function layersAt(x, y) {
        const at = toCanvas(x, y)
        return rects.filter(r => {
            const p = local(r, at)
            return !r.locked && Math.abs(p.x) <= r.width / 2 && Math.abs(p.y) <= r.height / 2
        })
    }
    /* The upright box around a layer, its turn counted. */
    function around(r) {
        const a = r.rotation * Math.PI / 180
        const w = Math.abs(r.width * Math.cos(a)) + Math.abs(r.height * Math.sin(a))
        const h = Math.abs(r.width * Math.sin(a)) + Math.abs(r.height * Math.cos(a))
        const x = r.x + (r.width - w) / 2, y = r.y + (r.height - h) / 2
        return { left: x, top: y, right: x + w, bottom: y + h }
    }
    function selectionBox() {
        const boxes = EngineController.layerRects().filter(r => r.selected && !r.locked).map(around)
        return boxes.length === 0 ? null : { left: Math.min(...boxes.map(b => b.left)), top: Math.min(...boxes.map(b => b.top)),
                                             right: Math.max(...boxes.map(b => b.right)), bottom: Math.max(...boxes.map(b => b.bottom)) }
    }
    /* What a box on the canvas touches. */
    function layersIn(left, top, right, bottom) {
        return rects.filter(r => {
            if (r.locked)
                return false
            const b = around(r)
            if (b.right <= left || b.left >= right || b.bottom <= top || b.top >= bottom)
                return false
            /* Turned: also in its own frame. */
            const c = [local(r, Qt.point(left, top)), local(r, Qt.point(right, top)),
                       local(r, Qt.point(left, bottom)), local(r, Qt.point(right, bottom))]
            return Math.min(...c.map(p => p.x)) < r.width / 2 && Math.max(...c.map(p => p.x)) > -r.width / 2
                   && Math.min(...c.map(p => p.y)) < r.height / 2 && Math.max(...c.map(p => p.y)) > -r.height / 2
        })
    }

    readonly property real snapReach: (settings.previewSnapDistance || 10) / zoom
    /* The nearest of `pairs` [where, line] within reach: { by, line }, or null. */
    function nearest(pairs) {
        let best = null
        for (const [at, line] of pairs)
            if (Math.abs(line - at) <= snapReach && (!best || Math.abs(line - at) < Math.abs(best.by)))
                best = { by: line - at, line: line }
        return best
    }
    /* A box being moved: its edges on the canvas's edges, its middle on the
     * canvas's middle, and its edges on those of the sources beside it. */
    function snapMove(box, others) {
        const w = canvas.width, h = canvas.height, across = [], down = []
        if (settings.previewSnapEdges !== false) {
            across.push([box.left, 0], [box.right, w])
            down.push([box.top, 0], [box.bottom, h])
        }
        if (settings.previewSnapCenter !== false) {
            across.push([(box.left + box.right) / 2, w / 2])
            down.push([(box.top + box.bottom) / 2, h / 2])
        }
        if (settings.previewSnapSources !== false)
            for (const o of others) {
                if (box.top < o.bottom && box.bottom > o.top)
                    across.push([box.left, o.right], [box.right, o.left])
                if (box.left < o.right && box.right > o.left)
                    down.push([box.top, o.bottom], [box.bottom, o.top])
            }
        return { across: nearest(across), down: nearest(down) }
    }

    Keys.onPressed: (event) => {
        const step = (event.modifiers & Qt.ShiftModifier) ? 10 : 1
        const moves = { [Qt.Key_Left]: [-step, 0], [Qt.Key_Right]: [step, 0], [Qt.Key_Up]: [0, -step], [Qt.Key_Down]: [0, step] }
        const move = moves[event.key]
        if (move && !editor.locked && EngineController.selectedLayer >= 0) {
            EngineController.moveSelectedBy(move[0], move[1])
            EngineController.finishEdit()
            event.accepted = true
        } else if (editor.sources) {
            event.accepted = editor.sources.handleKey(event)
        }
    }

    /* A source's frame; what the crop cuts is told by the edge's colour. */
    component Frame: Item {
        id: frame
        property var rect
        property color color: Theme.live
        x: editor.picture.x + rect.x * editor.zoom
        y: editor.picture.y + rect.y * editor.zoom
        width: rect.width * editor.zoom
        height: rect.height * editor.zoom
        rotation: rect.rotation
        function edge(flipped, one, other) { return !rect.bounds && (flipped ? other : one) > 0 ? "#22c55e" : color }
        Rectangle { width: parent.width; height: 2; y: -1; color: frame.edge(frame.rect.flipV, frame.rect.cropTop, frame.rect.cropBottom); antialiasing: true }
        Rectangle { width: parent.width; height: 2; y: parent.height - 1; color: frame.edge(frame.rect.flipV, frame.rect.cropBottom, frame.rect.cropTop); antialiasing: true }
        Rectangle { height: parent.height; width: 2; x: -1; color: frame.edge(frame.rect.flipH, frame.rect.cropLeft, frame.rect.cropRight); antialiasing: true }
        Rectangle { height: parent.height; width: 2; x: parent.width - 1; color: frame.edge(frame.rect.flipH, frame.rect.cropRight, frame.rect.cropLeft); antialiasing: true }
    }

    Repeater {
        model: editor.locked ? [] : editor.rects.filter(r => !r.selected && editor.hovered.indexOf(r.index) >= 0)
        delegate: Frame {
            required property var modelData
            rect: modelData
            color: Theme.accent
        }
    }
    Repeater {
        model: editor.locked ? [] : editor.rects.filter(r => r.selected)
        delegate: Frame {
            id: outline
            required property var modelData
            rect: modelData
            color: modelData.locked ? Theme.muted : Theme.live
            Rectangle {
                visible: !outline.modelData.locked
                x: outline.width / 2 - 0.5
                y: -editor.turnReach
                width: 1
                height: editor.turnReach
                color: Theme.live
            }
            Rectangle {
                visible: !outline.modelData.locked
                x: outline.width / 2 - 5
                y: -editor.turnReach - 5
                width: 10; height: 10; radius: 5
                color: Theme.live
                border.color: Theme.bright
            }
            Repeater {
                model: outline.modelData.locked ? [] : [[0, 0], [0.5, 0], [1, 0], [0, 0.5], [1, 0.5], [0, 1], [0.5, 1], [1, 1]]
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

    /* How far the one chosen source is from each edge of the canvas. */
    component Spacing: Item {
        id: spacing
        property bool across: true
        property real from: 0 /* canvas pixels, along it */
        property real to: 0
        property real at: 0   /* and where it is, across it */
        visible: to - from >= 1
        x: editor.picture.x + (across ? from : at) * editor.zoom
        y: editor.picture.y + (across ? at : from) * editor.zoom
        width: across ? (to - from) * editor.zoom : 1
        height: across ? 1 : (to - from) * editor.zoom
        Rectangle { anchors.fill: parent; color: Theme.live; opacity: 0.8 }
        Rectangle {
            readonly property real room: spacing.across ? spacing.width : spacing.height
            visible: room > (spacing.across ? width : height) + 6
            anchors.centerIn: parent
            width: distance.implicitWidth + 8
            height: distance.implicitHeight + 2
            radius: Theme.r(3)
            color: "#b0000000"
            Text {
                id: distance
                anchors.centerIn: parent
                text: qsTr("%1 px").arg(Math.round(spacing.to - spacing.from))
                color: "#ffffff"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
        }
    }
    Repeater {
        model: {
            if (editor.locked || editor.settings.previewSpacing === false)
                return []
            const chosen = editor.rects.filter(r => r.selected)
            if (chosen.length !== 1 || chosen[0].locked)
                return []
            const b = editor.around(chosen[0]), w = editor.canvas.width, h = editor.canvas.height
            const cx = Math.max(0, Math.min(w, (b.left + b.right) / 2)), cy = Math.max(0, Math.min(h, (b.top + b.bottom) / 2))
            return [{ across: true, from: 0, to: Math.min(b.left, w), at: cy }, { across: true, from: Math.max(b.right, 0), to: w, at: cy },
                    { across: false, from: 0, to: Math.min(b.top, h), at: cx }, { across: false, from: Math.max(b.bottom, 0), to: h, at: cx }]
        }
        delegate: Spacing {
            required property var modelData
            across: modelData.across
            from: modelData.from
            to: modelData.to
            at: modelData.at
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        /* What is dragged: { x, y (from where), kind: "press", "move", "box",
         * "size" or "turn", moved } and what each needs. */
        property var grab: null

        function cursorFor(handle) {
            if (handle.turn)
                return grab ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            /* The handle's direction as it shows, turned with the source. */
            const angle = Math.atan2(handle.hy, handle.hx) * 180 / Math.PI + handle.rect.rotation
            const step = ((Math.round(angle / 45) % 4) + 4) % 4
            return [Qt.SizeHorCursor, Qt.SizeFDiagCursor, Qt.SizeVerCursor, Qt.SizeBDiagCursor][step]
        }
        function follow(x, y) {
            const handle = editor.locked ? null : editor.handleAt(x, y)
            cursorShape = handle ? cursorFor(handle) : Qt.ArrowCursor
            const under = handle || editor.locked ? [] : editor.layersAt(x, y).slice(0, 1).map(r => r.index)
            if (JSON.stringify(under) !== JSON.stringify(editor.hovered))
                editor.hovered = under
        }
        /* A click: the top one under the mouse, or the one under the chosen. */
        function choose(x, y, modifiers) {
            const under = editor.layersAt(x, y)
            if (modifiers & Qt.ControlModifier) {
                if (under.length > 0)
                    EngineController.toggleSelected(under[0].index)
                return
            }
            const at = under.findIndex(r => r.selected)
            const pick = under.length === 0 ? null : under[at >= 0 ? (at + 1) % under.length : 0]
            EngineController.selectedLayer = pick ? pick.index : -1
        }
        onExited: if (!grab) editor.hovered = []

        onPressed: (event) => {
            editor.forceActiveFocus()
            if (event.button === Qt.RightButton) {
                const under = editor.locked ? [] : editor.layersAt(event.x, event.y)
                if (under.length === 0 || !editor.sources) {
                    editor.menuRequested()
                    return
                }
                if (!under.some(r => r.selected))
                    EngineController.selectedLayer = under[0].index
                editor.sources.openItemMenu()
                return
            }
            if (editor.locked)
                return
            const handle = editor.handleAt(event.x, event.y)
            if (handle) {
                grab = Object.assign({ x: event.x, y: event.y, kind: handle.turn ? "turn" : "size", moved: false }, handle)
                cursorShape = cursorFor(handle)
            } else {
                grab = { x: event.x, y: event.y, kind: "press", moved: false }
            }
        }
        onPositionChanged: (event) => {
            if (!grab) {
                follow(event.x, event.y)
                return
            }
            if (!grab.moved && Math.abs(event.x - grab.x) < 3 && Math.abs(event.y - grab.y) < 3)
                return
            grab.moved = true
            if (grab.kind === "press") {
                /* A chosen source is moved, also from under another; one that
                 * is not is chosen first; from an empty place a box starts. */
                let under = editor.layersAt(grab.x, grab.y)
                if (under.length > 0 && !under.some(r => r.selected)) {
                    choose(grab.x, grab.y, event.modifiers)
                    under = editor.layersAt(grab.x, grab.y)
                }
                if (under.some(r => r.selected)) {
                    grab.kind = "move"
                    grab.box = editor.selectionBox()
                    grab.others = editor.rects.filter(r => !r.selected).map(editor.around)
                    grab.dx = grab.dy = 0
                    editor.hovered = []
                    cursorShape = Qt.SizeAllCursor
                } else {
                    grab.kind = "box"
                }
            }
            const totalX = (event.x - grab.x) / editor.zoom, totalY = (event.y - grab.y) / editor.zoom
            if (grab.kind === "move")
                move(totalX, totalY, event.modifiers)
            else if (grab.kind === "box")
                box(event.x, event.y)
            else if (grab.kind === "turn")
                turn(event.x, event.y, event.modifiers)
            else
                size(totalX, totalY, event.modifiers)
        }

        function move(totalX, totalY, modifiers) {
            if (!grab.box)
                return
            let dx = totalX, dy = totalY, snap = { across: null, down: null }
            if (editor.snapping && !(modifiers & Qt.ControlModifier)) {
                snap = editor.snapMove({ left: grab.box.left + dx, right: grab.box.right + dx,
                                         top: grab.box.top + dy, bottom: grab.box.bottom + dy }, grab.others)
                dx += snap.across ? snap.across.by : 0
                dy += snap.down ? snap.down.by : 0
            }
            editor.guideX = snap.across ? snap.across.line : -1
            editor.guideY = snap.down ? snap.down.line : -1
            /* Whole pixels, except where it caught on something. */
            dx = snap.across ? dx : Math.round(dx)
            dy = snap.down ? dy : Math.round(dy)
            EngineController.moveSelectedBy(dx - grab.dx, dy - grab.dy)
            grab.dx = dx
            grab.dy = dy
        }
        function box(x, y) {
            boxShape.x = Math.min(x, grab.x)
            boxShape.y = Math.min(y, grab.y)
            boxShape.width = Math.abs(x - grab.x)
            boxShape.height = Math.abs(y - grab.y)
            boxShape.visible = true
            const a = editor.toCanvas(boxShape.x, boxShape.y)
            const b = editor.toCanvas(boxShape.x + boxShape.width, boxShape.y + boxShape.height)
            editor.hovered = editor.layersIn(a.x, a.y, b.x, b.y).map(r => r.index)
        }
        function turn(x, y, modifiers) {
            const r = grab.rect, p = editor.toCanvas(x, y)
            let angle = Math.atan2(p.y - (r.y + r.height / 2), p.x - (r.x + r.width / 2)) * 180 / Math.PI + 90
            if (modifiers & Qt.ShiftModifier)
                angle = Math.round(angle / 15) * 15
            else if (!(modifiers & Qt.ControlModifier) && Math.abs(angle - Math.round(angle / 90) * 90) < 5)
                angle = Math.round(angle / 90) * 90
            EngineController.setLayerRotation(r.index, Math.round(angle * 10) / 10)
        }
        function size(totalX, totalY, modifiers) {
            /* In the layer's own frame. */
            const r = grab.rect, hx = grab.hx, hy = grab.hy
            const a = r.rotation * Math.PI / 180
            const lx = totalX * Math.cos(a) + totalY * Math.sin(a)
            const ly = -totalX * Math.sin(a) + totalY * Math.cos(a)
            if (modifiers & Qt.AltModifier) {
                /* From the frame it had: sized before Alt was pressed, back to it first. */
                if (!grab.cropping)
                    EngineController.setLayerRect(r.index, r.x, r.y, r.width, r.height, r.flipH, r.flipV)
                grab.cropping = true
                editor.guideX = editor.guideY = -1
                EngineController.cropLayerFrom(r, hx < 0 ? lx : 0, hy < 0 ? ly : 0, hx > 0 ? -lx : 0, hy > 0 ? -ly : 0)
                return
            }
            if (grab.cropping) {
                EngineController.cropLayerFrom(r, 0, 0, 0, 0)
                grab.cropping = false
            }
            /* Past the opposite side they go below zero: turned over. */
            let w = r.width + hx * lx, h = r.height + hy * ly
            const shift = !!(modifiers & Qt.ShiftModifier)
            /* A bounding box is free unless Shift is held, as in OBS. */
            const keep = r.bounds ? shift : editor.lockAspect !== shift
            /* In the picture's own shape: the larger way at a corner. */
            function shape() {
                if (hx !== 0 && hy !== 0) {
                    if (Math.abs(w) < Math.abs(h) * r.aspect)
                        w = Math.abs(h) * r.aspect * (w < 0 ? -1 : 1)
                    else
                        h = Math.abs(w) / r.aspect * (h < 0 ? -1 : 1)
                } else if (hx !== 0) {
                    h = Math.abs(w) / r.aspect
                } else {
                    w = Math.abs(h) * r.aspect
                }
            }
            if (keep)
                shape()
            /* The dragged edges catch on the canvas, for an upright source. */
            let across = null, down = null
            if (editor.snapping && r.rotation === 0 && !(modifiers & Qt.ControlModifier)) {
                const lines = (extent) => (editor.settings.previewSnapEdges !== false ? [0, extent] : [])
                                          .concat(editor.settings.previewSnapCenter !== false ? [extent / 2] : [])
                const atX = hx > 0 ? r.x + w : r.x + r.width - w, atY = hy > 0 ? r.y + h : r.y + r.height - h
                if (hx !== 0)
                    across = editor.nearest(lines(editor.canvas.width).map(line => [atX, line]))
                if (hy !== 0)
                    down = editor.nearest(lines(editor.canvas.height).map(line => [atY, line]))
                if (keep && across && down) { /* one shape: the nearer of the two */
                    if (Math.abs(across.by) <= Math.abs(down.by)) down = null
                    else across = null
                }
                if (across) w += hx * across.by
                if (down) h += hy * down.by
                if (keep && across) h = Math.abs(w) / r.aspect * (h < 0 ? -1 : 1)
                if (keep && down) w = Math.abs(h) * r.aspect * (w < 0 ? -1 : 1)
            }
            if (!across && !(keep && down)) w = Math.round(w)
            if (!down && !(keep && across)) h = Math.round(h)
            editor.guideX = across ? across.line : -1
            editor.guideY = down ? down.line : -1
            /* The opposite side stays where it is; at the middle of a side,
             * the top left corner. */
            const ox = (hx || 1) * (w - r.width) / 2, oy = (hy || 1) * (h - r.height) / 2
            const cx = r.x + r.width / 2 + ox * Math.cos(a) - oy * Math.sin(a)
            const cy = r.y + r.height / 2 + ox * Math.sin(a) + oy * Math.cos(a)
            const width = Math.max(1, Math.abs(w)), height = Math.max(1, Math.abs(h))
            EngineController.setLayerRect(r.index, cx - width / 2, cy - height / 2, width, height,
                                          !r.bounds && w < 0 ? !r.flipH : r.flipH, !r.bounds && h < 0 ? !r.flipV : r.flipV)
        }

        function finish(event) {
            const done = grab
            grab = null
            boxShape.visible = false
            editor.guideX = -1
            editor.guideY = -1
            if (!done)
                return
            if (!done.moved) {
                if (event && done.kind === "press")
                    choose(done.x, done.y, event.modifiers)
            } else if (done.kind === "box") {
                const touched = editor.hovered, now = EngineController.selection
                const both = now.filter(i => touched.indexOf(i) < 0)
                if (event)
                    EngineController.selectLayers(event.modifiers & Qt.AltModifier ? both
                        : event.modifiers & Qt.ShiftModifier ? both.concat(touched)
                        : event.modifiers & Qt.ControlModifier ? both.concat(touched.filter(i => now.indexOf(i) < 0)) : touched)
            } else {
                EngineController.finishEdit()
            }
            if (event)
                follow(event.x, event.y)
        }
        onReleased: (event) => { if (event.button === Qt.LeftButton) finish(event) }
        onCanceled: finish(null)
    }

    Rectangle {
        id: boxShape
        visible: false
        color: Qt.alpha(Theme.accent, 0.15)
        border.color: Theme.accent
    }
    Rectangle {
        visible: editor.guideX >= 0
        x: editor.picture.x + Math.min(editor.picture.width - 1, editor.guideX * editor.zoom)
        y: editor.picture.y
        width: 1
        height: editor.picture.height
        color: Theme.accent
    }
    Rectangle {
        visible: editor.guideY >= 0
        x: editor.picture.x
        y: editor.picture.y + Math.min(editor.picture.height - 1, editor.guideY * editor.zoom)
        width: editor.picture.width
        height: 1
        color: Theme.accent
    }
}
