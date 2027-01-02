import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The head of a track beside the timeline. */
Rectangle {
    id: head
    property var track: ({})
    signal menuRequested()
    signal renameRequested()
    color: Theme.window
    /* A name the user gave, or a camera's. */
    readonly property bool named: !!track.name && track.name !== track.code
    HoverHandler { id: headHover }
    ToolTip.visible: headHover.hovered && named && !nameLabel.visible
    ToolTip.delay: 600
    ToolTip.text: track.name || ""
    VisionLabel {
        id: nameLabel
        visible: head.named && head.height >= 44
        anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
        anchors.leftMargin: 8; anchors.rightMargin: 6; anchors.bottomMargin: 6
        text: head.track.name || ""
        color: Theme.muted
        font.pixelSize: Theme.smallFontSize
        elide: Text.ElideRight
    }
    RowLayout {
        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: nameLabel.visible ? nameLabel.top : parent.bottom
        anchors.leftMargin: 6
        anchors.rightMargin: 4
        spacing: 2
        LetterToggle { letter: head.track.code || ""; on: !!head.track.target; tip: qsTr("What is put in the sequence goes on this track, and the keys cut it"); Layout.preferredWidth: 34; onClicked: Editor.setTrack(head.track.id, "target", !head.track.target) }
        IconToggle { name: "lock"; size: 13; on: !!head.track.locked; onClicked: Editor.setTrack(head.track.id, "locked", !head.track.locked)
            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Lock the track") }
        IconToggle { name: "link"; size: 13; on: !!head.track.sync; onClicked: Editor.setTrack(head.track.id, "sync", !head.track.sync)
            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Moves along with inserts and ripple edits on other tracks") }
        Item { Layout.fillWidth: true }
        IconToggle { visible: !!head.track.video; name: "visible"; size: 14; on: !head.track.hidden; onClicked: Editor.setTrack(head.track.id, "hidden", !head.track.hidden)
            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Show the track") }
        LetterToggle { visible: !head.track.video; letter: "M"; on: !!head.track.mute; tone: Theme.live; tip: qsTr("Mute"); onClicked: Editor.setTrack(head.track.id, "mute", !head.track.mute) }
        LetterToggle { visible: !head.track.video; letter: "S"; on: !!head.track.solo; tone: Theme.warning; tip: qsTr("Solo"); onClicked: Editor.setTrack(head.track.id, "solo", !head.track.solo) }
    }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: head.menuRequested() }
    MouseArea {
        anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
        height: 5
        cursorShape: Qt.SizeVerCursor
        preventStealing: true
        property real from
        property real h
        onPressed: (mouse) => { from = mapToItem(null, 0, mouse.y).y; h = head.height }
        onPositionChanged: (mouse) => Editor.setTrack(head.track.id, "height", Math.round(Math.max(24, Math.min(300, h + mapToItem(null, 0, mouse.y).y - from))), true)
        onReleased: Editor.endStep()
    }
}
