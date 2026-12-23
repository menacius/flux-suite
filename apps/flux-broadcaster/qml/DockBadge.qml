import QtQuick
import Flux.Broadcaster

/* The dot on a dock's tab. badge and alternate are FluxBadge values; with an
 * alternate the dot changes between the two. */
Rectangle {
    id: dot
    property int badge
    property int alternate
    property color ring: "transparent"
    property bool second: false
    function colorOf(value) {
        return [Theme.muted, Theme.success, Theme.live, Theme.warning, Theme.accent][value] || Theme.accent
    }
    width: 9
    height: 9
    radius: width / 2
    color: colorOf(second && alternate !== 0 ? alternate : badge)
    border.width: 1.5
    border.color: ring
    Timer {
        running: dot.visible && dot.alternate !== 0
        interval: 600
        repeat: true
        onTriggered: dot.second = !dot.second
        onRunningChanged: if (!running) dot.second = false
    }
}
