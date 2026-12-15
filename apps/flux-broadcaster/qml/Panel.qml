import QtQuick
import QtQuick.Layouts

/* A dock: title bar with optional actions, then content. */
Rectangle {
    id: panel
    property string title
    property alias actions: actionRow.data
    default property alias content: body.data

    color: Theme.window
    radius: Theme.radius
    border.color: Theme.border
    clip: true

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            Layout.leftMargin: 12
            Layout.rightMargin: 6
            Text {
                text: panel.title
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.letterSpacing: 0.8
                font.capitalization: Font.AllUppercase
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Row { id: actionRow; spacing: 2 }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }
}
