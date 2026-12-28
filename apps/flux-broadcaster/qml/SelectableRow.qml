import QtQuick
import QtQuick.Layouts

/* A list row with an icon (or a leading item, such as a thumbnail), a
 * label (and under it an optional subtitle) and trailing toggles. */
Rectangle {
    id: row
    property string iconName
    property string label
    property string detail
    property string subtitle
    property bool selected: false
    property bool live: false
    property alias trailing: trailingRow.data
    property Component leading: null
    signal clicked()
    signal doubleClicked()

    height: 34
    radius: Theme.r(6)
    color: selected ? Theme.selection : mouse.containsMouse ? Theme.hover : "transparent"

    Relief { visible: Theme.relief > 0 && row.selected }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: row.clicked()
        onDoubleClicked: row.doubleClicked()
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 6
        spacing: 8
        Rectangle {
            visible: row.live
            width: 6; height: 6; radius: Theme.r(3)
            color: Theme.live
        }
        Loader { active: row.leading !== null; visible: active; sourceComponent: row.leading }
        FluxIcon { visible: row.leading === null; name: row.iconName; size: 16; color: row.selected ? Theme.bright : Theme.muted }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                text: row.label
                color: row.selected ? Theme.bright : Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Text {
                visible: row.subtitle !== ""
                text: row.subtitle
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
        Text {
            visible: row.detail !== ""
            text: row.detail
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        Row { id: trailingRow; spacing: 2 }
    }
}
