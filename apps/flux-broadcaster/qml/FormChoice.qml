import QtQuick
import QtQuick.Controls.Basic

/* The drop-down of every form and dock: a list of labels, activated(index)
 * when one is chosen. */
ComboBox {
    id: combo
    /* Each choice has an icon: its own ({icon}), the one at its place in
     * `icons`, or `iconName` for all of them. */
    property string iconName: "dots"
    property var icons: []
    function iconOf(index, choice) {
        return (choice && choice.icon) || icons[index] || iconName
    }
    implicitHeight: 28
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    hoverEnabled: true
    background: Rectangle {
        radius: Theme.r(6)
        color: !combo.enabled ? Theme.gutter : combo.hovered || combo.popup.visible ? Theme.hover : Theme.input
        border.color: combo.activeFocus || combo.popup.visible ? Theme.accent
                    : combo.hovered ? Theme.borderStrong : Theme.border
        Behavior on color { ColorAnimation { duration: 90 } }
        Relief {}
    }
    contentItem: Item {
        implicitWidth: measure.advanceWidth + 44
        TextMetrics { id: measure; font: combo.font; text: combo.displayText }
        FluxIcon {
            id: shownIcon
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            visible: combo.currentIndex >= 0 && combo.width > 90
            name: visible ? combo.iconOf(combo.currentIndex, combo.model ? combo.model[combo.currentIndex] : null) : ""
            size: 15
            color: combo.enabled ? Theme.muted : Theme.disabled
        }
        Text {
            id: shown
            anchors.fill: parent
            leftPadding: shownIcon.visible ? 30 : 8
            rightPadding: 4
            text: combo.displayText
            color: combo.enabled ? Theme.text : Theme.disabled
            font: combo.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
    indicator: Text {
        x: combo.width - width - 8
        anchors.verticalCenter: parent.verticalCenter
        text: "▾"
        color: !combo.enabled ? Theme.disabled : combo.hovered ? Theme.bright : Theme.muted
        font.pixelSize: Theme.fontSize + 1
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        width: ListView.view ? ListView.view.width : combo.width
        height: 28
        padding: 0
        hoverEnabled: true
        highlighted: combo.highlightedIndex === index
        contentItem: Item {
            FluxIcon {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                name: combo.iconOf(option.index, option.modelData)
                size: 15
                color: option.index === combo.currentIndex ? Theme.accentText : Theme.muted
            }
            Text {
                anchors.fill: parent
                leftPadding: 30
                rightPadding: 8
                text: typeof option.modelData === "object" && option.modelData !== null
                      ? (option.modelData[combo.textRole] || "") : option.modelData
                color: option.index === combo.currentIndex ? Theme.accentText
                     : option.highlighted || option.hovered ? Theme.bright : Theme.text
                font: combo.font
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
        }
        background: Rectangle {
            radius: Theme.r(6)
            color: option.highlighted || option.hovered ? Theme.hover
                 : option.index === combo.currentIndex ? Theme.selection : "transparent"
        }
    }
    popup.padding: 6
    /* The style's list draws a frame of the palette's mid colour over its
     * entries (light where a window has no palette of ours): ours has none. */
    popup.contentItem: ListView {
        clip: true
        implicitHeight: contentHeight
        model: combo.delegateModel
        currentIndex: combo.highlightedIndex
        highlightMoveDuration: 0
        ScrollIndicator.vertical: ScrollIndicator {}
    }
    /* The style's own height leaves the padding out. */
    popup.height: Math.min(popup.contentItem.implicitHeight + 12, 320)
    popup.background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
}
