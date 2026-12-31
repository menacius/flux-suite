import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The sound of the tracks: levels, volume, balance and effects of each. */
Item {
    id: root
    property var levels: ({})
    signal effectsRequested(var track, string name)
    readonly property var strips: Editor.tracks.filter(t => !t.video)
    Row {
        id: row
        anchors.fill: parent
        anchors.margins: 8
        spacing: 2
        ListView {
            id: list
            width: parent.width - 84
            height: parent.height
            orientation: ListView.Horizontal
            clip: true
            spacing: 2
            model: root.strips.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.horizontal: ScrollBar {}
            delegate: MixerStrip {
                required property int index
                track: root.strips[index] || ({})
                height: list.height
                level: root.levels[String(track.id)]
                onEffectsRequested: root.effectsRequested(track.id, track.name)
            }
        }
        Rectangle { width: 1; height: parent.height; color: Theme.border }
        MixerStrip {
            master: true
            height: parent.height
            track: ({ id: 0, name: qsTr("Master"), volume: Editor.sequence.volume || 0, effects: Editor.sequence.effects })
            level: root.levels["0"]
            onEffectsRequested: root.effectsRequested(0, qsTr("Master"))
        }
    }
}
