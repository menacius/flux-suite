import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A monitor showing one of the engine's outputs, in the viewed canvas's shape. */
Item {
    id: root
    property string label
    property string sceneName
    property bool onAir: false
    property alias output: video.output
    readonly property alias gpuFrameMs: video.gpuFrameMs
    readonly property alias sharedDevice: video.sharedDevice

    /* The monitor of the scene being edited: its sources are moved and sized
     * on it (PreviewEditor). */
    property bool editable: false
    property var sources

    signal projectorRequested()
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
                text: root.sceneName !== "" ? root.label + ":" : root.label
                color: root.onAir ? Theme.bright : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.letterSpacing: 0.8
                font.capitalization: Font.AllUppercase
            }
            Text {
                Layout.fillWidth: true
                text: root.sceneName
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                text: EngineController.canvasLabel
                color: Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton {
                iconName: "maximize"; compact: true; tone: "transparent"; textColor: Theme.muted
                ToolTip.visible: hovered; ToolTip.text: qsTr("Screen projector")
                onClicked: root.projectorRequested()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Rectangle {
                readonly property real aspect: EngineController.canvasAspect > 0 ? EngineController.canvasAspect : 16 / 9
                readonly property real fit: Math.min(parent.width / aspect, parent.height)
                width: fit * aspect
                height: fit
                anchors.centerIn: parent
                color: "black"
                border.width: 2
                border.color: root.onAir ? Theme.live : Theme.border

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: root.projectorRequested()
                }
                VideoMonitorItem {
                    id: video
                    anchors.fill: parent
                    anchors.margins: 2
                }
                PreviewEditor {
                    id: previewEditor
                    anchors.fill: video
                    visible: root.editable
                    sources: root.sources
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

        /* Under the picture, for the chosen source. Its room is always there,
         * so that the picture does not move when one is chosen. */
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            Row {
                anchors.centerIn: parent
                spacing: 4
                visible: root.editable && previewEditor.hasSelection
                FluxButton {
                    compact: true; iconName: "magnet"; text: qsTr("Snapping")
                    checked: previewEditor.snapping
                    ToolTip.visible: hovered; ToolTip.delay: 500
                    ToolTip.text: qsTr("Catch on the edges and the middles of the canvas (Ctrl: not this time)")
                    onClicked: AppSettings.setValue("previewSnap", !previewEditor.snapping)
                }
                FluxButton {
                    compact: true; iconName: "maximize"; text: qsTr("Fill screen")
                    ToolTip.visible: hovered; ToolTip.delay: 500
                    ToolTip.text: qsTr("Cover the whole canvas, keeping the shape")
                    onClicked: EngineController.transformSelected("fill")
                }
                FluxButton {
                    compact: true; iconName: "fit"; text: qsTr("Fit screen")
                    ToolTip.visible: hovered; ToolTip.delay: 500
                    ToolTip.text: qsTr("All of it inside the canvas, keeping the shape")
                    onClicked: EngineController.transformSelected("fit")
                }
                FluxButton {
                    compact: true; iconName: "lock"; text: qsTr("Lock aspect")
                    checked: previewEditor.lockAspect
                    ToolTip.visible: hovered; ToolTip.delay: 500
                    ToolTip.text: qsTr("Keep the shape while sizing (Shift: the other way)")
                    onClicked: AppSettings.setValue("previewAspectLock", !previewEditor.lockAspect)
                }
                FluxButton {
                    compact: true; iconName: "restart"; text: qsTr("Reset")
                    ToolTip.visible: hovered; ToolTip.delay: 500
                    ToolTip.text: qsTr("The source's own size, at the top left, without crop or rotation")
                    onClicked: EngineController.transformSelected("reset")
                }
            }
        }
    }
}
