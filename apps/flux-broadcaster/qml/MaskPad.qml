import QtQuick

/* The OBS plugin's joystick: drag to move the scene inside its mask, or a
 * camera (Shift for fine steps), double-click to centre it. moved(x, y) while dragging. */
Rectangle {
    id: pad
    property real valueX: 0
    property real valueY: 0
    /* What a pixel moves (Shift: finer), how it is rounded and how far it goes. */
    property real step: 2
    property real fineStep: 0.25
    property int decimals: 1
    property real limitX: 9999
    property real limitY: 9999
    signal moved(real x, real y)

    implicitWidth: 84
    implicitHeight: 84
    radius: Theme.r(8)
    color: Theme.input
    border.color: Theme.border

    Rectangle { anchors.centerIn: parent; width: parent.width - 14; height: 1; color: Theme.border }
    Rectangle { anchors.centerIn: parent; width: 1; height: parent.height - 14; color: Theme.border }
    Rectangle {
        id: puck
        width: 12; height: 12; radius: Theme.r(6)
        color: Theme.accent
        x: drag.pressed ? Math.max(4, Math.min(pad.width - 16, drag.mouseX - 6)) : (pad.width - width) / 2
        y: drag.pressed ? Math.max(4, Math.min(pad.height - 16, drag.mouseY - 6)) : (pad.height - height) / 2
    }
    MouseArea {
        id: drag
        anchors.fill: parent
        cursorShape: Qt.CrossCursor
        preventStealing: true
        property real fromX: 0
        property real fromY: 0
        property real startX: 0
        property real startY: 0
        onPressed: (mouse) => {
            fromX = mouse.x; fromY = mouse.y
            startX = pad.valueX; startY = pad.valueY
        }
        onPositionChanged: (mouse) => {
            const step = mouse.modifiers & Qt.ShiftModifier ? pad.fineStep : pad.step
            const clamp = (v, limit) => Number(Math.max(-limit, Math.min(limit, v)).toFixed(pad.decimals))
            pad.moved(clamp(startX + (mouse.x - fromX) * step, pad.limitX), clamp(startY + (mouse.y - fromY) * step, pad.limitY))
        }
        onDoubleClicked: pad.moved(0, 0)
    }
}
