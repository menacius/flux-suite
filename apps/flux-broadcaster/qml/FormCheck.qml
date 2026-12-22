import QtQuick
import QtQuick.Controls.Basic

/* An on/off choice in a form: FluxSwitch's switch, before the label. */
CheckBox {
    id: check
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    indicator: Rectangle {
        implicitWidth: 36
        implicitHeight: 20
        x: check.leftPadding
        y: (check.height - height) / 2
        radius: Theme.r(10)
        opacity: check.enabled ? 1 : 0.4
        color: check.checked ? Theme.accent : Theme.button
        border.color: check.checked ? Theme.accent : Theme.borderStrong
        Rectangle {
            x: check.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 14; height: 14; radius: Theme.r(7)
            color: Theme.knob
            Behavior on x { NumberAnimation { duration: 90 } }
        }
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
