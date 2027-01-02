import QtQuick

/* A command in a menu: its name, icon and keys are the command's (Commands),
 * and choosing it runs it, unless it says otherwise. */
FluxMenuItem {
    id: cmd
    property string command
    readonly property var of: Commands.byId[command] || null
    property string keys: command !== "" ? Commands.shown[command] || "" : ""
    text: of ? of.text : ""
    iconName: of ? of.icon : ""
    onTriggered: if (command !== "") Commands.run(command)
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
