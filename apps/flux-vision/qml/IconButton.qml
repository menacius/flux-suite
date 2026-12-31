import QtQuick
import QtQuick.Controls.Basic

/* A button that is only its icon, with its name and key in the tip. */
FluxButton {
    property string tip
    property string keys
    compact: true
    tone: "transparent"
    textColor: checked ? Theme.accentText : enabled ? Theme.text : Theme.disabled
    focusPolicy: Qt.NoFocus
    ToolTip.visible: hovered && tip !== ""
    ToolTip.delay: 500
    ToolTip.text: keys !== "" ? tip + "  (" + keys + ")" : tip
}
