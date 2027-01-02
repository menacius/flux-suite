import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Cameras that change by themselves: with who speaks, with the music, at a
 * pace, or to those that stand still. */
FluxDialog {
    id: dialog
    property var info: ({})
    property string by: "speaker"
    property var speakers: []  // [{ mic, cameras: [ids] }]
    property var shots: ({})       // camera id: "close", "wide"
    property string favour: ""     // the same: what there is more of
    property bool still: false
    property bool onlyClose: false // of the still ones: a close one unless it moves
    readonly property bool closeOnly: by === "still" && onlyClose
    readonly property bool hasClose: cameras.some(c => shots[c.id] === "close")
    readonly property bool sized: cameras.some(c => shots[c.id])
    property real shortest: 2.5
    property real longest: 14
    property string music: ""
    property int beats: 4
    readonly property var cameras: info.cameras || []
    readonly property var mics: info.mics || []
    title: qsTr("Automatic cameras")
    acceptText: qsTr("Choose the cameras")
    acceptEnabled: by === "speaker" ? speakers.some(s => s.mic && s.cameras.length > 0) : !closeOnly || hasClose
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
        const used = list.reduce((all, s) => all.concat(s.cameras), []), sizes = Object.assign({}, found.shots)
        if (!Object.keys(sizes).length && cameras.some(c => !used.includes(c.id)))
            for (const c of cameras) sizes[c.id] = used.includes(c.id) ? "close" : "wide"
        shots = sizes
        music = mics.length ? mics[mics.length - 1].id : ""
        if (!info.multicam && by === "still") by = "speaker"
        if (mics.length === 0 && by !== "still") by = "pace"
        open()
    }
    function setSpeaker(i, what) { const next = speakers.slice(); next[i] = Object.assign({}, next[i], what); speakers = next }
    function setShot(id, size) { const next = Object.assign({}, shots); next[id] = size; shots = next }
    function toggled(list, id) { return list.includes(id) ? list.filter(x => x !== id) : list.concat([id]) }
    onAccepted: Editor.autoCameras({ by: by, shortest: shortest, longest: longest, beats: beats, music: music, speakers: speakers, shots: shots, favour: sized ? favour : "", still: still, onlyClose: closeOnly, seed: Math.floor(Math.random() * 100000) })
    FluxDialog { id: problemDialog; title: qsTr("Automatic cameras"); rejectText: qsTr("Close"); contentItem: VisionLabel { id: problem; wrapMode: Text.WordWrap } }
    contentItem: ColumnLayout {
        spacing: 10
        VisionLabel { Layout.fillWidth: true; color: Theme.muted; text: dialog.info.name || "" }
        FormTabs {
            readonly property var ids: ["speaker", "music", "pace"].concat(dialog.info.multicam ? ["still"] : [])
            labels: [qsTr("Who speaks"), qsTr("Music"), qsTr("Steady pace")].concat(dialog.info.multicam ? [qsTr("Still cameras")] : [])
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
        VisionLabel { text: qsTr("What each camera shows"); font.weight: Font.DemiBold; color: Theme.bright }
        ListView {
            id: sizes
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 150)
            clip: true
            spacing: 4
            boundsBehavior: Flickable.StopAtBounds
            model: dialog.cameras
            ScrollBar.vertical: ScrollBar { policy: sizes.contentHeight > sizes.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }
            delegate: RowLayout {
                id: camera
                required property var modelData
                width: sizes.width - 12
                height: 26
                VisionLabel { Layout.fillWidth: true; text: camera.modelData.label; elide: Text.ElideRight }
                Choices {
                    Layout.fillWidth: false
                    Layout.preferredWidth: 300
                    options: [{ value: "close", label: qsTr("Close shot") }, { value: "", label: qsTr("In between") }, { value: "wide", label: qsTr("Wide shot") }]
                    current: dialog.shots[camera.modelData.id] || ""
                    onChosen: (value) => dialog.setShot(camera.modelData.id, value)
                }
            }
        }
        SettingRow {
            visible: dialog.sized && !dialog.closeOnly
            label: qsTr("More of")
            Choices { options: [{ value: "", label: qsTr("A mix") }, { value: "close", label: qsTr("Close shots") }, { value: "wide", label: qsTr("Wide shots") }]; current: dialog.favour; onChosen: (value) => dialog.favour = value }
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
        FluxSwitch {
            visible: !!dialog.info.multicam && dialog.by !== "still"
            text: qsTr("Only to cameras that are not moving")
            hint: qsTr("No cut to a camera while it pans, zooms or shakes. The recordings are looked at first, which takes a while.")
            checked: dialog.still
            onToggled: (on) => dialog.still = on
        }
        FluxSwitch {
            visible: dialog.by === "still"
            text: qsTr("Always close shots, unless the camera moves")
            hint: dialog.onlyClose && !dialog.hasClose ? qsTr("Say above which cameras are close shots.")
                                                       : qsTr("Another camera is shown only while the close ones pan, zoom or shake, and then it comes back.")
            checked: dialog.onlyClose
            onToggled: (on) => dialog.onlyClose = on
        }
        FormHint { visible: dialog.by === "still"; Layout.fillWidth: true; text: qsTr("Cuts only to cameras that stand still, and away from one as soon as it pans, zooms or shakes. The recordings are looked at first, which takes a while.") }
        FormHint { Layout.fillWidth: true; text: qsTr("The clip is cut where the camera changes. Every cut can then be moved, or its camera changed, as any other.") }
    }
}
