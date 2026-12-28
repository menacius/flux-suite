import QtQuick
import QtQuick.Controls.Basic

/* Docks one under the other in the bottom area (side by side in the left
 * and right ones): groups stacked in one place of an area, each sized by
 * dragging the boundary between them. DockManager creates these. */
SplitView {
    id: stack
    property var manager // DockManager
    property string area
    property int headIndex // the first group of the stack in the area
    property bool fill
    property real size: -1
    readonly property bool isStack: true

    readonly property bool horizontal: manager ? manager.isRow(area) : area === "bottom"
    orientation: horizontal ? Qt.Vertical : Qt.Horizontal
    SplitView.fillWidth: horizontal && fill
    SplitView.fillHeight: !horizontal && fill
    SplitView.preferredWidth: horizontal ? (size > 0 ? size : 300) : -1
    SplitView.preferredHeight: !horizontal ? (size > 0 ? size : 240) : -1
    SplitView.minimumWidth: horizontal ? 180 : 0
    SplitView.minimumHeight: horizontal ? 0 : 110
    onResizingChanged: if (!resizing && manager) manager.sizesChanged()

    handle: Item {
        implicitWidth: 8
        implicitHeight: 8
        Rectangle {
            anchors.centerIn: parent
            width: parent.width > parent.height ? 48 : 3
            height: parent.width > parent.height ? 3 : 48
            radius: Theme.r(1.5)
            color: SplitHandle.pressed ? Theme.accent : Theme.borderStrong
            visible: SplitHandle.hovered || SplitHandle.pressed
        }
    }
}
