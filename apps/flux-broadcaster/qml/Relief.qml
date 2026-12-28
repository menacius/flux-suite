import QtQuick
import Flux.Broadcaster

/* The raised or sunken look of a theme with "shape.relief": a light from
 * above over its parent, which keeps its own colour. Flat themes draw
 * nothing. */
Rectangle {
    property bool sunken: false
    readonly property real depth: Theme.relief
    anchors.fill: parent
    anchors.margins: parent.border ? parent.border.width : 0
    radius: Math.max(0, (parent.radius || 0) - anchors.margins)
    visible: depth > 0
    gradient: Gradient {
        GradientStop { position: 0; color: sunken ? Qt.rgba(0, 0, 0, 0.42 * depth) : Qt.rgba(1, 1, 1, 0.17 * depth) }
        GradientStop { position: 0.48; color: sunken ? Qt.rgba(0, 0, 0, 0.08 * depth) : Qt.rgba(1, 1, 1, 0.03 * depth) }
        GradientStop { position: 0.52; color: sunken ? Qt.rgba(0, 0, 0, 0.04 * depth) : Qt.rgba(0, 0, 0, 0.05 * depth) }
        GradientStop { position: 1; color: sunken ? Qt.rgba(1, 1, 1, 0.07 * depth) : Qt.rgba(0, 0, 0, 0.3 * depth) }
    }
}
