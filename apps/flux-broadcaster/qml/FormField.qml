import QtQuick
import QtQuick.Controls.Basic

/* A text field of a form. */
TextField {
    implicitHeight: 28
    color: Theme.text
    placeholderTextColor: Theme.disabled
    selectedTextColor: Theme.bright
    selectionColor: Theme.selection
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    leftPadding: 8
    selectByMouse: true
    background: Rectangle {
        radius: Theme.r(4)
        color: parent.enabled ? Theme.input : Theme.gutter
        border.color: parent.activeFocus ? Theme.accent : Theme.border
        Relief { sunken: true }
    }
}
