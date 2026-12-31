import QtQuick
import QtQuick.Controls.Basic

/* The boundary between two panels, as between the Broadcaster's docks. */
Item {
    id: handle
    implicitWidth: 8
    implicitHeight: 8
    readonly property bool active: SplitHandle.hovered || SplitHandle.pressed
    readonly property bool upright: height > width
    Rectangle {
        visible: handle.active
        anchors.centerIn: parent
        width: handle.upright ? 2 : parent.width
        height: handle.upright ? parent.height : 2
        color: handle.SplitHandle.pressed ? Theme.accent : Theme.borderStrong
    }
}
