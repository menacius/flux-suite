import QtQuick
import QtQuick.Layouts

/* A value on a slider, typed beside it; the arrow puts it back to its own. */
RowLayout {
    id: dial
    property string label
    property real from
    property real to
    property real base
    property real step
    property real value
    property int decimals
    property string unit
    signal turned(real value)
    Layout.fillWidth: true
    spacing: 8
    Text {
        Layout.preferredWidth: 112
        text: dial.label
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        elide: Text.ElideRight
    }
    FluxSlider {
        Layout.fillWidth: true
        Layout.minimumWidth: 50
        from: dial.from
        to: dial.to
        stepSize: dial.step
        value: dial.value
        onMoved: dial.turned(value)
        Accessible.name: dial.label
    }
    NumberField {
        compact: true
        Layout.preferredWidth: 74
        Layout.maximumWidth: 74
        value: dial.value
        suffix: dial.unit
        decimals: dial.decimals
        step: dial.step
        from: dial.from
        to: dial.to
        onCommitted: (v) => dial.turned(v)
    }
    IconToggle {
        name: "undo"
        opacity: Math.abs(dial.value - dial.base) > 1e-6 ? 1 : 0
        enabled: opacity > 0
        onClicked: dial.turned(dial.base)
    }
}
