import QtQuick
import QtQuick.Layouts

/* Several recordings of the same as one clip with cameras. */
FluxDialog {
    id: dialog
    property var media: []
    title: qsTr("Multicam clip")
    acceptText: qsTr("Create")
    width: 460
    function show(list) { media = list; nameField.text = qsTr("Multicam"); open(); nameField.forceActiveFocus(); nameField.selectAll() }
    onAccepted: Editor.makeMulticam(media, how.value, nameField.text.trim() || qsTr("Multicam"), sequence.checked)
    contentItem: ColumnLayout {
        spacing: 12
        SettingRow { label: qsTr("Name"); FormField { id: nameField; Layout.fillWidth: true; onAccepted: dialog.accept() } }
        SettingRow {
            label: qsTr("Synchronise by")
            SettingChoice {
                id: how
                Layout.fillWidth: true
                iconName: "audio-tone"
                value: "audio"
                options: [{ id: "audio", label: qsTr("Their sound") }, { id: "timecode", label: qsTr("Their timecode") }, { id: "in", label: qsTr("Their in points") }, { id: "start", label: qsTr("Their start") }]
                onChosen: (id) => value = id
            }
        }
        FluxSwitch { id: sequence; text: qsTr("And a sequence with it"); checked: true; onToggled: (on) => checked = on }
        FormHint { Layout.fillWidth: true; text: qsTr("%n recording(s). Cameras follow the order of their names.", "", dialog.media.length) }
    }
}
