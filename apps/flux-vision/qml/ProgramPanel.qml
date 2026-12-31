import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The program monitor: the sequence at the playhead; with a multicam clip
 * there, its cameras beside it. */
FocusScope {
    id: root
    property bool handles: true
    property bool guides: false
    readonly property var sequence: Editor.sequence
    readonly property real length: Math.max(1, sequence.length || 1)
    signal autoCamerasRequested()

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
                                Label { id: name; anchors.centerIn: parent; width: Math.min(implicitWidth, parent.width - 8); color: "white"; font.pixelSize: Theme.smallFontSize; text: (cell.index + 1) + "  " + (cameras.info.angles ? cameras.info.angles[cell.index] : "") }
                            }
                            HoverHandler { id: cellHover }
                            TapHandler { onTapped: Editor.switchAngle(cell.index) }
                        }
                    }
                }
                Label {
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
            FormField {
                id: timeField
                Layout.preferredWidth: 104
                implicitHeight: 26
                text: Editor.positionText
                color: Theme.accentBright
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSize + 1
                background: Rectangle { color: timeField.activeFocus ? Theme.input : "transparent"; border.color: timeField.activeFocus ? Theme.accent : "transparent"; radius: Theme.r(4) }
                onActiveFocusChanged: if (activeFocus) selectAll()
                onAccepted: { Editor.goTo(text); focus = false }
                onEditingFinished: text = Qt.binding(() => Editor.positionText)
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
            Item { Layout.fillWidth: true }
            TransportButton { iconName: "mark-in"; tip: qsTr("Mark in"); keys: "I"; onClicked: Editor.mark("in") }
            TransportButton { iconName: "mark-out"; tip: qsTr("Mark out"); keys: "O"; onClicked: Editor.mark("out") }
            TransportButton { iconName: "to-start"; tip: qsTr("Previous cut"); keys: "↑"; onClicked: Editor.goEdit(-1) }
            TransportButton { iconName: "previous"; tip: qsTr("A frame back"); keys: "←"; onClicked: Editor.step(-1) }
            TransportButton { iconName: Editor.playing ? "pause" : "play"; tip: qsTr("Play"); keys: qsTr("Space"); onClicked: Editor.togglePlay() }
            TransportButton { iconName: "next"; tip: qsTr("A frame on"); keys: "→"; onClicked: Editor.step(1) }
            TransportButton { iconName: "to-end"; tip: qsTr("Next cut"); keys: "↓"; onClicked: Editor.goEdit(1) }
            TransportButton { iconName: "repeat"; tip: qsTr("Play again and again"); checked: Editor.loop; onClicked: { Editor.loop = !Editor.loop } }
            Item { Layout.fillWidth: true }
            IconButton { iconName: "multiview"; tip: qsTr("Cameras of the multicam clip"); keys: "Shift+0"; checked: Editor.multicamView; onClicked: Editor.multicamView = !Editor.multicamView }
            IconButton { iconName: "arrows-shuffle"; tip: qsTr("Automatic cameras…"); onClicked: root.autoCamerasRequested() }
            IconButton { iconName: "fit"; tip: qsTr("Handles on the chosen clip"); checked: root.handles; onClicked: root.handles = !root.handles }
            IconButton { iconName: "stretch"; tip: qsTr("Safe areas"); checked: root.guides; onClicked: root.guides = !root.guides }
            IconButton { id: photo; iconName: "photo"; tip: qsTr("Save this picture…"); keys: "Ctrl+Shift+E"; onClicked: root.saveFrameRequested() }
            Text { Layout.preferredWidth: 90; horizontalAlignment: Text.AlignRight; text: root.sequence.lengthText || ""; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.fontSize }
        }
    }
    signal saveFrameRequested()
}
