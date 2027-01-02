import QtQuick
import QtQuick.Controls.Basic

/* What can be done with the chosen clips; in the menu bar and on them. */
FluxMenu {
    id: menu
    property var app
    readonly property bool some: Editor.selectedCount > 0
    readonly property bool clipOnly: some && !Editor.clip.transition
    title: qsTr("Clip")
    Cmd { command: "copyAttributes"; iconName: "copy"; enabled: menu.clipOnly }
    Cmd { command: "pasteAttributes"; enabled: menu.clipOnly && Editor.canPasteAttributes }
    FluxMenuSeparator {}
    Cmd { command: "speed"; enabled: menu.clipOnly }
    Cmd { command: "freeze"; enabled: menu.clipOnly }
    FluxMenuSeparator {}
    Cmd { text: qsTr("Link picture and sound"); iconName: "link"; keys: Commands.shown.link; enabled: Editor.selectedCount > 1 && !Editor.clip.linked; onTriggered: Editor.link(true) }
    Cmd { text: qsTr("Unlink"); iconName: "unlink"; enabled: menu.clipOnly && !!Editor.clip.linked; onTriggered: Editor.link(false) }
    Cmd { text: Editor.clip.enabled === false ? qsTr("Enable") : qsTr("Disable"); command: "enable"; enabled: menu.clipOnly }
    Cmd { command: "nest"; enabled: menu.clipOnly }
    Cmd { command: "addText" }
    Cmd { command: "subclip"; enabled: !!Editor.source.id }
    FluxMenuSeparator {}
    Cmd { command: "fit"; enabled: menu.clipOnly }
    Cmd { command: "fill"; enabled: menu.clipOnly }
    Cmd { command: "replace"; enabled: menu.clipOnly && !!Editor.source.id }
    Cmd { command: "textToMotion"; enabled: Editor.clip.kind === "text" }
    Cmd { text: qsTr("Edit in Flux Motion"); iconName: "edit"; enabled: Editor.clip.kind === "title"; onTriggered: Editor.editTitle(Editor.clip.media) }
    FluxMenu {
        title: qsTr("Remove attributes"); iconName: "restart"; enabled: menu.clipOnly
        Cmd { command: "removeEffects" }
        Cmd { command: "removeMotion" }
        Cmd { command: "removeOpacity" }
        Cmd { command: "removeSound" }
        FluxMenuSeparator {}
        Cmd { command: "removeAll" }
    }
    FluxMenuSeparator {}
    Cmd { command: "gain"; enabled: menu.clipOnly }
    Cmd { command: "channels"; enabled: menu.clipOnly && !!Editor.clip.sound }
    Cmd { command: "splitChannels"; enabled: menu.clipOnly && !!Editor.clip.sound }
    Cmd { command: "duck"; enabled: menu.clipOnly }
    Cmd { command: "shots"; enabled: menu.clipOnly && !!Editor.clip.picture }
    Cmd { command: "sync"; enabled: Editor.selectedCount > 1 }
    Cmd { command: "autoCameras" }
    Cmd { text: qsTr("Edit the multicam's timeline"); iconName: "multiview"; enabled: Editor.clip.kind === "multicam"; onTriggered: Editor.openMulticam(Editor.clip.media) }
    Cmd { command: "flatten"; enabled: Editor.clip.kind === "multicam" }
    FluxMenuSeparator {}
    FluxMenu {
        title: qsTr("Label"); iconName: "palette"; enabled: menu.clipOnly
        Repeater {
            model: [{ id: "", name: qsTr("As its kind"), color: "transparent" }].concat(TimelineHelper.labels)
            delegate: FluxMenuItem { required property var modelData; text: modelData.name; iconName: "signal-dot"; iconColor: modelData.color; onTriggered: Editor.labelSelected(modelData.id) }
        }
    }
    Cmd { text: qsTr("Rename…"); iconName: "rename"; enabled: menu.clipOnly; onTriggered: menu.app.ask(qsTr("Rename the clip"), Editor.clip.name || "", name => Editor.setValue("c:name", name)) }
    Cmd { command: "reveal"; enabled: menu.clipOnly }
}
