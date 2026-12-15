import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A 16:9 monitor with its label; the picture comes from the GPU. */
Item {
    id: root
    property string label
    property bool onAir: false
    property int pattern: 0
    property real time: 0
    readonly property alias gpuFrameMs: video.gpuFrameMs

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
                text: "1920×1080 · 60 fps"
                color: Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Rectangle {
                id: frame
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
                    pattern: root.pattern
                    time: root.time
                }
            }
        }
    }
}
