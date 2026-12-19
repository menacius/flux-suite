import QtQuick
import QtQuick.Controls.Basic

/* Check */
CheckBox {
    id: check
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    indicator: Rectangle {
        x: check.leftPadding
        y: (check.height - height) / 2
        width: 16
        height: 16
        radius: 3
        color: check.checked ? Theme.accent : Theme.input
        border.color: check.checked ? Theme.accent : Theme.borderStrong
        FluxIcon { anchors.centerIn: parent; name: "check"; size: 12; color: Theme.bright; visible: check.checked }
    }
    contentItem: Text {
        leftPadding: check.indicator.width + 8
        text: check.text
        color: check.enabled ? Theme.text : Theme.disabled
        font: check.font
        wrapMode: Text.WordWrap
        verticalAlignment: Text.AlignVCenter
    }
}
