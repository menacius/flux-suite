import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A cut made by itself from chosen material, to music when there is any. */
FluxDialog {
    id: dialog
    property var chosen: []
    property string music: ""
    property bool whole: true
    property real length: 60
    property real fast: 0.5
    property bool own: false
    property bool dissolves: false
    readonly property var pictures: Editor.media.filter(m => m.video && !m.missing && ["file", "image"].includes(m.kind))
    readonly property var sounds: Editor.media.filter(m => m.kind === "file" && m.audio && !m.missing)
    title: qsTr("Automatic montage")
    acceptText: qsTr("Make it")
    acceptEnabled: chosen.length > 0
    width: 560
    function show(media) {
        chosen = media.filter(id => pictures.some(p => p.id === id))
        if (chosen.length === 0) chosen = pictures.map(p => p.id)
        const song = media.length ? sounds.find(s => !s.video && media.includes(s.id)) : sounds.find(s => !s.video)
        music = song ? song.id : ""
        whole = music !== ""
        open()
    }
    onAccepted: Editor.autoMontage(chosen, music, { length: whole && music !== "" ? 0 : length, fast: fast, own: own, dissolves: dissolves, seed: Math.floor(Math.random() * 100000) })
    contentItem: ColumnLayout {
        spacing: 12
        FormHeading { text: Theme.capitals(qsTr("Material")) }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(200, Math.max(34, contentHeight))
            clip: true
            model: dialog.pictures
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: SelectableRow {
                required property var modelData
                width: list.width - 10
                label: modelData.name
                detail: modelData.duration || ""
                iconName: dialog.chosen.includes(modelData.id) ? "check" : modelData.kind === "image" ? "photo" : "source-media"
                selected: dialog.chosen.includes(modelData.id)
                onClicked: dialog.chosen = selected ? dialog.chosen.filter(id => id !== modelData.id) : dialog.chosen.concat([modelData.id])
            }
        }
        SettingRow { label: qsTr("Music"); SettingChoice { Layout.fillWidth: true; iconName: "volume"; value: dialog.music; options: [{ id: "", label: qsTr("None") }].concat(dialog.sounds.map(s => ({ id: s.id, label: s.name }))); onChosen: (id) => dialog.music = id } }
        FluxSwitch { visible: dialog.music !== ""; text: qsTr("As long as the music"); checked: dialog.whole; onToggled: (on) => dialog.whole = on }
        SettingRow { visible: !dialog.whole || dialog.music === ""; label: qsTr("Length"); FormNumberBox { value: dialog.length; from: 3; to: 7200; onCommitted: (v) => dialog.length = v } VisionLabel { text: qsTr("seconds") } Item { Layout.fillWidth: true } }
        SettingRow { label: qsTr("Pace"); VisionLabel { text: qsTr("Slow") } FluxSlider { Layout.fillWidth: true; from: 0; to: 1; value: dialog.fast; onMoved: dialog.fast = value } VisionLabel { text: qsTr("Fast") } }
        FluxSwitch { text: qsTr("Keep the clips' own sound, low"); checked: dialog.own; onToggled: (on) => dialog.own = on }
        FluxSwitch { text: qsTr("Dissolve between shots"); checked: dialog.dissolves; onToggled: (on) => dialog.dissolves = on }
    }
}
