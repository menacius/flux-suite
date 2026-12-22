import QtQuick
import QtQuick.Controls.Basic

/* A number typed in a field; committed(value) on Enter or leaving it. */
TextField {
    id: number
    property real value
    property real from: 0
    property real to: 1e9
    property int decimals: 0
    signal committed(real value)
    implicitHeight: 28
    implicitWidth: 90
    text: Number(value).toFixed(decimals)
    color: Theme.text
    selectedTextColor: Theme.bright
    selectionColor: Theme.selection
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    horizontalAlignment: Text.AlignRight
    rightPadding: 8
    selectByMouse: true
    validator: DoubleValidator { bottom: number.from; top: number.to; decimals: number.decimals }
    background: Rectangle {
        radius: Theme.r(4)
        color: number.enabled ? Theme.input : Theme.gutter
        border.color: number.activeFocus ? Theme.accent : Theme.border
    }
    function commit() {
        const v = Math.max(from, Math.min(to, parseFloat(text)))
        if (isNaN(v)) { text = Number(value).toFixed(decimals); return }
        if (v !== value) committed(v)
    }
    onEditingFinished: commit()
}
