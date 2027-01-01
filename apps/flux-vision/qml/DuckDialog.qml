import QtQuick
import QtQuick.Layouts

/* The chosen music goes lower while somebody speaks on the other tracks. */
FluxDialog {
    id: dialog
    title: qsTr("Lower the music under speech")
    property var o: ({ by: 12, threshold: -38, fade: 0.4, hold: 0.8 })
    width: 440
    function set(key, v) { const next = Object.assign({}, o); next[key] = v; o = next }
    onAccepted: Editor.duck(o)
    contentItem: ColumnLayout {
        spacing: 12
        VisionLabel { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.muted; text: qsTr("Choose the music in the timeline. It gets keyframes you can change after; its own are replaced.") }
        SettingRow { label: qsTr("Lower by"); FormNumberBox { value: dialog.o.by; from: 1; to: 60; decimals: 1; onCommitted: (v) => dialog.set("by", v) } VisionLabel { text: "dB" } Item { Layout.fillWidth: true } }
        SettingRow { label: qsTr("Speech is above"); FormNumberBox { value: dialog.o.threshold; from: -80; to: -5; decimals: 0; onCommitted: (v) => dialog.set("threshold", v) } VisionLabel { text: "dB" } Item { Layout.fillWidth: true } }
        SettingRow { label: qsTr("Fade"); FormNumberBox { value: dialog.o.fade; from: 0.05; to: 5; decimals: 2; onCommitted: (v) => dialog.set("fade", v) } VisionLabel { text: qsTr("seconds") } Item { Layout.fillWidth: true } }
        SettingRow { label: qsTr("Pauses shorter than"); FormNumberBox { value: dialog.o.hold; from: 0.1; to: 20; decimals: 2; onCommitted: (v) => dialog.set("hold", v) } VisionLabel { text: qsTr("seconds") } Item { Layout.fillWidth: true } }
    }
}
