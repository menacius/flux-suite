import QtQuick
import QtQuick.Controls.Basic

/* Text to look for; Esc empties it. */
FormField {
    id: field
    placeholderText: qsTr("Search")
    leftPadding: 28
    rightPadding: 24
    Keys.onEscapePressed: { text = ""; focus = false }
    FluxIcon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 14; color: Theme.muted }
    IconToggle {
        visible: field.text !== ""
        anchors.right: parent.right
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        name: "close"
        size: 12
        onClicked: field.text = ""
    }
}
