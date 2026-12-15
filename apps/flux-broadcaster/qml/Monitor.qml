import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A 16:9 monitor showing one of the engine's outputs. */
Item {
    id: root
    property string label
    property bool onAir: false
    property alias output: video.output
    readonly property alias gpuFrameMs: video.gpuFrameMs
    readonly property alias sharedDevice: video.sharedDevice

    function refresh() { video.update() }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Rectangle {
                width: 8; height: 8; radius: 4
                color: root.onAir ? Theme.live : Theme.disabled
            }
            Text {
                text: root.label
                color: root.onAir ? Theme.bright : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.letterSpacing: 0.8
                font.capitalization: Font.AllUppercase
            }
            Item { Layout.fillWidth: true }
            Text {
                text: EngineController.canvasLabel
                color: Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Rectangle {
                readonly property real fit: Math.min(parent.width / 16, parent.height / 9)
                width: fit * 16
                height: fit * 9
                anchors.centerIn: parent
                color: "black"
                border.width: 2
                border.color: root.onAir ? Theme.live : Theme.border

                VideoMonitorItem {
                    id: video
                    anchors.fill: parent
                    anchors.margins: 2
                }
                Text {
                    visible: !video.sharedDevice
                    anchors.centerIn: parent
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("The interface is not running on the engine's Direct3D 12 device, so the picture cannot be shown.")
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
        }
    }
}
