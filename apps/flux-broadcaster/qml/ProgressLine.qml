import QtQuick

/* How far something is, 0 to 1; below 0 there is no telling, and it only moves. */
Rectangle {
    id: groove
    property real progress: -1
    implicitHeight: 4
    radius: 2
    color: Theme.border
    clip: true
    Rectangle {
        visible: groove.progress >= 0
        width: parent.width * Math.min(1, Math.max(0, groove.progress)); height: parent.height; radius: 2
        color: Theme.accentText
    }
    Rectangle {
        visible: groove.progress < 0
        width: 30; height: parent.height; radius: 2
        color: Theme.accentText
        NumberAnimation on x { running: groove.visible && groove.progress < 0; loops: Animation.Infinite; from: -30; to: groove.width; duration: 1200 }
    }
}
