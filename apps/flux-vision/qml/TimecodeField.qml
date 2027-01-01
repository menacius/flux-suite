import QtQuick
import QtQuick.Controls.Basic

/* A time that is dragged, a frame for each point (Shift: ten, Ctrl: one every
 * ten points), or typed after a click. */
Item {
    id: root
    property string text
    /* The frame it shows, where a drag starts from. */
    property var frameNow: () => 0
    signal dragStarted()
    signal scrubbed(real frame)
    signal typed(string text)

    implicitWidth: 104
    implicitHeight: 26

    function edit() { field.text = root.text; field.visible = true; field.forceActiveFocus(); field.selectAll() }

    Text {
        id: words
        visible: !field.visible
        x: 8
        anchors.verticalCenter: parent.verticalCenter
        text: root.text
        color: mouse.containsMouse || mouse.pressed ? Theme.accentHover : Theme.accentBright
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontSize + 1
    }
    /* Dotted in Premiere: it says that it moves. */
    Rectangle {
        visible: words.visible && (mouse.containsMouse || mouse.pressed)
        x: words.x; y: words.y + words.height
        width: words.width; height: 1
        color: words.color
        opacity: 0.6
    }
    MouseArea {
        id: mouse
        x: words.x - 4
        width: words.width + 8
        height: parent.height
        enabled: words.visible && root.text !== ""
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        property real last: 0
        property real from: 0
        property real frame: 0
        property bool dragging: false
        onPressed: (event) => { from = last = mouseX + x; dragging = false }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const at = mouseX + x
            if (!dragging) {
                if (Math.abs(at - from) < 3)
                    return
                dragging = true
                root.dragStarted()
                frame = root.frameNow()
                last = at
                return
            }
            const before = Math.round(frame)
            frame = Math.max(0, frame + (at - last) * (event.modifiers & Qt.ShiftModifier ? 10 : event.modifiers & Qt.ControlModifier ? 0.1 : 1))
            last = at
            if (Math.round(frame) !== before)
                root.scrubbed(Math.round(frame))
        }
        onReleased: if (!dragging) root.edit()
        ToolTip.visible: containsMouse && !pressed
        ToolTip.delay: 800
        ToolTip.text: qsTr("Drag to move in time (Shift: faster, Ctrl: slower), or click to type")
    }
    FormField {
        id: field
        visible: false
        anchors.fill: parent
        leftPadding: 7
        rightPadding: 2
        color: Theme.accentBright
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontSize + 1
        onAccepted: { root.typed(text); visible = false }
        onActiveFocusChanged: if (!activeFocus) visible = false
        Keys.onEscapePressed: visible = false
    }
}
