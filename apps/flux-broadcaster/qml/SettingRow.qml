import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* One setting: its label in a column of its own, its control beside it. */
RowLayout {
    id: row
    property string label
    default property alias content: holder.data
    Layout.fillWidth: true
    spacing: 10
    Text {
        text: row.label
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        Layout.preferredWidth: 120
        elide: Text.ElideRight
    }
    RowLayout {
        id: holder
        Layout.fillWidth: true
        spacing: 6
    }
}
