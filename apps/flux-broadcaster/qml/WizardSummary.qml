import QtQuick

/* What a wizard is about to do: rows [{ icon, label, value }]. */
Column {
    id: summary
    property var rows: []
    spacing: 8
    Repeater {
        model: summary.rows
        delegate: Rectangle {
            id: row
            required property var modelData
            width: summary.width
            height: Math.max(name.implicitHeight, value.implicitHeight) + 18
            radius: Theme.r(6)
            color: Theme.raised
            border.color: Theme.border
            FluxIcon {
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                name: row.modelData.icon
                size: 18
                color: Theme.muted
            }
            Text {
                id: name
                x: 38
                width: 150
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.label
                color: Theme.muted
                wrapMode: Text.WordWrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            Text {
                id: value
                anchors.left: name.right
                anchors.leftMargin: 10
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.value
                color: Theme.text
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
        }
    }
}
