import QtQuick
import QtQuick.Controls.Basic

/* The menus of the window. `app` is Main. */
MenuBar {
    id: bar
    property var app
    readonly property bool some: Editor.selectedCount > 0
    background: null
    padding: 0
    spacing: 0
    delegate: MenuBarItem {
        id: entry
        padding: 0
        leftPadding: 9; rightPadding: 9
        implicitHeight: 28
        contentItem: Text { text: entry.text; color: entry.highlighted ? Theme.bright : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { radius: Theme.r(4); color: entry.highlighted ? Theme.hover : "transparent" }
    }

    FluxMenu {
        title: qsTr("File")
        Cmd { text: qsTr("New project"); iconName: "add"; keys: "Ctrl+Alt+N"; onTriggered: bar.app.leave(() => Editor.newProject()) }
        Cmd { text: qsTr("New sequence…"); iconName: "playlist"; keys: "Ctrl+N"; onTriggered: bar.app.newSequence() }
        Cmd { text: qsTr("Open project…"); iconName: "folder"; keys: "Ctrl+O"; onTriggered: bar.app.openProject() }
        FluxMenu {
            title: qsTr("Open recent")
            iconName: "clock"
            enabled: Editor.recent.length > 0
            Repeater {
                model: Editor.recent
                delegate: FluxMenuItem { required property string modelData; text: modelData.replace(/^.*[\\\/]/, ""); iconName: "folder"; onTriggered: { const path = modelData; bar.app.leave(() => Editor.openPath(path)) } }
            }
        }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Save"); iconName: "database"; keys: "Ctrl+S"; onTriggered: Editor.save() }
        Cmd { text: qsTr("Save as…"); keys: "Ctrl+Shift+S"; onTriggered: bar.app.saveAs() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Import…"); iconName: "file-import"; keys: "Ctrl+I"; onTriggered: bar.app.importFiles() }
        Cmd { text: qsTr("Save this picture…"); iconName: "photo"; keys: "Ctrl+Shift+E"; onTriggered: bar.app.saveFrame() }
        Cmd { text: qsTr("Export with Flux Encoder…"); iconName: "encode"; keys: "Ctrl+M"; onTriggered: Editor.exportSequence() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Settings…"); iconName: "settings"; onTriggered: bar.app.openSettings("general") }
        Cmd { text: qsTr("Plugins…"); iconName: "plugin"; onTriggered: bar.app.openSettings("plugins") }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Exit"); onTriggered: bar.app.close() }
    }
    FluxMenu {
        title: qsTr("Edit")
        Cmd { text: Editor.undoText ? qsTr("Undo: %1").arg(Editor.undoText) : qsTr("Undo"); iconName: "undo"; keys: "Ctrl+Z"; enabled: Editor.undoText !== ""; onTriggered: Editor.undo() }
        Cmd { text: Editor.redoText ? qsTr("Redo: %1").arg(Editor.redoText) : qsTr("Redo"); iconName: "redo"; keys: "Ctrl+Shift+Z"; enabled: Editor.redoText !== ""; onTriggered: Editor.redo() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Cut"); iconName: "scissors"; keys: "Ctrl+X"; enabled: bar.some; onTriggered: Editor.copy(true) }
        Cmd { text: qsTr("Copy"); iconName: "copy"; keys: "Ctrl+C"; enabled: bar.some; onTriggered: Editor.copy(false) }
        Cmd { text: qsTr("Paste"); iconName: "clipboard"; keys: "Ctrl+V"; enabled: Editor.canPaste; onTriggered: Editor.paste(false) }
        Cmd { text: qsTr("Paste and move the rest"); keys: "Ctrl+Shift+V"; enabled: Editor.canPaste; onTriggered: Editor.paste(true) }
        Cmd { text: qsTr("Paste effects and values"); keys: "Ctrl+Alt+V"; enabled: Editor.canPaste && bar.some; onTriggered: Editor.pasteAttributes() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Remove"); iconName: "remove"; keys: qsTr("Delete"); onTriggered: Editor.removeSelected(false) }
        Cmd { text: qsTr("Remove and close the gap"); keys: qsTr("Shift+Delete"); onTriggered: Editor.removeSelected(true) }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Select all"); iconName: "select-all"; keys: "Ctrl+A"; onTriggered: Editor.selectAll() }
        Cmd { text: qsTr("Select nothing"); keys: "Ctrl+Shift+A"; onTriggered: Editor.selectAll("none") }
        Cmd { text: qsTr("Select from the playhead on"); onTriggered: Editor.selectAll("forward") }
    }
    ClipMenu { app: bar.app }
    FluxMenu {
        title: qsTr("Sequence")
        Cmd { text: qsTr("Sequence settings…"); iconName: "settings"; onTriggered: bar.app.sequenceSettings() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Cut at the playhead"); iconName: "scissors"; keys: "Ctrl+K"; onTriggered: Editor.razorHere(false) }
        Cmd { text: qsTr("Cut all tracks at the playhead"); keys: "Ctrl+Shift+K"; onTriggered: Editor.razorHere(true) }
        Cmd { text: qsTr("Trim the start to the playhead"); keys: "Q"; onTriggered: Editor.trimHere(true, true) }
        Cmd { text: qsTr("Trim the end to the playhead"); keys: "W"; onTriggered: Editor.trimHere(false, true) }
        Cmd { text: qsTr("Lift from in to out"); keys: ";"; onTriggered: Editor.lift(false) }
        Cmd { text: qsTr("Extract from in to out"); keys: "'"; onTriggered: Editor.lift(true) }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Default video transition"); iconName: "transition"; keys: "Ctrl+D"; onTriggered: Editor.addTransition("", false) }
        Cmd { text: qsTr("Default audio transition"); keys: "Ctrl+Shift+D"; onTriggered: Editor.addTransition("", true) }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Automatic cameras…"); iconName: "arrows-shuffle"; onTriggered: bar.app.autoCameras() }
        Cmd { text: qsTr("Automatic montage…"); iconName: "scissors"; onTriggered: bar.app.montage([]) }
        Cmd { text: qsTr("Remove silence…"); iconName: "volume-muted"; onTriggered: bar.app.silence() }
        Cmd { text: qsTr("Markers on the beat"); iconName: "star"; onTriggered: Editor.markBeats() }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Add a video track"); iconName: "add"; onTriggered: Editor.addTrack(true) }
        Cmd { text: qsTr("Add an audio track"); iconName: "add"; onTriggered: Editor.addTrack(false) }
    }
    FluxMenu {
        title: qsTr("Marker")
        Cmd { text: qsTr("Mark in"); iconName: "mark-in"; keys: "I"; onTriggered: Editor.mark("in") }
        Cmd { text: qsTr("Mark out"); iconName: "mark-out"; keys: "O"; onTriggered: Editor.mark("out") }
        Cmd { text: qsTr("Mark the clip"); keys: "X"; onTriggered: Editor.mark("clip") }
        Cmd { text: qsTr("Clear in and out"); keys: "Ctrl+Shift+X"; onTriggered: Editor.mark("clear") }
        FluxMenuSeparator {}
        Cmd { text: qsTr("Add a marker"); iconName: "star"; keys: "M"; onTriggered: Editor.addMarker() }
        Cmd { text: qsTr("Next marker"); iconName: "next"; keys: "Shift+M"; onTriggered: Editor.goMarker(1) }
        Cmd { text: qsTr("Previous marker"); iconName: "previous"; keys: "Ctrl+Shift+M"; onTriggered: Editor.goMarker(-1) }
        Cmd { text: qsTr("Remove all markers"); iconName: "remove"; onTriggered: Editor.removeMarker(0) }
    }
    FluxMenu {
        title: qsTr("Help")
        Cmd { text: qsTr("Keys…"); iconName: "keyboard"; keys: "F1"; onTriggered: bar.app.openSettings("keys") }
        Cmd { text: qsTr("About Flux Vision"); iconName: "star"; onTriggered: bar.app.openSettings("about") }
    }
}
