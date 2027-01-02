import QtQuick
import QtQuick.Layouts

/* A few choices beside each other, one picked. */
Flow {
    id: choices
    property var options: []    // [{ value, label }]
    property var current
    signal chosen(var value)
    Layout.fillWidth: true
    spacing: 4
    Repeater {
        model: choices.options
        delegate: Rectangle {
            id: choice
            required property var modelData
            readonly property bool picked: choices.current === modelData.value
            width: choiceText.implicitWidth + 18
            height: 26
            radius: Theme.r(4)
            color: picked ? Theme.selection : choiceHover.hovered ? Theme.hover : Theme.button
            border.color: picked ? Theme.accent : Theme.border
            HoverHandler { id: choiceHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: choices.chosen(choice.modelData.value) }
            Text {
                id: choiceText
                anchors.centerIn: parent
                text: choice.modelData.label
                color: choice.picked ? Theme.bright : Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
        }
    }
}
