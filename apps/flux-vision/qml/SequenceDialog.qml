import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A new sequence, or the open one's settings. */
FluxDialog {
    id: dialog
    property bool fresh: true
    property int w: 1920
    property int h: 1080
    property real fps: 25
    readonly property var sizes: [["1920 × 1080  (16:9)", 1920, 1080], ["3840 × 2160  (16:9)", 3840, 2160], ["1280 × 720  (16:9)", 1280, 720],
        ["1080 × 1920  (9:16)", 1080, 1920], ["1080 × 1350  (4:5)", 1080, 1350], ["1080 × 1080  (1:1)", 1080, 1080]]
    readonly property var rates: [23.976, 24, 25, 29.97, 30, 48, 50, 59.94, 60]
    readonly property int preset: sizes.findIndex(s => s[1] === w && s[2] === h)
    title: fresh ? qsTr("New sequence") : qsTr("Sequence settings")
    acceptText: fresh ? qsTr("Create") : qsTr("Save")
    acceptEnabled: nameField.text.trim() !== ""
    width: 440
    function show(isNew) {
        fresh = isNew
        const s = Editor.sequence
        w = s.width || 1920; h = s.height || 1080; fps = Number((s.fps || 25).toFixed(3))
        nameField.text = isNew ? qsTr("Sequence %1").arg(Editor.sequences.length + 1) : s.name
        open()
        nameField.forceActiveFocus(); nameField.selectAll()
    }
    onAccepted: fresh ? Editor.newSequence(nameField.text.trim(), w, h, fps, videoTracks.value, audioTracks.value) : Editor.setSequence(nameField.text.trim(), w, h, fps)
    contentItem: ColumnLayout {
        spacing: 10
        SettingRow { label: qsTr("Name"); FormField { id: nameField; Layout.fillWidth: true; onAccepted: dialog.accept() } }
        SettingRow {
            label: qsTr("Picture")
            FormChoice {
                Layout.fillWidth: true
                iconName: "source-display"
                model: dialog.sizes.map(s => s[0]).concat([qsTr("Other")])
                currentIndex: dialog.preset >= 0 ? dialog.preset : dialog.sizes.length
                onActivated: (i) => { if (i < dialog.sizes.length) { dialog.w = dialog.sizes[i][1]; dialog.h = dialog.sizes[i][2] } }
            }
        }
        SettingRow {
            label: qsTr("Size")
            FormNumberBox { value: dialog.w; from: 16; to: 8192; onCommitted: (v) => dialog.w = Math.round(v / 2) * 2 }
            VisionLabel { text: "×" }
            FormNumberBox { value: dialog.h; from: 16; to: 8192; onCommitted: (v) => dialog.h = Math.round(v / 2) * 2 }
            Item { Layout.fillWidth: true }
        }
        SettingRow {
            label: qsTr("Frames a second")
            FormChoice {
                Layout.preferredWidth: 130
                iconName: "clock"
                model: dialog.rates.map(r => String(r))
                currentIndex: dialog.rates.reduce((best, r, i) => Math.abs(r - dialog.fps) < Math.abs(dialog.rates[best] - dialog.fps) ? i : best, 0)
                onActivated: (i) => dialog.fps = dialog.rates[i]
            }
            Item { Layout.fillWidth: true }
        }
        SettingRow {
            visible: dialog.fresh
            label: qsTr("Tracks")
            VisionLabel { text: qsTr("Video") }
            FormNumberBox { id: videoTracks; implicitWidth: 60; value: 3; from: 1; to: 30; onCommitted: (v) => value = v }
            VisionLabel { text: qsTr("Audio") }
            FormNumberBox { id: audioTracks; implicitWidth: 60; value: 3; from: 1; to: 30; onCommitted: (v) => value = v }
            Item { Layout.fillWidth: true }
        }
    }
}
