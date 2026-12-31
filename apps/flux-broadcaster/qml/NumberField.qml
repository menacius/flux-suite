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
    /* Shown with this many decimals; the wheel moves by step (Shift: ten);
     * a value is kept between from and to. */
    property int decimals: 0
    property real step: 1
    property real from: -Infinity
    property real to: Infinity
    Layout.fillWidth: !compact
    /* In a page that scrolls: the wheel is the page's until the field is picked. */
    property bool wheelNeedsFocus: false
    signal committed(real value)
    function bounded(v) { return Math.min(root.to, Math.max(root.from, v)) }
    function shown() { return Number(root.value).toLocaleString(Qt.locale("C"), 'f', root.decimals) }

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
        text: root.shown()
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
            if (isNaN(v))
                return
            const kept = root.bounded(v)
            if (kept !== root.value)
                root.committed(kept)
            else if (kept !== v)
                text = Qt.binding(root.shown) /* back to the value it keeps */
        }
        /* Mouse wheel nudges the value. */
        WheelHandler {
            enabled: root.enabledEdit && (!root.wheelNeedsFocus || field.activeFocus)
            onWheel: (event) => {
                const v = root.bounded(root.value + (event.angleDelta.y > 0 ? 1 : -1) * root.step * ((event.modifiers & Qt.ShiftModifier) ? 10 : 1))
                if (v !== root.value)
                    root.committed(root.decimals > 0 ? Number(v.toFixed(root.decimals)) : v)
            }
        }
    }
}
