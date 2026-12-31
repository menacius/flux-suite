import QtQuick
import QtQuick.Layouts

/* The name of a page of the settings, and under it where they are kept. */
ColumnLayout {
    property alias text: heading.text
    property alias where: where.text
    spacing: 14
    Layout.fillWidth: true
    Text {
        id: heading
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
        bottomPadding: 2
    }
    Text {
        id: where
        visible: text !== ""
        Layout.fillWidth: true
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        bottomPadding: 8
    }
}
