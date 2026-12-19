import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Audio monitoring, from the mixer's headphones button: the playback device
 * monitored channels play on, and each channel's mode, as OBS's advanced
 * audio properties have it: off, monitor only (not in the outputs), or
 * monitor and output; and the master and preview mixes. All part of the
 * profile. */
Popup {
    id: popup
    width: 360
    padding: 6
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }

    property var devices: []
    onAboutToShow: devices = OutputController.audioDevices("desktop")

    readonly property var modes: [
        { id: "off", label: qsTr("Off") },
        { id: "only", label: qsTr("Monitor only") },
        { id: "both", label: qsTr("Monitor and output") }
    ]

    component Heading: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.Bold
        font.capitalization: Font.AllUppercase
        leftPadding: 8
        topPadding: 6
        bottomPadding: 4
    }

    contentItem: Column {
        spacing: 0
        Heading { text: qsTr("Monitoring device") }
        Repeater {
            model: popup.devices
            delegate: SelectableRow {
                required property var modelData
                width: popup.width - 12
                height: 30
                iconName: modelData.id === OutputController.monitorDevice ? "check" : "headphones"
                label: modelData.name
                selected: modelData.id === OutputController.monitorDevice
                onClicked: OutputController.setMonitorDevice(modelData.id)
            }
        }
        Text {
            width: popup.width - 12
            leftPadding: 8
            topPadding: 2
            bottomPadding: 4
            text: OutputController.monitorStatus === "" ? qsTr("Nothing is monitored.")
                                                        : OutputController.monitorStatus
            color: OutputController.monitorStatus === "" || OutputController.monitorStatus === "Monitoring"
                   ? Theme.muted : Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        Rectangle { width: popup.width - 12; height: 1; color: Theme.border }
        Heading { text: qsTr("Mixes") }
        FluxSwitch {
            width: popup.width - 28
            x: 8
            text: qsTr("Master")
            hint: qsTr("Every channel, as the outputs hear them")
            checked: OutputController.monitorMaster
            onToggled: (on) => OutputController.monitorMaster = on
        }
        Item { width: 1; height: 6 }
        FluxSwitch {
            width: popup.width - 28
            x: 8
            text: qsTr("Preview")
            hint: EngineController.studioMode ? qsTr("The sound of the preview scene, before it goes on air")
                                              : qsTr("The sound of the preview scene (studio mode)")
            checked: OutputController.monitorPreview
            onToggled: (on) => OutputController.monitorPreview = on
        }
        Item { width: 1; height: 6 }
        Rectangle { width: popup.width - 12; height: 1; color: Theme.border }
        Heading { text: qsTr("Channels") }
        Repeater {
            model: OutputController.channels
            delegate: Item {
                id: channelRow
                required property var modelData
                width: popup.width - 12
                height: modelData.monitorFeedback && modelData.monitor !== "off" ? 52 : 34
                RowLayout {
                    id: channelLine
                    width: parent.width
                    height: 34
                    spacing: 6
                    Text {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        text: channelRow.modelData.name
                        color: Theme.text
                        elide: Text.ElideRight
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                    }
                    /* The three modes side by side. */
                    Row {
                        Layout.rightMargin: 2
                        spacing: 0
                        Repeater {
                            model: popup.modes
                            delegate: Rectangle {
                                id: modeButton
                                required property var modelData
                                required property int index
                                readonly property bool chosen: (channelRow.modelData.monitor || "off") === modelData.id
                                width: modeText.implicitWidth + 14
                                height: 24
                                color: chosen ? Theme.selection : modeHover.hovered ? Theme.hover : Theme.input
                                border.color: chosen ? Theme.accent : Theme.border
                                radius: 3
                                HoverHandler { id: modeHover }
                                TapHandler { onTapped: OutputController.setChannelMonitor(channelRow.modelData.id, modeButton.modelData.id) }
                                Text {
                                    id: modeText
                                    anchors.centerIn: parent
                                    text: modeButton.modelData.label
                                    color: modeButton.chosen ? Theme.bright : Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                            }
                        }
                    }
                }
                Text {
                    visible: channelRow.modelData.monitorFeedback && channelRow.modelData.monitor !== "off"
                    anchors.top: channelLine.bottom
                    width: parent.width
                    leftPadding: 8
                    elide: Text.ElideRight
                    text: qsTr("Not heard: it is captured from the monitoring device itself")
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
        }
    }
}
