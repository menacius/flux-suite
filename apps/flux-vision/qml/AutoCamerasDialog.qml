import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Cameras that change by themselves: with who speaks, with the music, or at a
 * pace. */
FluxDialog {
    id: dialog
    property var info: ({})
    property string by: "speaker"
    property var speakers: []  // [{ mic, cameras: [ids] }]
    property var wide: []
    property real shortest: 2.5
    property real longest: 14
    property string music: ""
    property int beats: 4
    readonly property var cameras: info.cameras || []
    readonly property var mics: info.mics || []
    title: qsTr("Automatic cameras")
    acceptText: qsTr("Choose the cameras")
    acceptEnabled: by !== "speaker" || speakers.some(s => s.mic && s.cameras.length > 0)
    width: 640
    function show() {
        const found = Editor.autoCamerasInfo()
        if (found.problem) { problem.text = found.problem; problemDialog.open(); return }
        info = found
        /* A guess: each sound shown by its own camera, and what is left is wide. */
        const own = mics.filter(m => m.id.startsWith("angle:"))
        const list = own.length > 1 ? own.map(m => ({ mic: m.id, cameras: cameras.some(c => c.id === m.id.slice(6)) ? [m.id.slice(6)] : [] }))
                                    : cameras.slice(0, 2).map((c, i) => ({ mic: mics[i] ? mics[i].id : "", cameras: [c.id] }))
        speakers = list
        const used = list.reduce((all, s) => all.concat(s.cameras), [])
        wide = cameras.map(c => c.id).filter(id => !used.includes(id))
        music = mics.length ? mics[mics.length - 1].id : ""
        if (mics.length === 0) by = "pace"
        open()
    }
    function setSpeaker(i, what) { const next = speakers.slice(); next[i] = Object.assign({}, next[i], what); speakers = next }
    function toggled(list, id) { return list.includes(id) ? list.filter(x => x !== id) : list.concat([id]) }
    onAccepted: Editor.autoCameras({ by: by, shortest: shortest, longest: longest, beats: beats, music: music, speakers: speakers, wide: wide, seed: Math.floor(Math.random() * 100000) })
    FluxDialog { id: problemDialog; title: qsTr("Automatic cameras"); rejectText: qsTr("Close"); contentItem: VisionLabel { id: problem; wrapMode: Text.WordWrap } }
    contentItem: ColumnLayout {
        spacing: 10
        VisionLabel { Layout.fillWidth: true; color: Theme.muted; text: dialog.info.name || "" }
        FormTabs {
            readonly property var ids: ["speaker", "music", "pace"]
            labels: [qsTr("Who speaks"), qsTr("Music"), qsTr("Steady pace")]
            controlled: true
            current: ids.indexOf(dialog.by)
            onPicked: (i) => dialog.by = ids[i]
        }
        Flickable {
            visible: dialog.by === "speaker"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(280, list.implicitHeight)
            contentHeight: list.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: list.implicitHeight > 280 ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }
            Column {
                id: list
                width: parent.width - 12
                spacing: 8
                Repeater {
                    model: dialog.speakers.length
                    delegate: ColumnLayout {
                        id: speaker
                        required property int index
                        readonly property var data_: dialog.speakers[index] || ({ mic: "", cameras: [] })
                        width: list.width
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            VisionLabel { text: qsTr("Speaker %1").arg(speaker.index + 1); Layout.preferredWidth: 90 }
                            SettingChoice { Layout.fillWidth: true; iconName: "audio-input"; options: dialog.mics; value: speaker.data_.mic; missing: qsTr("(which sound)"); onChosen: (id) => dialog.setSpeaker(speaker.index, { mic: id }) }
                            IconToggle { name: "remove"; onClicked: dialog.speakers = dialog.speakers.filter((s, i) => i !== speaker.index) }
                        }
                        Flow {
                            Layout.fillWidth: true
                            Layout.leftMargin: 96
                            spacing: 4
                            Repeater {
                                model: dialog.cameras
                                delegate: LetterToggle { required property var modelData; letter: modelData.label; on: speaker.data_.cameras.includes(modelData.id); onClicked: dialog.setSpeaker(speaker.index, { cameras: dialog.toggled(speaker.data_.cameras, modelData.id) }) }
                            }
                        }
                    }
                }
                FluxButton { compact: true; iconName: "add"; text: qsTr("Another speaker"); onClicked: dialog.speakers = dialog.speakers.concat([{ mic: "", cameras: [] }]) }
            }
        }
        RowLayout {
            visible: dialog.by === "speaker"
            Layout.fillWidth: true
            VisionLabel { text: qsTr("Wide shots"); Layout.preferredWidth: 90 }
            Flow {
                Layout.fillWidth: true
                spacing: 4
                Repeater { model: dialog.cameras; delegate: LetterToggle { required property var modelData; letter: modelData.label; on: dialog.wide.includes(modelData.id); onClicked: dialog.wide = dialog.toggled(dialog.wide, modelData.id) } }
            }
        }
        SettingRow { visible: dialog.by === "music"; label: qsTr("The music"); SettingChoice { Layout.fillWidth: true; iconName: "volume"; options: dialog.mics; value: dialog.music; onChosen: (id) => dialog.music = id } }
        SettingRow { visible: dialog.by === "music"; label: qsTr("Beats a camera"); FormNumberBox { value: dialog.beats; from: 1; to: 64; onCommitted: (v) => dialog.beats = v } Item { Layout.fillWidth: true } }
        SettingRow {
            visible: dialog.by !== "music"
            label: qsTr("A shot lasts")
            FormNumberBox { implicitWidth: 64; value: dialog.shortest; from: 0.5; to: 120; decimals: 1; onCommitted: (v) => dialog.shortest = v }
            VisionLabel { text: "–" }
            FormNumberBox { implicitWidth: 64; value: dialog.longest; from: 1; to: 600; decimals: 1; onCommitted: (v) => dialog.longest = v }
            VisionLabel { text: qsTr("seconds") }
            Item { Layout.fillWidth: true }
        }
        FormHint { Layout.fillWidth: true; text: qsTr("The clip is cut where the camera changes. Every cut can then be moved, or its camera changed, as any other.") }
    }
}
