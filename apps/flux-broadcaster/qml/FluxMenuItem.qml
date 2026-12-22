import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A menu's entry: an icon, the label and, on the right, its tick or the
 * arrow of a submenu. */
MenuItem {
    id: item
    property string iconName: subMenu && subMenu.iconName ? subMenu.iconName : ""
    property color iconColor: Theme.muted

    implicitHeight: 30
    implicitWidth: Math.ceil(label.implicitWidth) + leftPadding + rightPadding + 24 + (mark.visible ? 22 : 0)
    leftPadding: 8
    rightPadding: 8
    topPadding: 0
    bottomPadding: 0
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    indicator: null
    arrow: null
    contentItem: RowLayout {
        spacing: 8
        FluxIcon {
            name: item.iconName
            size: 16
            color: !item.enabled ? Theme.disabled : item.highlighted ? Theme.bright : item.iconColor
        }
        Text {
            id: label
            Layout.fillWidth: true
            text: item.text
            font: item.font
            color: !item.enabled ? Theme.disabled : item.highlighted ? Theme.bright : Theme.text
            elide: Text.ElideRight
        }
        Item {
            id: mark
            implicitWidth: 14
            implicitHeight: 14
            visible: item.checkable || item.subMenu !== null
            FluxIcon { anchors.centerIn: parent; visible: item.checked; name: "check"; size: 14; color: Theme.accentText }
            Text { anchors.centerIn: parent; visible: item.subMenu !== null; text: "\u25b8"; color: Theme.muted; font.pixelSize: Theme.fontSize }
        }
    }
    background: Rectangle {
        radius: Theme.r(6)
        color: item.highlighted && item.enabled ? Theme.hover : "transparent"
    }
}
