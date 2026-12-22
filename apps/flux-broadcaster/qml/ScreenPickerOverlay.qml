import QtQuick
import QtQuick.Window
import QtQml
import Flux.Broadcaster

/* The eyedropper: a see-through window over every screen. The pointer is a
 * cross with the colour under it; a click takes it, Esc or a right click
 * cancels.
 *
 *   picker.pick((c) => apply(c))
 */
Instantiator {
    id: picker
    property var callback: null
    property color hover: "white"
    property bool active: false

    function pick(done) {
        if (!ScreenPicker.capture())
            return
        callback = done
        hover = "white"
        active = true
    }
    function finish(take) {
        const done = callback
        const c = hover
        active = false
        callback = null
        ScreenPicker.release()
        if (take && done)
            done(c)
    }

    model: active ? Qt.application.screens : []
    delegate: Window {
        id: overlay
        required property var modelData
        screen: modelData
        x: modelData.virtualX
        y: modelData.virtualY
        width: modelData.width
        height: modelData.height
        flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
        color: "#01000000"
        visible: true
        Component.onCompleted: { raise(); requestActivate() }

        Item {
            anchors.fill: parent
            focus: true
            Keys.onEscapePressed: picker.finish(false)

            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.CrossCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                function sample(mouse) {
                    const c = ScreenPicker.colorAt(overlay.x + mouse.x, overlay.y + mouse.y)
                    if (c !== undefined && c !== null)
                        picker.hover = c
                }
                onPositionChanged: (mouse) => sample(mouse)
                onClicked: (mouse) => {
                    if (mouse.button === Qt.RightButton) {
                        picker.finish(false)
                    } else {
                        sample(mouse)
                        picker.finish(true)
                    }
                }
            }
            /* The colour under the pointer, beside it. */
            Rectangle {
                visible: area.containsMouse
                x: Math.min(area.mouseX + 18, parent.width - width - 4)
                y: Math.min(area.mouseY + 18, parent.height - height - 4)
                width: label.implicitWidth + 36
                height: 26
                radius: Theme.r(4)
                color: "#e6141417"
                border.color: "#66ffffff"
                Rectangle {
                    x: 5; y: 5; width: 16; height: 16; radius: Theme.r(3)
                    color: picker.hover
                    border.color: "#99ffffff"
                }
                Text {
                    id: label
                    x: 27
                    anchors.verticalCenter: parent.verticalCenter
                    text: String(picker.hover).toUpperCase()
                    color: "white"
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSize
                }
            }
        }
    }
}
