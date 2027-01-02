import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The source monitor: a media item before it is in the sequence, with its in
 * and out. */
FocusScope {
    id: root
    signal channelsRequested()
    readonly property var item: Editor.source
    readonly property bool loaded: !!item.id
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            id: frame
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            clip: true
            Rectangle {
                id: picture
                anchors.centerIn: parent
                readonly property real aspect: root.item.aspect || 16 / 9
                width: Math.min(frame.width, frame.height * aspect)
                height: width / aspect
                color: "black"
                MonitorView { anchors.fill: parent; show: MonitorView.Source; visible: root.loaded && !!root.item.video }
                FluxIcon { visible: root.loaded && !root.item.video; anchors.centerIn: parent; name: "volume"; size: 48; color: Theme.muted }
                VisionLabel { visible: !root.loaded; anchors.centerIn: parent; width: parent.width - 30; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: Theme.muted; text: qsTr("Double-click a clip in the project to see it here.") }
            }
            Item { id: ghost }
            Drag.active: mouse.drag.active
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction
            Drag.mimeData: ({ "application/x-flux-media": root.item.id || "" })
            MouseArea { id: mouse; anchors.fill: parent; drag.target: root.loaded ? ghost : null; onPressed: root.forceActiveFocus(); onClicked: if (root.loaded) Editor.toggleSource() }
        }
        TimeBar {
            Layout.fillWidth: true
            enabled: root.loaded
            at: root.loaded ? Editor.sourceTime / root.item.seconds : 0
            from: root.loaded && root.item.in >= 0 ? root.item.in / root.item.seconds : -1
            to: root.loaded && root.item.out >= 0 ? root.item.out / root.item.seconds : -1
            onMoved: (at) => Editor.seekSource(at * root.item.seconds, true)
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Layout.topMargin: 0
            enabled: root.loaded
            opacity: root.loaded ? 1 : 0.5
            spacing: 0
            TimecodeField {
                Layout.preferredWidth: 104
                text: root.loaded ? Editor.sourceText : ""
                frameNow: () => Editor.sourceFrame()
                onDragStarted: if (Editor.sourcePlaying) Editor.stop()
                onScrubbed: (frame) => Editor.seekSourceFrame(frame, true)
                onTyped: (text) => Editor.goToSource(text)
            }
            Item { Layout.fillWidth: true }
            TransportButton { iconName: "mark-in"; tip: qsTr("Mark in"); keys: Commands.shown.markIn; onClicked: Editor.markSource("in") }
            TransportButton { iconName: "mark-out"; tip: qsTr("Mark out"); keys: Commands.shown.markOut; onClicked: Editor.markSource("out") }
            TransportButton { iconName: "previous"; tip: qsTr("A frame back"); keys: Commands.shown.back; onClicked: Editor.stepSource(-1) }
            TransportButton { iconName: Editor.sourcePlaying ? "pause" : "play"; tip: qsTr("Play"); keys: Commands.shown.play; onClicked: Editor.toggleSource() }
            TransportButton { iconName: "next"; tip: qsTr("A frame on"); keys: Commands.shown.on; onClicked: Editor.stepSource(1) }
            TransportButton { iconName: "insert"; tip: qsTr("Insert into the sequence"); keys: Commands.shown.insert; onClicked: Editor.putSource(true) }
            TransportButton { iconName: "overwrite"; tip: qsTr("Overwrite in the sequence"); keys: Commands.shown.overwrite; onClicked: Editor.putSource(false) }
            Item { Layout.fillWidth: true }
            TransportButton { iconName: "volume"; tip: qsTr("Audio channels…"); keys: Commands.shown.channels; enabled: !!root.item.audio; opacity: enabled ? 1 : 0.4; onClicked: root.channelsRequested() }
            VisionLabel { Layout.preferredWidth: 96; horizontalAlignment: Text.AlignRight; color: Theme.muted; font.pixelSize: Theme.smallFontSize; text: root.item.name || "" }
        }
    }
}
