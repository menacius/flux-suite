import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control
    property string iconName
    property color tone: Theme.button
    property color toneHover: Theme.hover
    /* On the accent or the on air colour, the text that goes with them. */
    property color textColor: Qt.colorEqual(tone, Theme.accent) || Qt.colorEqual(tone, Theme.live) ? Theme.onAccent : Theme.text
    property bool compact: false
    /* Something drawn in the icon's place. */
    property Component leading: null

    implicitHeight: compact ? 28 : 32
    leftPadding: text ? 12 : 7
    rightPadding: text ? 12 : 7
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    font.weight: Font.DemiBold
    hoverEnabled: true

    contentItem: Row {
        spacing: 6
        Loader {
            active: control.leading !== null
            visible: active
            sourceComponent: control.leading
            anchors.verticalCenter: parent.verticalCenter
        }
        FluxIcon {
            visible: control.iconName !== "" && control.leading === null
            name: control.iconName
            size: control.compact ? 16 : 18
            color: control.enabled ? control.textColor : Theme.disabled
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            visible: control.text !== ""
            text: control.text
            font: control.font
            color: control.enabled ? control.textColor : Theme.disabled
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    background: Rectangle {
        radius: Theme.radius
        color: control.checked ? Theme.selection
             : control.down ? Qt.darker(control.toneHover, 1.15)
             : control.hovered ? control.toneHover : control.tone
        border.color: control.checked ? Theme.accent : Theme.relief > 0 && solid ? Theme.borderStrong : "transparent"
        /* Not on buttons that are only their icon until the pointer is over them. */
        readonly property bool solid: control.hovered || control.down || control.checked || control.tone.a > 0
        Relief { visible: Theme.relief > 0 && parent.solid; sunken: control.down || control.checked }
        Behavior on color { ColorAnimation { duration: 90 } }
    }
}
