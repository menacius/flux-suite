import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The monitoring devices (the audio mixer's headphones button, and Settings →
 * Audio): a name and a playback device each. The first is the main one, where
 * the master and the preview are monitored. */
/* A Column, not a layout, here and around Settings' lists: a layout that is
 * hidden while a Repeater in it is refilled (a profile or collection switch)
 * keeps the old delegates and crashes when it is next shown (Qt 6.8). */
Column {
    id: list
    spacing: 6

    property var devices: []
    function read() { devices = OutputController.audioDevices("desktop") }
    Component.onCompleted: read()
    onVisibleChanged: if (visible) read()

    Repeater {
        model: OutputController.monitors
        delegate: RowLayout {
            id: row
            required property var modelData
            required property int index
            width: list.width
            spacing: 6
            FluxIcon { name: "headphones"; size: 14; color: row.index === 0 ? Theme.accentText : Theme.muted }
            FormField {
                Layout.preferredWidth: 110
                text: row.modelData.name
                onEditingFinished: OutputController.renameMonitor(row.modelData.id, text)
            }
            FormChoice { iconName: "headphones";
                Layout.fillWidth: true
                model: list.devices
                textRole: "name"
                currentIndex: list.devices.findIndex(d => d.id === row.modelData.device)
                displayText: currentIndex >= 0 && list.devices[currentIndex] ? list.devices[currentIndex].name
                                                                             : qsTr("Device not found")
                onPressedChanged: if (pressed) list.read()
                onActivated: (i) => OutputController.setMonitorOutput(row.modelData.id, list.devices[i].id)
            }
            FluxButton {
                iconName: "remove"; compact: true; tone: "transparent"
                enabled: OutputController.monitors.length > 1
                opacity: enabled ? 1 : 0.3
                ToolTip.visible: hovered; ToolTip.text: qsTr("Remove this device")
                onClicked: OutputController.removeMonitor(row.modelData.id)
            }
        }
    }
    FluxButton {
        compact: true; iconName: "add"; text: qsTr("Add monitoring device")
        visible: OutputController.monitors.length < 4
        onClicked: OutputController.addMonitor()
    }
}
