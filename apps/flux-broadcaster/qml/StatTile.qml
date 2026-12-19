import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* One measure of the Performance dock: its name, its value now and its graph. */
ColumnLayout {
    id: root
    property string label
    property string value
    property string tip
    property bool warning: false
    property alias samples: graph.samples
    property alias floor: graph.floor
    property alias ceiling: graph.ceiling
    spacing: 2

    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered && root.tip !== ""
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
            color: root.warning ? Theme.warning : Theme.text
            font.family: Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
        }
    }
    Sparkline {
        id: graph
        Layout.fillWidth: true
        Layout.preferredHeight: 22
        color: root.warning ? Theme.warning : Theme.accent
    }
}
