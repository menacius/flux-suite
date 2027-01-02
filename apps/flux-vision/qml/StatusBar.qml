import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* As the Broadcaster's: what it runs on at the left; at the right what it is
 * busy with and how far that is, and the version. */
Rectangle {
    id: bar
    readonly property var now: Editor.activity
    readonly property var sound: now.sound || null
    readonly property var jobs: {
        /* Work that was asked for, and can be stopped */
        const list = Editor.tasks.map(t => ({ key: t.id, title: t.title, progress: t.progress, seconds: t.seconds, left: t.left, stop: true, stopping: t.stopping,
                                             detail: t.all > 1 ? qsTr("%1 of %2: %3").arg(t.at).arg(t.all).arg(t.name) : t.name }))
        if (sound)
            list.push({ key: "sound", title: qsTr("Loading sound"), progress: sound.progress, seconds: sound.seconds, left: -1, files: sound.files,
                        text: sound.all > 1 ? qsTr("Loading sound %1 of %2: %3").arg(sound.at).arg(sound.all).arg(sound.name) : qsTr("Loading sound: %1").arg(sound.name),
                        hint: qsTr("Each file's sound is read once and kept in the media cache, for playing at once and for the waveforms."),
                        more: sound.waiting > 0 ? qsTr("%n more waiting: %1", "", sound.waiting).arg(sound.next.join(", ") + (sound.waiting > sound.next.length ? "…" : "")) : "" })
        if (now.graphics === true)
            list.push({ key: "graphics", title: qsTr("Starting Flux Motion…"), progress: -1,
                        hint: qsTr("Flux Motion draws the graphics and the virtual sets. They show as soon as it has started.") })
        if (now.pictures > 0)
            list.push({ key: "pictures", title: qsTr("Small pictures"), progress: -1, text: qsTr("%n small picture(s) left", "", now.pictures),
                        detail: qsTr("%n small picture(s) left", "", now.pictures) + ", " + qsTr("for the timeline and the project.") })
        return list
    }
    implicitHeight: 26
    color: Theme.window

    component Say: VisionLabel { font.pixelSize: Theme.smallFontSize; color: Theme.muted }
    component Figures: Text { color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }

    Rectangle { width: parent.width; height: 1; color: Theme.border }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 16
        Text { text: "Direct3D 12"; color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold }
        Say { text: Editor.adapterName }
        Figures {
            text: Number(Editor.sequence.fps || 0).toFixed(Number.isInteger(Editor.sequence.fps) ? 0 : 2) + " fps" + (bar.now.ms > 0 ? " · " + qsTr("%1 ms a picture").arg(Number(bar.now.ms).toFixed(1)) : "")
        }
        Figures {
            visible: bar.now.dropped > 0
            text: qsTr("%n picture(s) lost", "", bar.now.dropped || 0)
            color: Theme.warning
        }

        Item { Layout.fillWidth: true }
        Say { visible: Editor.selectedCount > 0; text: qsTr("%n clip(s) chosen", "", Editor.selectedCount) }
        ActivityStatus { jobs: bar.jobs; onStopRequested: (key) => Editor.cancelTask(key) }
        Say { text: "v" + fluxVersion }
    }
}
