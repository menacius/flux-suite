import QtQuick
import QtQuick.Layouts

/* The title of a wizard's page and the line under it. */
ColumnLayout {
    id: heading
    property string title
    property string text
    Layout.fillWidth: true
    spacing: 4
    Text {
        Layout.fillWidth: true
        text: heading.title
        color: Theme.bright
        wrapMode: Text.WordWrap
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
    }
    FormHint {
        Layout.fillWidth: true
        visible: text !== ""
        text: heading.text
    }
}
