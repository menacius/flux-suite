import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* A small graph of one of PerformanceMonitor's series, newest at the right
 * (drawn in C++: SparklineGraph). Hovering marks the nearest sample and reads
 * it in a tool tip: `describe(ago)` gives its text, else `format(value)`.
 * Samples that were a warning or over the limit stay yellow or red. */
Item {
    id: root
    property alias series: graph.series
    property alias capacity: graph.capacity
    property alias floor: graph.floor
    property alias ceiling: graph.ceiling
    property alias color: graph.color
    property var format: (value) => Number(value).toFixed(1)
    property var describe: null
    readonly property bool hovering: hover.hovered
    /* The sample under the pointer, seconds back; -1 when none. */
    readonly property int hoverAgo: {
        if (!hover.hovered || graph.count === 0 || width <= 0) return -1
        const ago = Math.round((width - hover.point.position.x) / (width / (graph.capacity - 1)))
        return ago >= 0 && ago < graph.count ? ago : -1
    }
    /* Compared with the count, so that it is read again when the samples move
     * (the QML compiler drops a read whose value is not used). */
    readonly property point hoverPoint: hoverAgo >= 0 && hoverAgo < graph.count ? graph.pointAt(hoverAgo) : Qt.point(0, 0)

    Rectangle { anchors.fill: parent; color: Theme.gutter; radius: Theme.r(3) }
    SparklineGraph {
        id: graph
        anchors.fill: parent
        color: Theme.accent
        warningColor: Theme.warning
        limitColor: Theme.live
    }

    HoverHandler { id: hover; cursorShape: Qt.CrossCursor }
    Rectangle {
        visible: root.hoverAgo >= 0
        x: root.hoverPoint.x
        width: 1
        height: root.height
        color: Theme.bright
        opacity: 0.45
    }
    Rectangle {
        visible: root.hoverAgo >= 0
        width: 5; height: 5; radius: 2.5
        x: root.hoverPoint.x - width / 2
        y: root.hoverPoint.y - height / 2
        color: root.hoverAgo >= 0 && root.hoverAgo < graph.count ? graph.colorAt(root.hoverAgo) : graph.color
        border.color: Theme.bright
        border.width: 1
    }
    ToolTip.visible: hoverAgo >= 0
    ToolTip.delay: 0
    ToolTip.text: {
        if (hoverAgo < 0 || hoverAgo >= graph.count) return "" // the count: again when the samples move
        const when = hoverAgo === 0 ? qsTr("Now") : qsTr("%1 s ago").arg(hoverAgo)
        return when + "\n" + (describe ? describe(hoverAgo) : format(graph.valueAt(hoverAgo)))
    }
}
