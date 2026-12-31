import QtQuick
import QtQuick.Controls.Basic

/* What can be done with the chosen clips; in the menu bar and on them. */
FluxMenu {
    id: menu
    property var app
    readonly property bool some: Editor.selectedCount > 0
    readonly property bool clipOnly: some && !Editor.clip.transition
    title: qsTr("Clip")
    Cmd { text: qsTr("Speed and duration…"); iconName: "clock"; keys: "Ctrl+R"; enabled: menu.clipOnly; onTriggered: menu.app.speed() }
    Cmd { text: qsTr("Freeze the picture here"); iconName: "pause"; enabled: menu.clipOnly; onTriggered: Editor.freezeHere() }
    FluxMenuSeparator {}
    Cmd { text: qsTr("Link picture and sound"); iconName: "link"; keys: "Ctrl+L"; enabled: Editor.selectedCount > 1 && !Editor.clip.linked; onTriggered: Editor.link(true) }
    Cmd { text: qsTr("Unlink"); iconName: "unlink"; enabled: menu.clipOnly && !!Editor.clip.linked; onTriggered: Editor.link(false) }
    Cmd { text: Editor.clip.enabled === false ? qsTr("Enable") : qsTr("Disable"); iconName: "visible"; keys: "Shift+E"; enabled: menu.clipOnly; onTriggered: Editor.toggleEnabled() }
    Cmd { text: qsTr("Nest…"); iconName: "playlist"; enabled: menu.clipOnly; onTriggered: menu.app.ask(qsTr("Nest"), qsTr("Nested sequence"), name => Editor.nest(name)) }
    FluxMenuSeparator {}
    Cmd { text: qsTr("Fit in the frame"); iconName: "fit"; enabled: menu.clipOnly; onTriggered: Editor.fitToFrame(false) }
    Cmd { text: qsTr("Fill the frame"); iconName: "stretch"; enabled: menu.clipOnly; onTriggered: Editor.fitToFrame(true) }
    Cmd { text: qsTr("Replace with the source monitor's clip"); iconName: "refresh"; enabled: menu.clipOnly && !!Editor.source.id; onTriggered: Editor.replaceWithSource() }
    Cmd { text: qsTr("Edit in Flux Motion"); iconName: "edit"; enabled: Editor.clip.kind === "title"; onTriggered: Editor.editTitle(Editor.clip.media) }
    FluxMenuSeparator {}
    Cmd { text: qsTr("Synchronise by sound"); iconName: "audio-tone"; enabled: Editor.selectedCount > 1; onTriggered: Editor.syncSelected() }
    Cmd { text: qsTr("Automatic cameras…"); iconName: "arrows-shuffle"; onTriggered: menu.app.autoCameras() }
    Cmd { text: qsTr("Edit the multicam's timeline"); iconName: "multiview"; enabled: Editor.clip.kind === "multicam"; onTriggered: Editor.openMulticam(Editor.clip.media) }
    Cmd { text: qsTr("Multicam to plain clips"); iconName: "multiview"; enabled: Editor.clip.kind === "multicam"; onTriggered: Editor.flatten() }
    FluxMenuSeparator {}
    FluxMenu {
        title: qsTr("Label"); iconName: "palette"; enabled: menu.clipOnly
        Repeater {
            model: [{ id: "", name: qsTr("As its kind"), color: "transparent" }].concat(TimelineHelper.labels)
            delegate: FluxMenuItem { required property var modelData; text: modelData.name; iconName: "signal-dot"; iconColor: modelData.color; onTriggered: Editor.labelSelected(modelData.id) }
        }
    }
    Cmd { text: qsTr("Rename…"); iconName: "rename"; enabled: menu.clipOnly; onTriggered: menu.app.ask(qsTr("Rename the clip"), Editor.clip.name || "", name => Editor.setValue("c:name", name)) }
    Cmd { text: qsTr("Show in the project"); iconName: "search"; keys: "Shift+F"; enabled: menu.clipOnly; onTriggered: Editor.showInProject() }
}
