import QtQuick

/* A tab bar of labels; the current one is underlined in the accent.
 * The Form* controls are files of their own, not inline components of one
 * file: Qt 6.8 crashes when another file instantiates an inline component
 * whose root item has children. */
Row {
    id: tabs
    property var labels: []
    property int current: 0
    /* The owner keeps `current`: a tap only asks. */
    property bool controlled: false
    signal picked(int index)
    spacing: 2
    Repeater {
        model: tabs.labels
        delegate: Rectangle {
            required property int index
            required property string modelData
            width: tabLabel.implicitWidth + 28
            height: 32
            color: tabHover.hovered && tabs.current !== index ? Theme.hover : "transparent"
            radius: Theme.r(4)
            Text {
                id: tabLabel
                anchors.centerIn: parent
                text: modelData
                color: tabs.current === index ? Theme.bright : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: tabs.current === index ? Font.DemiBold : Font.Normal
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 2
                color: Theme.accent
                visible: tabs.current === index
            }
            HoverHandler { id: tabHover }
            TapHandler { onTapped: { tabs.picked(index); if (!tabs.controlled) tabs.current = index } }
        }
    }
}
