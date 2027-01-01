import QtQuick
import QtQuick.Layouts

/* How fast the chosen clips play. */
FluxDialog {
    id: dialog
    title: qsTr("Speed and duration")
    property real percent: 100
    property bool reverse: false
    property bool pitch: true
    property bool ripple: false
    function show() {
        if (!Editor.clip.id || Editor.clip.transition) return
        percent = Editor.clip.speed; reverse = Editor.clip.reverse; pitch = Editor.clip.keepPitch
        open()
    }
    onAccepted: Editor.setSpeed(percent, reverse, pitch, ripple)
    contentItem: ColumnLayout {
        spacing: 12
        SettingRow {
            label: qsTr("Speed")
            FormNumberBox { value: dialog.percent; from: 1; to: 10000; decimals: 1; onCommitted: (v) => dialog.percent = v }
            VisionLabel { text: "%" }
            Item { Layout.fillWidth: true }
        }
        SettingRow {
            label: qsTr("Duration")
            VisionLabel { Layout.fillWidth: true; font.family: Theme.monoFamily; text: Editor.clip.start !== undefined ? Editor.timecodeOf(Math.round((Editor.clip.end - Editor.clip.start) * Editor.clip.speed / dialog.percent)) : "" }
        }
        FluxSwitch { text: qsTr("Backwards"); checked: dialog.reverse; onToggled: (on) => dialog.reverse = on }
        FluxSwitch { text: qsTr("Keep the voice's pitch"); checked: dialog.pitch; onToggled: (on) => dialog.pitch = on }
        FluxSwitch { text: qsTr("Move the clips after it"); checked: dialog.ripple; onToggled: (on) => dialog.ripple = on }
    }
}
