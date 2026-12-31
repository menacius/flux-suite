import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Buttons of which one is picked, on as many rows as they need:
 * options [{ value, label, icon }]. */
Flow {
    id: choices
    property var options: []
    property var current
    signal chosen(var value)
    Layout.fillWidth: true
    spacing: 6
    Repeater {
        model: choices.options
        delegate: AbstractButton {
            id: choice
            required property var modelData
            readonly property bool picked: choices.current === modelData.value
            hoverEnabled: true
            implicitHeight: 30
            leftPadding: 12
            rightPadding: 12
            background: Rectangle {
                radius: Theme.r(6)
                color: choice.picked ? Theme.selection : choice.hovered ? Theme.hover : Theme.button
                border.color: choice.picked || choice.visualFocus ? Theme.accent : Theme.border
            }
            contentItem: Row {
                spacing: 6
                FluxIcon {
                    visible: !!choice.modelData.icon
                    anchors.verticalCenter: parent.verticalCenter
                    name: choice.modelData.icon || ""
                    size: 16
                    color: choice.picked ? Theme.bright : Theme.muted
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: choice.modelData.label
                    color: choice.picked ? Theme.bright : Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
            onClicked: choices.chosen(modelData.value)
        }
    }
}
