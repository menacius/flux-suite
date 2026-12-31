import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* The boundary between two docks of a SplitView: dragging it makes one grow
 * and the other shrink, and no other dock moves. SplitView by itself gives
 * the change to the one item that fills the spare room, wherever that is; so
 * while the pointer is on a boundary, the item after it fills instead, and
 * the usual one again afterwards. */
Item {
    id: handle
    /* The SplitView: a handle's parent is its content item. */
    property Item split
    implicitWidth: 8
    implicitHeight: 8
    readonly property bool active: SplitHandle.hovered || SplitHandle.pressed
    /* The handle is as long as the split: upright, between items side by side. */
    readonly property bool upright: height > width

    /* The split keeps which handle has moved the filling and what filled
     * before (split.fillHandle, split.usualFill): the pointer can reach the
     * next handle before it has left this one. */
    function freeze() {
        for (let i = 0; i < split.count; ++i) {
            const each = split.itemAt(i)
            if (upright) each.SplitView.preferredWidth = each.width
            else each.SplitView.preferredHeight = each.height
        }
    }
    /* Every item keeps the size it has while the filling one changes. */
    function fillWith(item) {
        freeze()
        for (let i = 0; i < split.count; ++i)
            split.itemAt(i).fill = split.itemAt(i) === item
    }
    function take() {
        if (!split) return
        let after = null, current = null
        for (let i = 0; i < split.count; ++i) {
            const each = split.itemAt(i)
            if (each.fill) current = each
            const at = upright ? each.x - x : each.y - y
            if (at > 0 && (!after || at < (upright ? after.x - x : after.y - y))) after = each
        }
        if (!after) return
        /* SplitView fills with the last item when none is marked. */
        if (!split.fillHandle) split.usualFill = current || split.itemAt(split.count - 1)
        split.fillHandle = handle
        fillWith(after)
    }
    function release() {
        if (!split || split.fillHandle !== handle) return
        fillWith(split.usualFill)
        split.fillHandle = null
    }
    onActiveChanged: active ? take() : release()

    Rectangle {
        anchors.centerIn: parent
        width: handle.upright ? (handle.active ? 2 : 3) : (handle.active ? parent.width : 48)
        height: handle.upright ? (handle.active ? parent.height : 48) : (handle.active ? 2 : 3)
        radius: Theme.r(1.5)
        color: SplitHandle.pressed ? Theme.accent : Theme.borderStrong
        visible: handle.active
    }
}
