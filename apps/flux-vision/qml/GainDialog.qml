import QtQuick
import QtQuick.Layouts

/* The level of the chosen clips, by hand or by measure. */
FluxDialog {
    id: dialog
    title: qsTr("Gain")
    property string how: "add"
    property var amounts: ({ add: 0, peak: -1, loudness: -23 })
    width: 440
    onAboutToShow: { const next = Object.assign({}, amounts); next.add = 0; amounts = next }
    onAccepted: Editor.setGain(how, amounts[how])
    contentItem: ColumnLayout {
        spacing: 12
        SettingChoice {
            Layout.fillWidth: true
            iconName: "volume"
            value: dialog.how
            options: [{ id: "add", label: qsTr("Louder or quieter by") }, { id: "peak", label: qsTr("Each clip's highest peak to") }, { id: "loudness", label: qsTr("Each clip's loudness to") }]
            onChosen: (id) => dialog.how = id
        }
        SettingRow {
            label: qsTr("Level")
            FormNumberBox { value: dialog.amounts[dialog.how]; from: dialog.how === "add" ? -60 : -60; to: dialog.how === "add" ? 60 : 0; decimals: 1
                onCommitted: (v) => { const next = Object.assign({}, dialog.amounts); next[dialog.how] = v; dialog.amounts = next } }
            VisionLabel { text: dialog.how === "loudness" ? "LUFS" : dialog.how === "peak" ? "dBFS" : "dB" }
            Item { Layout.fillWidth: true }
        }
        Row {
            visible: dialog.how === "loudness"
            spacing: 6
            Repeater {
                model: [{ v: -23, name: qsTr("Television") }, { v: -16, name: qsTr("Podcast") }, { v: -14, name: qsTr("YouTube") }]
                delegate: FluxButton { required property var modelData; compact: true; text: modelData.name + "  " + modelData.v; onClicked: { const next = Object.assign({}, dialog.amounts); next.loudness = modelData.v; dialog.amounts = next } }
            }
        }
        VisionLabel { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.muted; text: qsTr("It moves the clips' volume, up to +15 dB, keyframes too.") }
    }
}
