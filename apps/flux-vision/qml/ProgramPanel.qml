import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The program monitor: the sequence at the playhead; with a multicam clip
 * there, its cameras beside it. */
FocusScope {
    id: root
    property bool handles: true
    property bool guides: false
    property bool compare: false // with the picture that was kept
    property real wipe: 0.5
    readonly property var sequence: Editor.sequence
    readonly property real length: Math.max(1, sequence.length || 1)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            spacing: 6
            Item {
                id: cameras
                visible: Editor.multicamView
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                readonly property var info: Editor.multicam
                readonly property int count: info.angles ? info.angles.length : 0
                readonly property int columns: info.columns || 1
                readonly property int rows: Math.max(1, Math.ceil(count / columns))
                Rectangle {
                    id: grid
                    anchors.centerIn: parent
                    readonly property real aspect: cameras.columns * 16 / (cameras.rows * 9)
                    width: Math.min(cameras.width, cameras.height * aspect)
                    height: width / aspect
                    color: "black"
                    visible: cameras.count > 0
                    MonitorView { anchors.fill: parent; show: MonitorView.Cameras }
                    Repeater {
                        model: cameras.count
                        delegate: Rectangle {
                            id: cell
                            required property int index
                            readonly property bool on: cameras.info.angle === index
                            width: grid.width / cameras.columns
                            height: grid.height / cameras.rows
                            x: (index % cameras.columns) * width
                            y: Math.floor(index / cameras.columns) * height
                            color: "transparent"
                            border.width: on ? 3 : 1
                            border.color: on ? (Editor.playing ? Theme.live : Theme.warning) : cellHover.hovered ? Theme.accentBright : "#60000000"
                            Rectangle {
                                x: 6; anchors.bottom: parent.bottom; anchors.bottomMargin: 6
                                width: Math.min(name.implicitWidth + 12, parent.width - 12); height: 18; radius: Theme.r(3); color: "#a0000000"
                                VisionLabel { id: name; anchors.centerIn: parent; width: Math.min(implicitWidth, parent.width - 8); color: "white"; font.pixelSize: Theme.smallFontSize; text: (cell.index + 1) + "  " + (cameras.info.angles ? cameras.info.angles[cell.index] : "") }
                            }
                            HoverHandler { id: cellHover }
                            TapHandler { onTapped: Editor.switchAngle(cell.index) }
                        }
                    }
                }
                VisionLabel {
                    visible: cameras.count === 0
                    anchors.centerIn: parent
                    width: parent.width - 30
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    text: qsTr("Put the playhead on a multicam clip. Choose several recordings in the project and right-click them to make one.")
                }
            }
            Item {
                id: frame
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                clip: true
                Rectangle {
                    id: picture
                    anchors.centerIn: parent
                    readonly property real aspect: (root.sequence.width || 16) / (root.sequence.height || 9)
                    /* A little room around it for the handles. */
                    width: Math.min(frame.width - 4, (frame.height - 4) * aspect)
                    height: width / aspect
                    color: "black"
                    MonitorView { anchors.fill: parent; show: MonitorView.Program }
                    Item {
                        visible: root.compare && Editor.hasReference
                        width: Math.round(parent.width * root.wipe)
                        height: parent.height
                        clip: true
                        ReferenceView { width: picture.width; height: picture.height }
                        Rectangle { x: 8; y: 8; width: kept.implicitWidth + 12; height: 18; radius: Theme.r(3); color: "#a0000000"; VisionLabel { id: kept; anchors.centerIn: parent; color: "white"; font.pixelSize: Theme.smallFontSize; text: qsTr("Kept") } }
                    }
                    Item {
                        visible: root.guides
                        anchors.fill: parent
                        Rectangle { anchors.fill: parent; anchors.margins: parent.width * 0.05; anchors.topMargin: parent.height * 0.05; anchors.bottomMargin: parent.height * 0.05; color: "transparent"; border.color: "#a0ffffff" }
                        Rectangle { anchors.fill: parent; anchors.leftMargin: parent.width * 0.1; anchors.rightMargin: parent.width * 0.1; anchors.topMargin: parent.height * 0.1; anchors.bottomMargin: parent.height * 0.1; color: "transparent"; border.color: "#60ffffff" }
                        Rectangle { anchors.centerIn: parent; width: 21; height: 1; color: "#a0ffffff" }
                        Rectangle { anchors.centerIn: parent; width: 1; height: 21; color: "#a0ffffff" }
                    }
                }
                MouseArea { anchors.fill: parent; onPressed: root.forceActiveFocus() }
                ClipHandles { visible: root.handles; x: picture.x; y: picture.y; width: picture.width; height: picture.height }
                Rectangle {
                    visible: root.compare && Editor.hasReference
                    x: picture.x + Math.round(picture.width * root.wipe) - 1
                    y: picture.y
                    width: 2; height: picture.height
                    color: Theme.accentBright
                    Rectangle { anchors.centerIn: parent; width: 14; height: 30; radius: Theme.r(4); color: Theme.accent; border.color: Theme.bright }
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -8
                        cursorShape: Qt.SizeHorCursor
                        preventStealing: true
                        onPositionChanged: (mouse) => root.wipe = Math.max(0, Math.min(1, (mapToItem(frame, mouse.x, 0).x - picture.x) / picture.width))
                    }
                }
            }
        }
        TimeBar {
            Layout.fillWidth: true
            at: Editor.position / root.length
            from: root.sequence.in >= 0 ? root.sequence.in / root.length : -1
            to: root.sequence.out >= 0 ? root.sequence.out / root.length : -1
            onMoved: (at) => Editor.seek(Math.round(at * root.length), true)
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Layout.topMargin: 0
            spacing: 0
            TimecodeField {
                Layout.preferredWidth: 104
                text: Editor.positionText
                frameNow: () => Editor.position
                onDragStarted: if (Editor.playing) Editor.stop()
                onScrubbed: (frame) => Editor.seek(frame, true)
                onTyped: (text) => Editor.goTo(text)
            }
            FormChoice {
                Layout.preferredWidth: 88
                implicitHeight: 26
                iconName: "source-display"
                model: [qsTr("Full"), "1/2", "1/4", "1/8"]
                currentIndex: [1, 2, 4, 8].indexOf(Editor.previewQuality)
                onActivated: (i) => Editor.previewQuality = [1, 2, 4, 8][i]
                ToolTip.visible: hovered && !popup.visible
                ToolTip.delay: 600
                ToolTip.text: qsTr("The preview's resolution. The export is always full.")
            }
            Rectangle {
                visible: Editor.recording
                Layout.preferredWidth: 78; Layout.preferredHeight: 22
                radius: Theme.r(4)
                color: Theme.input
                clip: true
                property real level: 0
                id: voice
                Timer { running: Editor.recording; interval: 60; repeat: true; onTriggered: voice.level = Editor.recordLevel() }
                Rectangle { height: parent.height; width: parent.width * Math.pow(voice.level, 0.4); color: Theme.live; opacity: 0.55 }
                VisionLabel { anchors.centerIn: parent; text: qsTr("Recording"); color: Theme.bright; font.pixelSize: Theme.smallFontSize }
                TapHandler { onTapped: Editor.record() }
            }
            Item { Layout.fillWidth: true }
            TransportButton { iconName: "mark-in"; tip: qsTr("Mark in"); keys: Commands.shown.markIn; onClicked: Editor.mark("in") }
            TransportButton { iconName: "mark-out"; tip: qsTr("Mark out"); keys: Commands.shown.markOut; onClicked: Editor.mark("out") }
            TransportButton { iconName: "to-start"; tip: qsTr("Previous cut"); keys: Commands.shown.previousCut; onClicked: Editor.goEdit(-1) }
            TransportButton { iconName: "previous"; tip: qsTr("A frame back"); keys: Commands.shown.back; onClicked: Editor.step(-1) }
            TransportButton { iconName: Editor.playing ? "pause" : "play"; tip: qsTr("Play"); keys: Commands.shown.play; onClicked: Editor.togglePlay() }
            TransportButton { iconName: "next"; tip: qsTr("A frame on"); keys: Commands.shown.on; onClicked: Editor.step(1) }
            TransportButton { iconName: "to-end"; tip: qsTr("Next cut"); keys: Commands.shown.nextCut; onClicked: Editor.goEdit(1) }
            TransportButton { iconName: "repeat"; tip: qsTr("Play again and again"); checked: Editor.loop; onClicked: { Editor.loop = !Editor.loop } }
            Item { Layout.fillWidth: true }
            Text { Layout.preferredWidth: 90; horizontalAlignment: Text.AlignRight; text: root.sequence.lengthText || ""; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.fontSize }
        }
    }
}
