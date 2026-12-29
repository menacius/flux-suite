import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* The header's menu for scene collections or profiles (kind), as in OBS:
 * pick one to switch to it; new, duplicate, rename, remove, import, export.
 * A scene collection is the scenes and sources, with their media, audio
 * channels and hotkeys; a profile the video (canvas size and frame rate),
 * the outputs and the monitoring device. The collection's menu also opens
 * what is kept with it: the transition table and Scene Automations. */
Popup {
    id: menu
    property string kind: "collection"
    readonly property bool collection: kind === "collection"
    readonly property var names: collection ? Workspace.collections : Workspace.profiles
    readonly property string current: collection ? Workspace.collection : Workspace.profile
    readonly property bool fixed: collection ? Workspace.collectionFixed : Workspace.profileFixed

    /* "", or the name being entered: "new", "duplicate", "rename"; or "remove" to confirm. */
    property string action: ""
    property string removing: ""
    signal transitionTableRequested()
    signal switcherRequested()
    signal obsImportRequested()
    signal missingFilesRequested()

    padding: 6
    width: 300
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
    onClosed: action = ""

    function begin(what) {
        action = what
        nameField.text = what === "rename" ? current
                       : what === "duplicate" ? qsTr("%1 copy").arg(current) : ""
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function accept() {
        const name = nameField.text.trim()
        if (problem.text !== "") return
        if (action === "new") Workspace.create(kind, name)
        else if (action === "duplicate") Workspace.duplicate(kind, name)
        else if (action === "rename") Workspace.rename(kind, name)
        action = ""
        close()
    }

    component Heading: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.Bold
        font.capitalization: Font.AllUppercase
        leftPadding: 8
        topPadding: 6
        bottomPadding: 4
    }

    FileDialog {
        id: importDialog
        title: menu.collection ? qsTr("Import a scene collection") : qsTr("Import a profile")
        nameFilters: [qsTr("Flux Broadcaster files (*.json)")]
        onAccepted: Workspace.importFile(menu.kind, selectedFile)
    }
    FileDialog {
        id: exportDialog
        title: menu.collection ? qsTr("Export the scene collection") : qsTr("Export the profile")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("Flux Broadcaster files (*.json)")]
        onAccepted: Workspace.exportFile(menu.kind, selectedFile)
    }

    contentItem: Column {
        spacing: 0
        Heading { text: Theme.capitals(menu.collection ? qsTr("Scene collections") : qsTr("Profiles")) }
        Text {
            visible: menu.fixed
            width: menu.width - 12
            leftPadding: 8
            bottomPadding: 6
            wrapMode: Text.WordWrap
            text: menu.collection ? qsTr("Set by FLUX_BROADCASTER_COLLECTION: it cannot be switched.")
                                  : qsTr("Set by FLUX_BROADCASTER_OUTPUTS: it cannot be switched.")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        Repeater {
            model: menu.names
            delegate: SelectableRow {
                required property string modelData
                width: menu.width - 12
                iconName: modelData === menu.current ? "check" : (menu.collection ? "folders" : "user-circle")
                label: modelData
                selected: modelData === menu.current
                enabled: !menu.fixed
                onClicked: { Workspace.switchTo(menu.kind, modelData); menu.close() }
                trailing: FluxButton {
                    visible: menu.names.length > 1 && !menu.fixed
                    iconName: "remove"; compact: true; tone: "transparent"; textColor: Theme.muted
                    ToolTip.visible: hovered
                    ToolTip.text: menu.collection ? qsTr("Remove this scene collection") : qsTr("Remove this profile")
                    onClicked: { menu.removing = modelData; menu.action = "remove" }
                }
            }
        }

        /* Removing: confirm. */
        Column {
            visible: menu.action === "remove"
            width: menu.width - 12
            spacing: 6
            topPadding: 6
            Text {
                width: parent.width
                leftPadding: 8
                wrapMode: Text.WordWrap
                text: qsTr("Remove “%1”? The file goes to the recycle bin.").arg(menu.removing)
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            Row {
                anchors.right: parent.right
                spacing: 6
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: menu.action = "" }
                FluxButton { text: qsTr("Remove"); compact: true; tone: Theme.liveDim
                             onClicked: { Workspace.remove(menu.kind, menu.removing); menu.action = "" } }
            }
        }

        /* Naming: new, duplicate, rename. */
        Column {
            visible: menu.action === "new" || menu.action === "duplicate" || menu.action === "rename"
            width: menu.width - 12
            spacing: 4
            topPadding: 6
            Text {
                leftPadding: 8
                text: menu.action === "new" ? (menu.collection ? qsTr("New scene collection") : qsTr("New profile"))
                    : menu.action === "duplicate" ? qsTr("Duplicate “%1” as").arg(menu.current)
                    : qsTr("Rename “%1”").arg(menu.current)
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            RowLayout {
                width: parent.width
                spacing: 4
                TextField {
                    id: nameField
                    Layout.fillWidth: true
                    implicitHeight: 28
                    color: Theme.text
                    selectedTextColor: Theme.bright
                    selectionColor: Theme.selection
                    selectByMouse: true
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    leftPadding: 8
                    background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: nameField.activeFocus ? Theme.accent : Theme.border }
                    onAccepted: menu.accept()
                    Keys.onEscapePressed: menu.action = ""
                }
                FluxButton {
                    text: menu.action === "rename" ? qsTr("Rename") : qsTr("Create")
                    compact: true
                    enabled: problem.text === ""
                    onClicked: menu.accept()
                }
            }
            Text {
                id: problem
                width: parent.width
                leftPadding: 8
                wrapMode: Text.WordWrap
                /* Renaming to the same name in another case is allowed. */
                text: menu.action === "rename" && nameField.text.trim().toLowerCase() === menu.current.toLowerCase()
                      ? (nameField.text.trim() === "" ? qsTr("Give it a name.") : "")
                      : Workspace.checkName(menu.kind, nameField.text)
                visible: text !== "" && nameField.text !== ""
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
        }

        Rectangle { width: menu.width - 12; height: 1; color: Theme.border }
        SelectableRow {
            width: menu.width - 12
            enabled: !menu.fixed
            iconName: "add"
            label: qsTr("New…")
            onClicked: menu.begin("new")
        }
        SelectableRow {
            width: menu.width - 12
            enabled: !menu.fixed
            iconName: "copy"
            label: qsTr("Duplicate…")
            onClicked: menu.begin("duplicate")
        }
        SelectableRow {
            width: menu.width - 12
            enabled: !menu.fixed
            iconName: "edit"
            label: qsTr("Rename…")
            onClicked: menu.begin("rename")
        }
        Rectangle { width: menu.width - 12; height: 1; color: Theme.border }
        SelectableRow {
            width: menu.width - 12
            iconName: "file-import"
            label: qsTr("Import…")
            onClicked: { menu.close(); importDialog.open() }
        }
        SelectableRow {
            visible: menu.collection
            width: menu.width - 12
            iconName: "search"
            label: qsTr("Missing files…")
            onClicked: { menu.close(); menu.missingFilesRequested() }
        }
        SelectableRow {
            width: menu.width - 12
            iconName: "file-import"
            label: qsTr("Import from OBS Studio…")
            onClicked: { menu.close(); menu.obsImportRequested() }
        }
        SelectableRow {
            width: menu.width - 12
            iconName: "file-export"
            label: qsTr("Export…")
            onClicked: { menu.close(); exportDialog.open() }
        }
        Rectangle { visible: menu.collection; width: menu.width - 12; height: 1; color: Theme.border }
        SelectableRow {
            visible: menu.collection
            width: menu.width - 12
            iconName: "table"
            label: qsTr("Transition Table…")
            onClicked: { menu.close(); menu.transitionTableRequested() }
        }
        SelectableRow {
            visible: menu.collection
            width: menu.width - 12
            iconName: "transition"
            label: qsTr("Scene Automations…")
            onClicked: { menu.close(); menu.switcherRequested() }
        }
        Text {
            visible: !menu.collection
            width: menu.width - 12
            leftPadding: 8
            topPadding: 4
            wrapMode: Text.WordWrap
            text: qsTr("Stream keys stay encrypted for this Windows user: enter them again after importing on another computer.")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
    }
}
