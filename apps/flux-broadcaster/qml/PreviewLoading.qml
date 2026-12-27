import QtQuick
import Flux.Broadcaster

/* On a picture whose motion is on its way. */
Rectangle {
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    anchors.margins: 6
    width: 22
    height: 22
    radius: Theme.r(11)
    color: "#99000000"
    FluxIcon {
        anchors.centerIn: parent
        name: "refresh"
        size: 14
        color: "#ffffff"
        RotationAnimator on rotation { running: parent.visible; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
    }
}
