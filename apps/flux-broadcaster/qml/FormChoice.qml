import QtQuick
import QtQuick.Controls.Basic

/* A list of labels; activated(index) when one is chosen. */
ComboBox {
    id: combo
    implicitHeight: 28
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    background: Rectangle {
        radius: 4
        color: combo.enabled ? Theme.input : Theme.gutter
        border.color: combo.activeFocus ? Theme.accent : Theme.border
    }
    contentItem: Text {
        leftPadding: 8
        text: combo.displayText
        color: combo.enabled ? Theme.text : Theme.disabled
        font: combo.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    delegate: ItemDelegate {
        required property int index
        required property var modelData
        width: combo.width
        height: 26
        highlighted: combo.highlightedIndex === index
        contentItem: Text {
            text: typeof modelData === "object" && modelData !== null ? (modelData[combo.textRole] || "") : modelData
            color: Theme.text
            font: combo.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle { color: highlighted ? Theme.selection : Theme.raised }
    }
    popup.background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 4 }
}
