import QtQuick
import QtQuick.Layouts

/* Takes the silent parts out of the sequence. */
FluxDialog {
    id: dialog
    title: qsTr("Remove silence")
    acceptText: qsTr("Remove")
    property real least: 0.6
    property real margin: 0.15
    property bool own: false
    property real below: -40
    property bool chosen: false
    width: 440
    onAboutToShow: chosen = Editor.selectedCount > 0
    onAccepted: Editor.removeSilence({ least: least, margin: margin, below: own ? below : 0, selected: chosen })
    contentItem: ColumnLayout {
        spacing: 12
        SettingRow { label: qsTr("Longer than"); FormNumberBox { value: dialog.least; from: 0.1; to: 60; decimals: 2; onCommitted: (v) => dialog.least = v } VisionLabel { text: qsTr("seconds") } Item { Layout.fillWidth: true } }
        SettingRow { label: qsTr("Leave around"); FormNumberBox { value: dialog.margin; from: 0; to: 5; decimals: 2; onCommitted: (v) => dialog.margin = v } VisionLabel { text: qsTr("seconds") } Item { Layout.fillWidth: true } }
        FluxSwitch { text: qsTr("My own level for silence"); hint: qsTr("Otherwise it is found from the recording's noise."); checked: dialog.own; onToggled: (on) => dialog.own = on }
        SettingRow { visible: dialog.own; label: qsTr("Below"); FormNumberBox { value: dialog.below; from: -90; to: -5; decimals: 0; onCommitted: (v) => dialog.below = v } VisionLabel { text: "dB" } Item { Layout.fillWidth: true } }
        FluxSwitch { enabled: Editor.selectedCount > 0; opacity: enabled ? 1 : 0.5; text: qsTr("Only in the chosen clips"); checked: dialog.chosen; onToggled: (on) => dialog.chosen = on }
    }
}
