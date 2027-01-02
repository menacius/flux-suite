import QtQuick
import QtQuick.Controls.Basic

/* A parameter's keyframes along the clip. */
Item {
    id: strip
    property string key
    property var keys: []
    property int held: -1
    property real heldAt: 0
    implicitHeight: 16
    function read() { keys = Editor.keysOf(key) }
    Component.onCompleted: read()
    onKeyChanged: read()
    Connections {
        target: Editor
        function onValuesChanged() { if (strip.held < 0) strip.read() }
        function onClipChanged() { if (strip.held < 0) strip.read() }
        function onSequenceChanged() { if (strip.held < 0) strip.read() }
    }
    readonly property real playhead: {
        const clip = Editor.clip
        return clip.end > clip.start ? (Editor.position - clip.start) / (clip.end - clip.start) : -1
    }
    Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 12; radius: Theme.r(3); color: Theme.input; border.color: Theme.border }
    MouseArea {
        anchors.fill: parent
        onPressed: (mouse) => go(mouse.x)
        onPositionChanged: (mouse) => go(mouse.x)
        function go(x) {
            const clip = Editor.clip
            Editor.seek(Math.round(clip.start + Math.max(0, Math.min(1, x / width)) * (clip.end - clip.start - 1)), false)
        }
    }
    Repeater {
        model: strip.keys.length
        delegate: Item {
            id: mark
            required property int index
            readonly property var data_: strip.keys[index] || ({ at: 0, ease: "linear" })
            x: (strip.held === index ? strip.heldAt : data_.at) * strip.width - 6
            width: 12; height: strip.height
            Rectangle {
                anchors.centerIn: parent
                width: 8; height: 8
                rotation: mark.data_.ease === "hold" ? 0 : 45
                radius: mark.data_.ease === "smooth" ? 4 : mark.data_.ease === "start" || mark.data_.ease === "end" ? 2 : 0
                color: area.containsMouse || strip.held === mark.index ? Theme.bright : Theme.accentBright
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                property real from
                onPressed: (mouse) => {
                    if (mouse.button === Qt.RightButton) {
                        menu.at = mark.data_.at
                        menu.ease = mark.data_.ease
                        menu.popup()
                        return
                    }
                    from = mark.data_.at
                    strip.heldAt = from
                    strip.held = mark.index
                }
                onPositionChanged: (mouse) => {
                    if (strip.held !== mark.index) return
                    strip.heldAt = Math.max(0, Math.min(1, mapToItem(strip, mouse.x, 0).x / strip.width))
                    Editor.moveKey(strip.key, from, strip.heldAt, true)
                }
                onReleased: {
                    if (strip.held !== mark.index) return
                    const moved = Math.abs(strip.heldAt - from) > 1e-6
                    const to = strip.heldAt
                    strip.held = -1
                    if (moved) Editor.moveKey(strip.key, from, to, false)
                    strip.read()
                }
            }
        }
    }
    Rectangle { visible: strip.playhead >= 0 && strip.playhead <= 1; x: strip.playhead * strip.width; width: 1; height: parent.height; color: Theme.accentBright }
    FluxMenu {
        id: menu
        property real at
        property string ease
        FluxMenuItem { text: qsTr("Smooth"); checkable: true; checked: menu.ease === "smooth"; onTriggered: Editor.setEase(strip.key, menu.at, "smooth") }
        FluxMenuItem { text: qsTr("Slow start"); checkable: true; checked: menu.ease === "start"; onTriggered: Editor.setEase(strip.key, menu.at, "start") }
        FluxMenuItem { text: qsTr("Slow end"); checkable: true; checked: menu.ease === "end"; onTriggered: Editor.setEase(strip.key, menu.at, "end") }
        FluxMenuItem { text: qsTr("Straight"); checkable: true; checked: menu.ease === "linear"; onTriggered: Editor.setEase(strip.key, menu.at, "linear") }
        FluxMenuItem { text: qsTr("Hold"); checkable: true; checked: menu.ease === "hold"; onTriggered: Editor.setEase(strip.key, menu.at, "hold") }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Remove"); iconName: "remove"; onTriggered: Editor.removeKey(strip.key, menu.at) }
    }
}
