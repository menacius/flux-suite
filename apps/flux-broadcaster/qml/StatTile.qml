import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* One measure of the Performance stats dock: its name, its value now and its graph. */
ColumnLayout {
    id: root
    property string label
    property string value
    property string tip
    /* Now: 0 normal, 1 a warning (yellow), 2 over the limit (red). The graph
     * keeps the colour each of its samples had. */
    readonly property int level: (PerformanceMonitor.values.levels || {})[series] || 0
    property alias series: graph.series
    property alias floor: graph.floor
    property alias ceiling: graph.ceiling
    property alias capacity: graph.capacity
    /* What the graph's tool tip says of a sample: see Sparkline. */
    property alias format: graph.format
    property alias describe: graph.describe
    spacing: 2

    HoverHandler { id: hover }
    /* The graph has its own tool tip. */
    ToolTip.visible: hover.hovered && !graph.hovering && root.tip !== ""
    ToolTip.text: root.tip

    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Text {
            Layout.fillWidth: true
            text: root.label
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
        }
        Text {
            text: root.value
            color: root.level >= 2 ? Theme.live : root.level === 1 ? Theme.warning : Theme.text
            font.family: Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
        }
    }
    Sparkline {
        id: graph
        Layout.fillWidth: true
        Layout.preferredHeight: 22
    }
}
