import QtQuick
import QtQuick.Controls.Basic

/* One area of docks (DockManager fills it). Hidden while it has none;
 * DockManager says so once it has rebuilt the area, so that emptying it on
 * the way does not hide it and lose its size. */
SplitView {
    property bool hasDocks: false
    visible: hasDocks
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
