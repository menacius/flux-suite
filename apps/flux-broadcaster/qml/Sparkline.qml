import QtQuick
import QtQuick.Shapes

/* A small graph of the last samples, newest at the right. The top is the
 * largest of them, at least `floor`; `ceiling` above 0 fixes it. */
Item {
    id: root
    property var samples: []
    property int capacity: 120
    property real floor: 1
    property real ceiling: 0
    property color color: Theme.accent
    readonly property real peak: {
        if (ceiling > 0) return ceiling
        let m = floor
        for (const v of samples) m = Math.max(m, v)
        return m
    }
    readonly property var points: {
        const n = samples.length, list = []
        if (width <= 0 || height <= 0) return list
        const step = width / (capacity - 1)
        for (let i = 0; i < n; ++i)
            list.push(Qt.point(width - (n - 1 - i) * step,
                               height - 1 - Math.min(1, samples[i] / peak) * (height - 2)))
        return list
    }

    Rectangle { anchors.fill: parent; color: Theme.gutter; radius: Theme.r(3) }
    Shape {
        anchors.fill: parent
        visible: root.points.length > 1
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: "transparent"
            fillColor: Qt.rgba(root.color.r, root.color.g, root.color.b, 0.18)
            PathPolyline {
                path: root.points.length > 1
                      ? [Qt.point(root.points[0].x, root.height)].concat(root.points, [Qt.point(root.width, root.height)])
                      : []
            }
        }
        ShapePath {
            strokeColor: root.color
            strokeWidth: 1.2
            fillColor: "transparent"
            PathPolyline { path: root.points }
        }
    }
}
