import QtQuick
import QtQuick.Controls.Basic

/* The steps of undo; a click goes to how things were after one. */
Item {
    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: 6
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: Editor.history
        currentIndex: Editor.historyAt
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            id: step
            required property int index
            required property string modelData
            readonly property bool now: index === Editor.historyAt
            readonly property bool undone: index > Editor.historyAt
            width: list.width - 8
            height: 26
            radius: Theme.r(4)
            color: now ? Theme.selection : hover.hovered ? Theme.hover : "transparent"
            FluxIcon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: step.index === 0 ? "folder" : step.undone ? "redo" : "check"; size: 13; color: step.now ? Theme.accentBright : step.undone ? Theme.disabled : Theme.muted }
            VisionLabel { x: 30; width: parent.width - 38; anchors.verticalCenter: parent.verticalCenter; text: step.modelData; color: step.now ? Theme.bright : step.undone ? Theme.disabled : Theme.text }
            HoverHandler { id: hover }
            TapHandler { onTapped: Editor.goHistory(step.index) }
        }
    }
}
