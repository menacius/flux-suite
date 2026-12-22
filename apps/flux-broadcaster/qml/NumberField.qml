import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A labelled number that commits on Enter or focus loss. */
RowLayout {
    id: root
    property string label
    property real value
    property string suffix
    property bool enabledEdit: true
    /* Side by side with another: a short label, the field takes the rest. */
    property bool compact: false
    Layout.fillWidth: !compact
    signal committed(real value)

    Text {
        visible: !root.compact || root.label !== ""
        text: root.label
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        Layout.fillWidth: !root.compact
        Layout.preferredWidth: root.compact ? 14 : -1
    }
    TextField {
        id: field
        Layout.fillWidth: root.compact
        Layout.preferredWidth: root.compact ? 60 : 96
        implicitHeight: 26
        enabled: root.enabledEdit
        text: Number(root.value).toLocaleString(Qt.locale("C"), 'f', 0)
        validator: DoubleValidator { notation: DoubleValidator.StandardNotation; locale: "C" }
        color: Theme.text
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        rightPadding: suffixText.implicitWidth + 8
        selectByMouse: true
        background: Rectangle {
            radius: Theme.r(4)
            color: Theme.input
            border.color: field.activeFocus ? Theme.accent : Theme.border
        }
        Text {
            id: suffixText
            text: root.suffix
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        onEditingFinished: {
            const v = Number(text)
            if (!isNaN(v) && v !== root.value)
                root.committed(v)
        }
        /* Mouse wheel nudges the value. */
        WheelHandler {
            enabled: root.enabledEdit
            onWheel: (event) => root.committed(root.value + (event.angleDelta.y > 0 ? 1 : -1) * ((event.modifiers & Qt.ShiftModifier) ? 10 : 1))
        }
    }
}
