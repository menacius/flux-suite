import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* Choose a kind of audio input, then the device. */
Popup {
    id: popup
    width: 300
    height: Math.min(contentColumn.implicitHeight + 16, 420)
    padding: 8
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string kind: ""
    property var devices: []

    onAboutToShow: { kind = ""; devices = [] }

    background: Rectangle {
        color: Theme.raised
        radius: Theme.radius
        border.color: Theme.borderStrong
    }

    contentItem: Flickable {
        contentHeight: contentColumn.implicitHeight
        clip: true
        Column {
            id: contentColumn
            width: parent.width
            spacing: 2

            Text {
                text: popup.kind === "" ? qsTr("Add audio") : popup.kind === "desktop" ? qsTr("Choose an output device") : qsTr("Choose an input device")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.capitalization: Font.AllUppercase
                leftPadding: 8
                topPadding: 4
                bottomPadding: 4
            }
            Repeater {
                model: popup.kind === "" ? [
                    { k: "desktop", icon: "audio-desktop", label: qsTr("Desktop audio (what you hear)") },
                    { k: "input", icon: "audio-input", label: qsTr("Microphone / line in") },
                    { k: "tone", icon: "audio-tone", label: qsTr("Test tone (sync beep)") },
                    { k: "titles", icon: "source-title", label: qsTr("Flux Motion titles") }
                ] : []
                delegate: SelectableRow {
                    required property var modelData
                    width: contentColumn.width
                    iconName: modelData.icon
                    label: modelData.label
                    onClicked: {
                        if (modelData.k === "tone" || modelData.k === "titles") {
                            OutputController.addAudioChannel(modelData.k, "", "")
                            popup.close()
                        } else {
                            popup.kind = modelData.k
                            popup.devices = OutputController.audioDevices(modelData.k)
                        }
                    }
                }
            }
            Repeater {
                model: popup.devices
                delegate: SelectableRow {
                    required property var modelData
                    width: contentColumn.width
                    iconName: popup.kind === "desktop" ? "audio-desktop" : "audio-input"
                    label: modelData.name
                    onClicked: {
                        OutputController.addAudioChannel(popup.kind, modelData.id, modelData.id === "" ? "" : modelData.name)
                        popup.close()
                    }
                }
            }
            FluxButton {
                visible: popup.kind !== ""
                text: qsTr("Back")
                compact: true
                tone: "transparent"
                onClicked: { popup.kind = ""; popup.devices = [] }
            }
        }
    }
}
