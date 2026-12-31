import QtQuick

/* A menu's entry with the keys that do the same. */
FluxMenuItem {
    id: cmd
    property string keys
    rightPadding: keys !== "" ? hint.implicitWidth + 28 : 8
    Text {
        id: hint
        text: cmd.keys
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        color: cmd.enabled ? Theme.muted : Theme.disabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
}
