import QtQuick

/* A monitor's whole length: where it is, and its in and out. Everything is
 * from 0 to 1. */
Item {
    id: bar
    property real at: 0
    property real from: -1
    property real to: -1
    signal moved(real at)
    implicitHeight: 16
    Rectangle {
        id: line
        anchors.verticalCenter: parent.verticalCenter
        x: 6; width: parent.width - 12; height: 4; radius: Theme.r(2)
        color: Theme.border
        Rectangle {
            visible: bar.from >= 0 || bar.to >= 0
            readonly property real a: Math.max(0, bar.from)
            readonly property real b: bar.to >= 0 ? Math.min(1, bar.to) : 1
            x: a * parent.width; width: Math.max(2, (b - a) * parent.width); height: parent.height
            color: Theme.accent
        }
    }
    Rectangle { x: 6 + Math.max(0, Math.min(1, bar.at)) * line.width - 4; anchors.verticalCenter: parent.verticalCenter; width: 8; height: 12; radius: Theme.r(2); color: Theme.accentBright }
    MouseArea {
        anchors.fill: parent
        preventStealing: true
        function go(x) { bar.moved(Math.max(0, Math.min(1, (x - 6) / line.width))) }
        onPressed: (mouse) => go(mouse.x)
        onPositionChanged: (mouse) => go(mouse.x)
    }
}
