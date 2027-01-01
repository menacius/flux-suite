import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* The media of the project in folders: files, graphics, sets, sequences. */
Item {
    id: root
    property string bin: ""
    property var chosen: []          // ids
    property string anchorId: ""
    property string viewMode: "grid" // the dock's view button: "list", "thumbs", "grid"
    property int viewSize: 200
    readonly property string order: AppSettings.values.projectOrder || "name"
    readonly property bool grid: viewMode === "grid"
    /* The item whose picture the mouse goes through, and where: { id, seconds }. */
    property var scrubAt: null
    function scrubbed(entry, seconds) {
        if (seconds >= 0) scrubAt = { id: entry.id, seconds: seconds }
        else if (scrubAt && scrubAt.id === entry.id) scrubAt = null
    }
    signal multicamRequested(var media)
    signal montageRequested(var media)
    signal channelsRequested(var media)
    signal nameRequested(string title, string value, var done)
    signal newSequenceRequested()
    function newGraphic() { nameRequested(qsTr("New graphic"), qsTr("Graphic"), name => Editor.newGraphic(name, bin)) }
    signal colorRequested(Item anchor, string value, var done)

    readonly property var entries: {
        const search = searchField.text.trim().toLowerCase()
        const list = []
        if (search === "")
            for (const name of Editor.bins) {
                const cut = name.lastIndexOf("/")
                if ((cut < 0 ? "" : name.slice(0, cut)) === bin)
                    list.push({ id: "bin:" + name, name: cut < 0 ? name : name.slice(cut + 1), kind: "bin", path: name,
                                count: Editor.media.filter(m => m.bin === name).length })
            }
        const media = Editor.media.filter(m => search !== "" ? m.name.toLowerCase().includes(search) : m.bin === bin)
        const byName = (a, b) => a.name.localeCompare(b.name, undefined, { numeric: true })
        media.sort((a, b) => order === "kind" ? a.kind.localeCompare(b.kind) || byName(a, b) : order === "length" ? b.seconds - a.seconds || byName(a, b)
                             : order === "label" ? a.label.localeCompare(b.label) || byName(a, b) : byName(a, b))
        return list.concat(media)
    }
    function icon(entry) {
        switch (entry.kind) {
        case "bin": return "folder"
        case "image": return "photo"
        case "color": return "source-color"
        case "bars": return "source-test-pattern"
        case "adjustment": return "stack-2"
        case "sequence": return "playlist"
        case "multicam": return "multiview"
        case "title": return "source-title"
        case "virtual_set": return "source-virtual-set"
        }
        return entry.video ? "source-media" : "volume"
    }
    function choose(entry, modifiers) {
        const ids = entries.map(e => e.id)
        if (modifiers & Qt.ShiftModifier && ids.includes(anchorId)) {
            const a = ids.indexOf(anchorId), b = ids.indexOf(entry.id)
            chosen = ids.slice(Math.min(a, b), Math.max(a, b) + 1)
            return
        }
        if (modifiers & Qt.ControlModifier)
            chosen = chosen.includes(entry.id) ? chosen.filter(id => id !== entry.id) : chosen.concat([entry.id])
        else
            chosen = [entry.id]
        anchorId = entry.id
    }
    function openEntry(entry) {
        if (entry.kind === "bin") {
            bin = entry.path
            chosen = []
        } else if (entry.kind === "sequence") {
            Editor.openSequence(entry.sequence)
        } else {
            Editor.openSource(entry.id)
        }
    }
    readonly property var chosenMedia: chosen.filter(id => !id.startsWith("bin:"))
    function removeChosen() {
        for (const id of chosen)
            if (id.startsWith("bin:"))
                Editor.removeBin(id.slice(4))
        const media = chosenMedia
        if (media.length === 0)
            return
        const uses = Editor.uses(media)
        if (uses > 0)
            removeDialog.ask(media, uses)
        else
            Editor.removeMedia(media, false)
        chosen = []
    }
    Connections {
        target: Editor
        function onShowMedia(media) {
            const item = Editor.media.find(m => m.id === media)
            if (!item) return
            searchField.text = ""
            root.bin = item.bin
            root.chosen = [media]
            root.anchorId = media
            const at = root.entries.findIndex(e => e.id === media)
            Qt.callLater(() => (root.grid ? gridView : listView).positionViewAtIndex(at, GridView.Contain))
        }
        function onFileChanged() { if (!Editor.bins.includes(root.bin)) root.bin = "" }
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import")
        fileMode: FileDialog.OpenFiles
        nameFilters: Editor.importFilters()
        onAccepted: Editor.importFiles(selectedFiles, root.bin)
    }
    function importFiles() { importDialog.open() }
    function openNew(button) { newMenu.popup(button, 0, button.height) }
    FileDialog {
        id: relinkDialog
        property string media
        title: qsTr("Find the file")
        nameFilters: Editor.importFilters()
        onAccepted: Editor.relink(media, selectedFile)
    }
    FluxDialog {
        id: removeDialog
        property var media: []
        property int uses: 0
        function ask(what, count) { media = what; uses = count; open() }
        title: qsTr("Remove from the project")
        acceptText: qsTr("Remove")
        destructive: true
        contentItem: VisionLabel {
            wrapMode: Text.WordWrap
            text: qsTr("It is used in %n place(s) of the sequences. Those clips are removed too. The files on the disk are not touched.", "", removeDialog.uses)
        }
        onAccepted: Editor.removeMedia(media, true)
    }

    FluxMenu {
        id: newMenu
        FluxMenuItem { text: qsTr("Import…"); iconName: "file-import"; onTriggered: root.importFiles() }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Sequence…"); iconName: "playlist"; onTriggered: root.newSequenceRequested() }
        FluxMenuItem { text: qsTr("Graphic in Flux Motion…"); iconName: "source-title"; onTriggered: root.newGraphic() }
        FluxMenuItem { text: qsTr("Folder"); iconName: "folder"; onTriggered: Editor.addBin((root.bin ? root.bin + "/" : "") + qsTr("Folder")) }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Adjustment layer"); iconName: "stack-2"; onTriggered: Editor.addMade("adjustment") }
        FluxMenuItem { text: qsTr("Colour"); iconName: "source-color"; onTriggered: Editor.addMade("color") }
        FluxMenuItem { text: qsTr("Bars"); iconName: "source-test-pattern"; onTriggered: Editor.addMade("bars") }
        FluxMenuSeparator {}
        FluxMenu {
            title: qsTr("Order"); iconName: "view-list"
            Repeater {
                model: [{ id: "name", name: qsTr("By name") }, { id: "kind", name: qsTr("By kind") }, { id: "length", name: qsTr("By duration") }, { id: "label", name: qsTr("By label") }]
                delegate: FluxMenuItem { required property var modelData; text: modelData.name; iconName: root.order === modelData.id ? "check" : "none"; onTriggered: AppSettings.setValue("projectOrder", modelData.id) }
            }
        }
    }
    FluxMenu {
        id: itemMenu
        property var entry: ({})
        property real at: -1 // where the mouse was in its picture
        readonly property bool isBin: entry.kind === "bin"
        readonly property int many: root.chosenMedia.length
        FluxMenuItem { text: itemMenu.isBin || itemMenu.entry.kind === "sequence" ? qsTr("Open") : qsTr("Open in the source monitor"); iconName: "visible"; onTriggered: root.openEntry(itemMenu.entry) }
        FluxMenuItem { text: qsTr("Edit the multicam's timeline"); iconName: "multiview"; enabled: itemMenu.entry.kind === "multicam"; onTriggered: Editor.openMulticam(itemMenu.entry.id) }
        FluxMenuItem { text: qsTr("Insert at the playhead"); iconName: "add"; enabled: itemMenu.many > 0; onTriggered: Editor.putMedia(root.chosenMedia, 0, Editor.position, true) }
        FluxMenuItem { text: qsTr("New sequence from it"); iconName: "playlist"; enabled: itemMenu.many > 0; onTriggered: Editor.newSequenceFrom(root.chosenMedia) }
        FluxMenuItem { text: qsTr("Duplicate the sequence"); iconName: "fxm-duplicate"; enabled: itemMenu.entry.kind === "sequence"; onTriggered: Editor.duplicateSequence(itemMenu.entry.id) }
        FluxMenuItem { text: qsTr("Audio channels…"); iconName: "volume"; enabled: itemMenu.many > 0 && !!itemMenu.entry.audio; onTriggered: root.channelsRequested([itemMenu.entry.id].concat(root.chosenMedia.filter(id => id !== itemMenu.entry.id))) }
        FluxMenuItem { text: qsTr("Make proxies"); iconName: "database"; enabled: itemMenu.many > 0 && itemMenu.entry.kind === "file" && !!itemMenu.entry.video; onTriggered: Editor.makeProxies(root.chosenMedia) }
        FluxMenuItem { text: qsTr("Delete the proxies"); iconName: "remove"; enabled: itemMenu.many > 0 && !!itemMenu.entry.proxy; onTriggered: Editor.removeProxies(root.chosenMedia) }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Multicam clip…"); iconName: "multiview"; enabled: itemMenu.many > 1; onTriggered: root.multicamRequested(root.chosenMedia) }
        FluxMenuItem { text: qsTr("Automatic montage…"); iconName: "scissors"; enabled: itemMenu.many > 1; onTriggered: root.montageRequested(root.chosenMedia) }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Edit in Flux Motion"); iconName: "edit"; enabled: itemMenu.entry.kind === "title"; onTriggered: Editor.editTitle(itemMenu.entry.id) }
        FluxMenuItem {
            text: qsTr("Colour…"); iconName: "palette"; enabled: itemMenu.entry.kind === "color"
            onTriggered: { const id = itemMenu.entry.id; root.colorRequested(root, itemMenu.entry.color, c => Editor.setMediaColor(id, String(c))) }
        }
        FluxMenuItem {
            text: qsTr("Rename…"); iconName: "rename"
            onTriggered: {
                const entry = itemMenu.entry
                root.nameRequested(qsTr("Rename"), entry.name, name => {
                    if (entry.kind === "bin")
                        Editor.renameBin(entry.path, entry.path.slice(0, entry.path.lastIndexOf("/") + 1) + name)
                    else
                        Editor.renameMedia(entry.id, name)
                })
            }
        }
        FluxMenu {
            title: qsTr("Label"); iconName: "palette"; enabled: itemMenu.many > 0
            Repeater {
                model: [{ id: "", name: qsTr("As its kind"), color: "transparent" }].concat(TimelineHelper.labels)
                delegate: FluxMenuItem { required property var modelData; text: modelData.name; iconName: "signal-dot"; iconColor: modelData.color; onTriggered: Editor.labelMedia(root.chosenMedia, modelData.id) }
            }
        }
        FluxMenu {
            title: qsTr("Move to a folder"); iconName: "folder"; enabled: itemMenu.many > 0 && Editor.bins.length > 0
            Repeater {
                model: [""].concat(Editor.bins)
                delegate: FluxMenuItem { required property var modelData; text: modelData === "" ? qsTr("(the project)") : modelData; iconName: "folder"; onTriggered: Editor.moveToBin(root.chosenMedia, modelData) }
            }
        }
        FluxMenuItem {
            text: itemMenu.at >= 0 || !(itemMenu.entry.poster >= 0) ? qsTr("Show this picture in the project") : qsTr("Show the usual picture")
            iconName: "photo"; enabled: itemMenu.at >= 0 || itemMenu.entry.poster >= 0
            onTriggered: Editor.setPoster(itemMenu.entry.id, itemMenu.at)
        }
        FluxMenuItem { text: qsTr("Show in Explorer"); iconName: "folders"; enabled: !!itemMenu.entry.path && !itemMenu.isBin; onTriggered: Editor.reveal(itemMenu.entry.id) }
        FluxMenuItem { text: qsTr("Find the file…"); iconName: "search"; enabled: !!itemMenu.entry.path && !itemMenu.isBin; onTriggered: { relinkDialog.media = itemMenu.entry.id; relinkDialog.open() } }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Remove"); iconName: "remove"; onTriggered: root.removeChosen() }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Import…"); iconName: "file-import"; onTriggered: root.importFiles() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            IconButton { visible: root.bin !== ""; iconName: "arrow-left"; tip: qsTr("Up a folder"); onClicked: { root.bin = root.bin.includes("/") ? root.bin.slice(0, root.bin.lastIndexOf("/")) : ""; root.chosen = [] } }
            SearchField { id: searchField; Layout.fillWidth: true; placeholderText: root.bin === "" ? qsTr("Search the project") : root.bin.replace(/\//g, " / ") }
        }
        Item {
            id: area
            Layout.fillWidth: true
            Layout.fillHeight: true
            TapHandler {
                onTapped: { root.chosen = []; area.forceActiveFocus() }
                onDoubleTapped: root.importFiles()
            }
            TapHandler { acceptedButtons: Qt.RightButton; onTapped: newMenu.popup() }
            DropArea {
                anchors.fill: parent
                keys: ["text/uri-list"]
                onDropped: (drop) => { if (drop.hasUrls) { Editor.importFiles(drop.urls, root.bin); drop.accept() } }
                Rectangle { anchors.fill: parent; visible: parent.containsDrag; color: "transparent"; border.color: Theme.accent; border.width: 2; radius: Theme.radius }
            }
            Keys.onDeletePressed: root.removeChosen()
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_A && (event.modifiers & Qt.ControlModifier)) { root.chosen = root.entries.map(e => e.id); event.accepted = true }
            }
            GridView {
                id: gridView
                visible: root.grid
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                interactive: false
                readonly property int columns: Math.max(1, Math.round((width - 8) / root.viewSize))
                cellWidth: Math.floor((width - 8) / columns)
                cellHeight: Math.round((cellWidth - 8) * 9 / 16) + 44
                model: root.grid ? root.entries.length : 0
                ScrollBar.vertical: ScrollBar {}
                WheelHandler { onWheel: (event) => gridView.contentY = Math.max(0, Math.min(Math.max(0, gridView.contentHeight - gridView.height), gridView.contentY - event.angleDelta.y / 2)) }
                delegate: MediaTile { required property int index; entry: root.entries[index] || ({}); panel: root; tile: true; width: gridView.cellWidth; height: gridView.cellHeight }
            }
            ListView {
                id: listView
                visible: !root.grid
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                interactive: false
                model: root.grid ? 0 : root.entries.length
                ScrollBar.vertical: ScrollBar {}
                WheelHandler { onWheel: (event) => listView.contentY = Math.max(0, Math.min(Math.max(0, listView.contentHeight - listView.height), listView.contentY - event.angleDelta.y / 2)) }
                delegate: MediaTile { required property int index; entry: root.entries[index] || ({}); panel: root; tile: false; thumbs: root.viewMode === "thumbs"; width: listView.width - 8; height: thumbs ? root.viewSize + 8 : 34 }
            }
            Column {
                visible: root.entries.length === 0
                anchors.centerIn: parent
                width: parent.width - 40
                spacing: 10
                VisionLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    text: searchField.text !== "" ? qsTr("Nothing with that name.") : qsTr("Drop videos, sounds, photos and graphics here.")
                }
                FluxButton { visible: searchField.text === ""; anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Import…"); iconName: "file-import"; onClicked: importDialog.open() }
            }
        }
    }
    function menuFor(entry) {
        if (!chosen.includes(entry.id))
            chosen = [entry.id]
        itemMenu.entry = entry
        itemMenu.at = scrubAt && scrubAt.id === entry.id ? scrubAt.seconds : -1
        itemMenu.popup()
    }
    function focusList() { area.forceActiveFocus() }
    function chooseAll() { chosen = entries.map(e => e.id) }
    readonly property bool listFocused: area.activeFocus
}
