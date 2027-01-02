import QtQuick

/* The chosen clip's frame on the program picture: drag it to move, a corner
 * to scale, outside a corner to turn. */
Item {
    id: root
    property var frame: ({})
    readonly property real k: width / Math.max(1, Editor.sequence.width || 1)
    readonly property bool shown: frame.width > 0 && !Editor.playing
    property bool busy: false
    function read() { frame = Editor.frameOf() }
    Component.onCompleted: read()
    Connections {
        target: Editor
        function onClipChanged() { root.read() }
        function onValuesChanged() { root.read() }
        function onPositionChanged() { if (!Editor.playing) root.read() }
        function onPlayingChanged() { root.read() }
        function onSelectionChanged() { root.read() }
    }
    function value(key, fallback) { const v = Editor.values["p:" + key]; return v !== undefined ? Number(v) : fallback }

    Item {
        id: box
        visible: root.shown
        width: (root.frame.width || 0) * root.k
        height: (root.frame.height || 0) * root.k
        x: (root.frame.x || 0) * root.k - width / 2
        y: (root.frame.y || 0) * root.k - height / 2
        rotation: root.frame.rotation || 0
        Rectangle { anchors.fill: parent; color: "transparent"; border.color: Theme.accentBright; border.width: 1; antialiasing: true }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.SizeAllCursor
            preventStealing: true
            property point from
            property real x0
            property real y0
            property bool moved: false
            onPressed: (mouse) => { from = mapToItem(root, mouse.x, mouse.y); x0 = root.value("x", 0); y0 = root.value("y", 0); moved = false }
            onPositionChanged: (mouse) => {
                const at = mapToItem(root, mouse.x, mouse.y)
                let dx = (at.x - from.x) / root.k, dy = (at.y - from.y) / root.k
                if (!moved && Math.abs(at.x - from.x) + Math.abs(at.y - from.y) < 4) return
                moved = true
                if (mouse.modifiers & Qt.ShiftModifier) { if (Math.abs(dx) > Math.abs(dy)) dy = 0; else dx = 0 }
                let x = x0 + dx, y = y0 + dy
                /* The middle of the picture, and its edges, hold it a little. */
                const near = 8 / root.k
                if (Math.abs(root.frame.x + x - root.value("x", 0) - Editor.sequence.width / 2) < near) x += Editor.sequence.width / 2 - (root.frame.x + x - root.value("x", 0))
                if (Math.abs(root.frame.y + y - root.value("y", 0) - Editor.sequence.height / 2) < near) y += Editor.sequence.height / 2 - (root.frame.y + y - root.value("y", 0))
                Editor.setPair("p:x", Math.round(x), "p:y", Math.round(y), true)
            }
            onReleased: if (moved) Editor.setPair("p:x", root.value("x", 0), "p:y", root.value("y", 0), false)
        }
        Repeater {
            model: 8
            delegate: Item {
                id: grip
                required property int index
                /* Four corners to scale, and further out four to turn. */
                readonly property bool turn: index < 4
                readonly property int corner: index % 4
                readonly property real gx: corner === 0 || corner === 3 ? 0 : 1
                readonly property real gy: corner < 2 ? 0 : 1
                width: turn ? 30 : 12; height: width
                x: gx * box.width - width / 2
                y: gy * box.height - height / 2
                Rectangle { visible: !grip.turn; anchors.centerIn: parent; width: 8; height: 8; color: Theme.bright; border.color: Theme.accent }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: grip.turn ? Qt.PointingHandCursor : grip.corner % 2 ? Qt.SizeBDiagCursor : Qt.SizeFDiagCursor
                    preventStealing: true
                    property real first
                    property real start
                    property point middle
                    function measure(mouse) {
                        const at = mapToItem(root, mouse.x, mouse.y)
                        const dx = at.x - middle.x, dy = at.y - middle.y
                        return grip.turn ? Math.atan2(dy, dx) * 180 / Math.PI : Math.hypot(dx, dy)
                    }
                    onPressed: (mouse) => {
                        middle = Qt.point((root.frame.x || 0) * root.k, (root.frame.y || 0) * root.k)
                        first = measure(mouse)
                        start = grip.turn ? root.value("rotation", 0) : root.value("scale", 100)
                    }
                    onPositionChanged: (mouse) => {
                        const now = measure(mouse)
                        if (grip.turn) {
                            let to = start + ((now - first + 540) % 360) - 180
                            if (mouse.modifiers & Qt.ShiftModifier) to = Math.round(to / 15) * 15
                            Editor.setValue("p:rotation", Number(to.toFixed(1)), true)
                        } else if (first > 1) {
                            const to = Math.max(1, Math.min(400, start * now / first))
                            if (Editor.values["s:uniform"] === "0")
                                Editor.setPair("p:scale", Number(to.toFixed(1)), "p:scale_x", Number((root.value("scale_x", 100) * to / root.value("scale", 100)).toFixed(1)), true)
                            else
                                Editor.setValue("p:scale", Number(to.toFixed(1)), true)
                        }
                    }
                    onReleased: Editor.setValue(grip.turn ? "p:rotation" : "p:scale", root.value(grip.turn ? "rotation" : "scale", grip.turn ? 0 : 100), false)
                }
            }
        }
    }
}
