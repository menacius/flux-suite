import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* Graphics: the Flux Motion titles, worked like the Flux Motion dock in OBS.
 *
 * Top: every title in the Flux Motion store (or only those in this scene
 * collection), as a list, a list with thumbnails or a grid, with a search
 * field. Add a blank title (it opens in the editor) or import one; edit,
 * rename, duplicate, export or delete it; add it to the edited scene; cue it.
 * Below: the selected title's live text, one row per cue and one column per
 * exposed value. Double-click a value to change it (Enter keeps it,
 * Shift+Enter starts a new line); add, delete and move rows; import, append
 * or export them as the dock's JSON data files; take a row, or step through
 * them with the playlist, which takes the next row every few seconds.
 *
 * Cue states use the dock's colours: red on air, green queued, yellow while
 * the outro plays. The view is kept in layouts.json ("views.graphics").
 *
 * As in the Flux Motion dock: data sources, table mapping and variables in
 * windows of their own, titles added from the template library, background
 * and text persistence between rows, a cue preview of the selected row (and
 * "select a row before cue": the first click previews, the second takes),
 * image values chosen from files, and the live text in a window of its own. */
Panel {
    id: dock
    title: qsTr("Graphics")
    property var manager

    readonly property var view: Object.assign({ mode: "thumbs", listSize: 40, gridSize: 150, collectionOnly: false,
                                                playlistHold: 5, playlistLoop: false, playlistReverse: false,
                                                cuePreview: false, selectBeforeCue: false },
                                              (manager && manager.views && manager.views.graphics) || {})
    readonly property string mode: view.mode
    function setView(change) {
        if (manager)
            manager.setView("graphics", Object.assign({}, view, change))
    }

    readonly property var graphics: EngineController.graphics
    property string selectedId: ""
    property int selectedRow: -1
    property string filter: ""
    property string pendingSelect: "" // a title being created, duplicated or imported

    readonly property var shown: {
        const result = []
        for (let i = 0; i < graphics.length; ++i) {
            const g = graphics[i]
            if (view.collectionOnly && !g.inCollection) continue
            if (filter !== "" && (g.name || "").toLowerCase().indexOf(filter) < 0) continue
            result.push(i)
        }
        return result
    }
    readonly property var selected: {
        for (let i = 0; i < graphics.length; ++i)
            if (graphics[i].id === selectedId)
                return graphics[i]
        return shown.length > 0 ? graphics[shown[0]] : null
    }
    readonly property string currentId: selected ? selected.id : ""
    readonly property var columns: selected && selected.columns ? selected.columns : []
    readonly property var cells: selected && selected.cells ? selected.cells : []
    readonly property string kinds: selected && selected.kinds ? selected.kinds : ""
    readonly property int rowCount: selected && selected.rows ? selected.rows.length : 0
    readonly property bool hasRows: columns.length > 0
    readonly property bool canCue: selected !== null && selected.inCollection

    /* The Flux Motion dock's cue colours (live_cue_state_color). */
    readonly property color onAirColor: "#d03030"
    readonly property color queuedColor: "#28b84f"
    readonly property color endingColor: "#ffca4a"
    readonly property color idleColor: "#969696"

    function titleState(t) {
        if (!t) return ""
        if (t.ending) return "ending"
        if (t.active) return "onair"
        if (t.pending) return "queued"
        return ""
    }
    function stateColor(state) {
        return state === "ending" ? endingColor : state === "onair" ? onAirColor
             : state === "queued" ? queuedColor : idleColor
    }
    function rowState(row) {
        if (!selected || selected.row !== row) return ""
        return titleState(selected)
    }
    function clock(seconds) {
        const s = Math.max(0, seconds)
        const m = Math.floor(s / 60)
        const rest = s - m * 60
        return m + ":" + (rest < 10 ? "0" : "") + rest.toFixed(1)
    }
    function select(id) {
        selectedId = id
        selectedRow = -1
    }
    function takeRow(row) {
        if (!selected) return false
        selectedRow = row
        return EngineController.cueGraphic(selected.id, hasRows ? row : -1)
    }
    /* A row's cue button: with "select a row before cue", the first click
     * selects (and previews) the row, the second takes it. */
    function cueClick(row) {
        if (view.selectBeforeCue && hasRows && selectedRow !== row) {
            selectedRow = row
            return
        }
        takeRow(row)
    }
    function step(delta) {
        if (!hasRows || rowCount === 0) return
        const from = selectedRow >= 0 ? selectedRow : (selected.row >= 0 ? selected.row : -1)
        takeRow(Math.max(0, Math.min(rowCount - 1, from + delta)))
    }
    function stateText(g) {
        if (!g.inCollection) return qsTr("Not in this scene collection")
        if (!g.inProgram) return qsTr("Not in the program scene")
        return g.status || ""
    }

    /* ── playlist: takes the next row every playlistHold seconds ── */
    property bool playlist: false
    property string playlistTitle: ""
    function startPlaylist() {
        if (!hasRows || rowCount === 0 || !canCue) return
        playlistTitle = selected.id
        const first = selectedRow >= 0 ? selectedRow : (view.playlistReverse ? rowCount - 1 : 0)
        if (!takeRow(first)) return
        playlist = true
        playlistTimer.restart()
    }
    function stopPlaylist() {
        playlist = false
        playlistTimer.stop()
    }
    Timer {
        id: playlistTimer
        interval: Math.max(0.5, dock.view.playlistHold) * 1000
        repeat: true
        onTriggered: {
            const g = dock.selected
            if (!g || g.id !== dock.playlistTitle || dock.rowCount === 0) { dock.stopPlaylist(); return }
            const current = dock.selectedRow >= 0 ? dock.selectedRow : g.row
            let next = current + (dock.view.playlistReverse ? -1 : 1)
            if (next < 0 || next >= dock.rowCount) {
                if (!dock.view.playlistLoop) {
                    /* The last row played its hold: play the title out. */
                    EngineController.uncueGraphic(g.id)
                    dock.stopPlaylist()
                    return
                }
                next = dock.view.playlistReverse ? dock.rowCount - 1 : 0
            }
            dock.takeRow(next)
        }
    }
    onCurrentIdChanged: if (playlist && currentId !== playlistTitle) stopPlaylist()

    Component.onCompleted: {
        EngineController.refreshMotionTitles()
        loadPersistence()
    }
    Connections {
        target: EngineController
        function onGraphicsDone(action, ok, result) {
            if (ok && (action === "new" || action === "duplicate" || action === "import"))
                dock.pendingSelect = result
            if (ok && (action === "row-add" || action === "row-move"))
                dock.selectedRow = parseInt(result)
            if (ok && action === "row-delete")
                dock.selectedRow = Math.min(dock.selectedRow, dock.rowCount - 2)
        }
    }
    /* FLUX_BROADCASTER_TEST_GRAPHICS: opens one window when the titles are in. */
    property bool testOpened: false
    function openTest() {
        const test = EngineController.testGraphics
        if (testOpened || test === "" || graphics.length === 0) return
        testOpened = true
        const what = test.split(":")[0]
        const name = test.indexOf(":") > 0 ? test.slice(test.indexOf(":") + 1) : ""
        const g = graphics.find(x => name === "" || x.name === name) || graphics[0]
        select(g.id)
        selectedRow = 0
        if (what === "data") dataWindow.edit(g.id)
        else if (what === "mapping") mappingWindow.edit(g.id)
        else if (what === "variables") variablesWindow.edit()
        else if (what === "templates") templateWindow.edit()
        else if (what === "live") detachLiveText(true)
        else if (what === "preview") setView({ cuePreview: true })
    }
    onGraphicsChanged: {
        openTest()
        if (pendingSelect === "") return
        for (let i = 0; i < graphics.length; ++i)
            if (graphics[i].id === pendingSelect) {
                select(pendingSelect)
                pendingSelect = ""
                return
            }
    }

    /* ── Persistence, shared with the Flux Motion dock ── */
    GraphicsCalls { id: calls }
    property bool backgroundPersistence: false
    property bool textPersistence: false
    function loadPersistence() {
        calls.call("persistence-get", [], (ok, r) => {
            if (!ok) return
            dock.backgroundPersistence = r.background
            dock.textPersistence = r.text
        })
    }
    function setPersistence(background, text) {
        backgroundPersistence = background
        textPersistence = background && text
        calls.call("persistence-set", [backgroundPersistence, textPersistence])
    }
    function persistenceItems() {
        return [
            { icon: "stack-2", label: qsTr("Background persistence"), checked: dock.backgroundPersistence,
              run: () => dock.setPersistence(!dock.backgroundPersistence, dock.textPersistence) },
            { icon: "edit", label: qsTr("Text persistence"), checked: dock.textPersistence, enabled: dock.backgroundPersistence,
              run: () => dock.setPersistence(dock.backgroundPersistence, !dock.textPersistence) }
        ]
    }

    /* ── Cue preview: the selected row at the title's hold point ── */
    property string previewImage: ""
    property string previewKey: ""
    readonly property int previewRow: hasRows ? selectedRow : 0
    readonly property string wantedPreview: view.cuePreview && selected && previewRow >= 0
                                            ? selected.id + "/" + previewRow + "/" + JSON.stringify(cells[previewRow] || []) : ""
    onWantedPreviewChanged: previewTimer.restart()
    Timer {
        id: previewTimer
        interval: 150
        onTriggered: {
            const wanted = dock.wantedPreview
            if (wanted === "") { dock.previewImage = ""; dock.previewKey = ""; return }
            if (wanted === dock.previewKey) return
            calls.call("preview-image", [dock.selected.id, dock.previewRow, 640], (ok, png) => {
                if (wanted !== dock.wantedPreview) return
                dock.previewKey = wanted
                dock.previewImage = ok && png !== "" ? "data:image/png;base64," + png : ""
            })
        }
    }

    /* ── Windows ── */
    DataSourcesWindow { id: dataWindow }
    TableMappingWindow { id: mappingWindow }
    VariablesWindow { id: variablesWindow }
    TemplateLibraryWindow { id: templateWindow; onAdded: (id) => dock.pendingSelect = id }
    function dataEnabled(g) { return !!(g && g.meta && g.meta.dataEnabled) }
    function dataItems(g) {
        if (!g) return []
        return [
            { icon: "database", label: qsTr("Data sources…"), run: () => dataWindow.edit(g.id) },
            { icon: "table", label: qsTr("Table mapping…"), enabled: g.columns && g.columns.length > 0,
              run: () => mappingWindow.edit(g.id) },
            { icon: "variable", label: qsTr("Variables…"), run: () => variablesWindow.edit() },
            { icon: "refresh", label: qsTr("Refresh the data"), run: () => calls.call("data-refresh", [""]) },
            { icon: "database", label: qsTr("Use the data sources"), checked: dock.dataEnabled(g),
              enabled: !!(g.meta && g.meta.usesData),
              run: () => calls.call("data-enabled", [g.id, !dock.dataEnabled(g)]) }
        ]
    }

    /* ── Image values: chosen from a file ── */
    FileDialog {
        id: imageDialog
        property int row: -1
        property int column: -1
        title: qsTr("Choose an image")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.webp *.gif *.bmp *.svg *.tga)"), qsTr("All files (*)")]
        onAccepted: EngineController.setCueCell(dock.currentId, row, column,
                                                decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    function chooseImage(row, column) {
        selectedRow = row
        imageDialog.row = row
        imageDialog.column = column
        imageDialog.open()
    }

    /* ── The live text in a window of its own ── */
    property bool liveDetached: false
    function detachLiveText(on) {
        if (on === liveDetached) return
        liveDetached = on
        if (on) {
            liveText.parent = liveWindowFrame
            liveWindow.open()
        } else {
            liveText.parent = liveHolder
            liveWindow.close()
        }
    }
    FluxWindow {
        id: liveWindow
        title: dock.selected ? qsTr("Live text · %1").arg(dock.selected.name) : qsTr("Live text")
        width: 900
        height: 560
        minimumWidth: 420
        minimumHeight: 240
        escapeCloses: false
        windowContent: Item { id: liveWindowFrame }
        onClosed: dock.detachLiveText(false)
    }

    component DockButton: FluxButton {
        property string tip
        compact: true
        tone: "transparent"
        ToolTip.visible: hovered && tip !== ""
        ToolTip.text: tip
        ToolTip.delay: 500
    }
    component SectionLabel: Text {
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
    component Divider: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: Theme.border
    }
    component MenuSeparator: Rectangle {
        width: parent ? parent.width : 0
        height: 1
        color: Theme.border
    }
    /* A menu of rows: [{ icon, label, enabled, checked, run }] or "-" between groups. */
    component RowMenu: Popup {
        id: rowMenu
        property var items: []
        width: 250
        padding: 6
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
        contentItem: Column {
            spacing: 0
            Repeater {
                model: rowMenu.items
                delegate: Loader {
                    required property var modelData
                    width: rowMenu.width - 12
                    sourceComponent: modelData === "-" ? separatorItem : rowItem
                    Component {
                        id: separatorItem
                        Item { height: 7; Rectangle { anchors.centerIn: parent; width: parent.width; height: 1; color: Theme.border } }
                    }
                    Component {
                        id: rowItem
                        SelectableRow {
                            width: rowMenu.width - 12
                            height: 30
                            iconName: modelData.checked === true ? "check" : (modelData.icon || "")
                            label: modelData.label
                            enabled: modelData.enabled !== false
                            opacity: enabled ? 1 : 0.4
                            onClicked: { rowMenu.close(); modelData.run() }
                        }
                    }
                }
            }
        }
    }
    component SizeSlider: Slider {
        id: slider
        stepSize: 2
        background: Rectangle {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: slider.availableWidth
            height: 3
            radius: 1.5
            color: Theme.border
            Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: 1.5; color: Theme.accent }
        }
        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: 12; height: 12; radius: 6
            color: slider.pressed ? Theme.bright : Theme.text
            border.color: Theme.gutter
        }
    }
    /* A title's stored screenshot; its border shows the cue state. */
    component GraphicThumb: Rectangle {
        id: thumb
        property var graphic: ({})
        readonly property string cueState: dock.titleState(graphic)
        color: Theme.gutter
        radius: 3
        Image {
            anchors.fill: parent
            anchors.margins: 1
            source: thumb.graphic.thumbnail || ""
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
        }
        FluxIcon {
            visible: !thumb.graphic.thumbnail
            anchors.centerIn: parent
            name: "source-title"
            size: 18
            color: Theme.disabled
        }
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            visible: thumb.cueState !== ""
            border.width: 2
            border.color: dock.stateColor(thumb.cueState)
            radius: 3
        }
    }

    actions: [
        DockButton { id: viewButton
                     iconName: dock.mode === "grid" ? "view-grid" : dock.mode === "thumbs" ? "view-thumbs" : "view-list"
                     tip: viewMenu.visible ? "" : qsTr("View")
                     onClicked: viewMenu.visible ? viewMenu.close() : viewMenu.open() },
        DockButton { iconName: "refresh"; tip: qsTr("Reload the titles from Flux Motion")
                     onClicked: EngineController.refreshMotionTitles() },
        DockButton { iconName: "add"; tip: qsTr("Add a title")
                     onClicked: addMenu.visible ? addMenu.close() : addMenu.open() }
    ]

    /* View options, under the view button. */
    Popup {
        id: viewMenu
        x: dock.width - width - 4
        y: 4
        width: 260
        padding: 6
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
        contentItem: Column {
            spacing: 0
            Repeater {
                model: [
                    { mode: "list", icon: "view-list", label: qsTr("List") },
                    { mode: "thumbs", icon: "view-thumbs", label: qsTr("List with thumbnails") },
                    { mode: "grid", icon: "view-grid", label: qsTr("Grid") }
                ]
                delegate: SelectableRow {
                    required property var modelData
                    width: viewMenu.width - 12
                    iconName: modelData.icon
                    label: modelData.label
                    selected: dock.mode === modelData.mode
                    onClicked: dock.setView({ mode: modelData.mode })
                }
            }
            Rectangle { width: viewMenu.width - 12; height: 1; color: Theme.border }
            RowLayout {
                width: viewMenu.width - 12
                height: 34
                spacing: 8
                opacity: dock.mode === "list" ? 0.4 : 1
                Text {
                    Layout.leftMargin: 10
                    text: qsTr("Size")
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                SizeSlider {
                    Layout.fillWidth: true
                    Layout.rightMargin: 6
                    enabled: dock.mode !== "list"
                    from: dock.mode === "grid" ? 90 : 26
                    to: dock.mode === "grid" ? 300 : 96
                    value: dock.mode === "grid" ? dock.view.gridSize : dock.view.listSize
                    onMoved: dock.setView(dock.mode === "grid" ? { gridSize: value } : { listSize: value })
                }
            }
            Rectangle { width: viewMenu.width - 12; height: 1; color: Theme.border }
            SelectableRow {
                width: viewMenu.width - 12
                iconName: dock.view.collectionOnly ? "check" : "filter"
                label: qsTr("Only titles in this collection")
                selected: dock.view.collectionOnly
                onClicked: dock.setView({ collectionOnly: !dock.view.collectionOnly })
            }
        }
    }

    RowMenu {
        id: addMenu
        x: dock.width - width - 4
        y: 4
        items: [
            { icon: "add", label: qsTr("New blank title…"), run: () => EngineController.newGraphic("") },
            { icon: "template", label: qsTr("From the template library…"), run: () => templateWindow.edit() },
            { icon: "file-import", label: qsTr("Import a title…"), run: () => importDialog.open() }
        ]
    }

    /* Everything that acts on one title: the context menu and the toolbar's ⋯. */
    function titleItems(g) {
        if (!g) return []
        return [
            { icon: "edit", label: qsTr("Edit in Flux Motion"), run: () => EngineController.editGraphic(g.id) },
            { icon: "scene", label: qsTr("Add to the scene"), run: () => EngineController.addGraphicToScene(g.id) },
            "-",
            { icon: "cue", label: qsTr("Cue to program"), enabled: g.inCollection,
              run: () => EngineController.cueGraphic(g.id, -1) },
            { icon: "uncue", label: qsTr("Uncue"), enabled: g.active || g.pending,
              run: () => EngineController.uncueGraphic(g.id) },
            "-",
            { icon: "database", label: qsTr("Data sources…"), run: () => dataWindow.edit(g.id) },
            { icon: "table", label: qsTr("Table mapping…"), enabled: g.columns && g.columns.length > 0,
              run: () => mappingWindow.edit(g.id) },
            "-",
            { icon: "edit", label: qsTr("Rename…"), run: () => renamePopup.start(g) },
            { icon: "copy", label: qsTr("Duplicate"), run: () => EngineController.duplicateGraphic(g.id) },
            { icon: "file-export", label: qsTr("Export…"), run: () => { exportDialog.titleId = g.id; exportDialog.open() } },
            "-",
            { icon: "remove", label: qsTr("Delete…"), run: () => deletePopup.start(g) }
        ]
    }
    RowMenu { id: contextMenu }
    function openContextMenu(g, item, x, y) {
        select(g.id)
        contextMenu.items = titleItems(g)
        const p = item.mapToItem(dock, x, y)
        contextMenu.x = Math.min(p.x, dock.width - contextMenu.width - 4)
        contextMenu.y = Math.min(p.y, Math.max(0, dock.height - contextMenu.implicitHeight - 4))
        contextMenu.open()
    }

    FileDialog {
        id: importDialog
        title: qsTr("Import a Flux Motion title")
        nameFilters: [qsTr("Flux Motion titles (*.fxm *.fxmt)")]
        onAccepted: EngineController.importGraphic(selectedFile)
    }
    FileDialog {
        id: exportDialog
        property string titleId
        title: qsTr("Export the title")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "fxm"
        nameFilters: [qsTr("Flux Motion title (*.fxm)")]
        onAccepted: EngineController.exportGraphic(titleId, selectedFile)
    }
    FileDialog {
        id: dataImportDialog
        property bool append: false
        title: append ? qsTr("Append live text data") : qsTr("Import live text data")
        nameFilters: [qsTr("Live text data (*.json)")]
        onAccepted: EngineController.importCueRows(dock.currentId, selectedFile, append)
    }
    FileDialog {
        id: dataExportDialog
        title: qsTr("Export live text data")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("Live text data (*.json)")]
        onAccepted: EngineController.exportCueRows(dock.currentId, selectedFile)
    }

    /* Rename, in a small popup over the dock. */
    Popup {
        id: renamePopup
        property string titleId
        anchors.centerIn: parent
        width: Math.min(dock.width - 20, 320)
        padding: 12
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
        function start(g) { titleId = g.id; renameField.text = g.name; open(); renameField.forceActiveFocus(); renameField.selectAll() }
        function accept() { EngineController.renameGraphic(titleId, renameField.text); close() }
        contentItem: ColumnLayout {
            spacing: 10
            SectionLabel { text: qsTr("Rename the title") }
            TextField {
                id: renameField
                Layout.fillWidth: true
                color: Theme.bright
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                background: Rectangle { color: Theme.input; radius: 4; border.color: Theme.accent }
                onAccepted: renamePopup.accept()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: renamePopup.close() }
                FluxButton { text: qsTr("Rename"); compact: true; enabled: renameField.text.trim() !== ""
                             tone: Theme.accent; onClicked: renamePopup.accept() }
            }
        }
    }

    /* Delete, with the Flux Motion dock's choice to remove its sources too. */
    Popup {
        id: deletePopup
        property var graphic: ({})
        anchors.centerIn: parent
        width: Math.min(dock.width - 20, 380)
        padding: 12
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
        function start(g) { graphic = g; removeSources.checked = g.inCollection; open() }
        contentItem: ColumnLayout {
            spacing: 10
            SectionLabel { text: qsTr("Delete “%1”?").arg(deletePopup.graphic.name || "") }
            Text {
                Layout.fillWidth: true
                text: qsTr("The title is deleted from Flux Motion, for every app that uses it.")
                color: Theme.text
                wrapMode: Text.WordWrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            CheckBox {
                id: removeSources
                visible: !!deletePopup.graphic.inCollection
                text: qsTr("Also remove its sources from the scenes (%1)").arg((deletePopup.graphic.sources || []).length)
                contentItem: Text {
                    leftPadding: removeSources.indicator.width + 6
                    text: removeSources.text
                    color: Theme.text
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    verticalAlignment: Text.AlignVCenter
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: deletePopup.close() }
                FluxButton { text: qsTr("Delete"); compact: true; tone: dock.onAirColor
                             onClicked: { EngineController.deleteGraphic(deletePopup.graphic.id, removeSources.visible && removeSources.checked)
                                          deletePopup.close() } }
            }
        }
    }

    /* Stacked like the OBS dock when tall; side by side in a wide, short
     * dock such as the Broadcaster's bottom row. */
    SplitView {
        id: split
        anchors.fill: parent
        orientation: dock.width > dock.height * 1.6 ? Qt.Horizontal : Qt.Vertical
        handle: Rectangle {
            implicitHeight: 5
            implicitWidth: 5
            color: SplitHandle.pressed ? Theme.accent : SplitHandle.hovered ? Theme.borderStrong : Theme.border
        }

        /* ── Titles ── */
        ColumnLayout {
            SplitView.preferredHeight: dock.height * 0.5
            SplitView.preferredWidth: dock.width * 0.42
            SplitView.minimumHeight: 120
            SplitView.minimumWidth: 180
            spacing: 6

            TextField {
                id: search
                Layout.fillWidth: true
                Layout.topMargin: 6
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                implicitHeight: 26
                placeholderText: qsTr("Search titles")
                placeholderTextColor: Theme.disabled
                color: Theme.text
                selectedTextColor: Theme.bright
                selectionColor: Theme.selection
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                leftPadding: 8
                background: Rectangle {
                    color: Theme.input
                    radius: 4
                    border.color: search.activeFocus ? Theme.accent : Theme.border
                }
                onTextChanged: dock.filter = text.toLowerCase()
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: titleList
                    visible: dock.mode !== "grid"
                    anchors.fill: parent
                    clip: true
                    /* Indexes, not the list: the list changes with every cue
                     * status, and a new model would reset the view and scroll. */
                    model: dock.shown.length
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: titleRow
                        required property int index
                        readonly property var graphic: dock.graphics[dock.shown[index]] || ({})
                        readonly property bool current: dock.currentId === graphic.id
                        readonly property string cueState: dock.titleState(graphic)
                        readonly property bool thumbs: dock.mode === "thumbs"
                        width: ListView.view.width
                        height: thumbs ? Math.max(36, dock.view.listSize + 8) : 32
                        color: current ? Theme.selection
                             : titleHover.hovered ? Theme.hover
                             : index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
                        HoverHandler { id: titleHover }
                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onTapped: dock.select(titleRow.graphic.id)
                            onDoubleTapped: EngineController.editGraphic(titleRow.graphic.id)
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: (point) => dock.openContextMenu(titleRow.graphic, titleRow, point.position.x, point.position.y)
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 4
                            anchors.rightMargin: 8
                            spacing: 10
                            GraphicThumb {
                                visible: titleRow.thumbs
                                graphic: titleRow.graphic
                                Layout.preferredHeight: dock.view.listSize
                                Layout.preferredWidth: dock.view.listSize * 16 / 9
                            }
                            Rectangle {
                                visible: !titleRow.thumbs
                                Layout.leftMargin: 6
                                Layout.preferredWidth: 8
                                Layout.preferredHeight: 8
                                radius: 4
                                color: titleRow.cueState !== "" ? dock.stateColor(titleRow.cueState)
                                     : titleRow.graphic.inCollection ? Theme.borderStrong : "transparent"
                                border.color: Theme.borderStrong
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Text {
                                    text: titleRow.graphic.name || ""
                                    color: titleRow.current ? Theme.bright : titleRow.graphic.inCollection ? Theme.text : Theme.muted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                }
                                Text {
                                    visible: titleRow.thumbs && text !== ""
                                    text: dock.stateText(titleRow.graphic)
                                    color: Theme.muted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                            }
                            FluxIcon {
                                visible: !!(titleRow.graphic.meta && titleRow.graphic.meta.usesData)
                                name: "database"
                                size: 13
                                color: dock.dataEnabled(titleRow.graphic) ? Theme.accentText : Theme.disabled
                            }
                            Text {
                                visible: titleRow.cueState === "onair" || titleRow.cueState === "ending"
                                text: dock.clock(titleRow.graphic.remaining)
                                color: dock.stateColor(titleRow.cueState)
                                font.family: Theme.monoFamily
                                font.pixelSize: Theme.smallFontSize
                                font.weight: Font.Bold
                            }
                        }
                    }
                }

                GridView {
                    id: titleGrid
                    visible: dock.mode === "grid"
                    anchors.fill: parent
                    anchors.margins: 2
                    readonly property int columnCount: Math.max(1, Math.floor(width / dock.view.gridSize))
                    cellWidth: Math.floor(width / columnCount)
                    cellHeight: Math.round((cellWidth - 8) * 9 / 16) + 28
                    model: dock.shown.length
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: tile
                        required property int index
                        readonly property var graphic: dock.graphics[dock.shown[index]] || ({})
                        readonly property bool current: dock.currentId === graphic.id
                        readonly property string cueState: dock.titleState(graphic)
                        width: titleGrid.cellWidth
                        height: titleGrid.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 2
                            radius: 5
                            color: tile.current ? Theme.selection : tileHover.hovered ? Theme.raised : "transparent"
                        }
                        HoverHandler { id: tileHover }
                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onTapped: dock.select(tile.graphic.id)
                            onDoubleTapped: EngineController.editGraphic(tile.graphic.id)
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: (point) => dock.openContextMenu(tile.graphic, tile, point.position.x, point.position.y)
                        }
                        GraphicThumb {
                            id: tileThumb
                            graphic: tile.graphic
                            x: 4
                            y: 4
                            width: tile.width - 8
                            height: Math.round(width * 9 / 16)
                            opacity: tile.graphic.inCollection || tile.current ? 1 : 0.6
                        }
                        Text {
                            visible: tile.cueState === "onair" || tile.cueState === "ending"
                            anchors.right: tileThumb.right
                            anchors.top: tileThumb.top
                            anchors.margins: 5
                            text: dock.clock(tile.graphic.remaining)
                            color: dock.stateColor(tile.cueState)
                            style: Text.Outline
                            styleColor: "#000000"
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.Bold
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: tileThumb.bottom
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            verticalAlignment: Text.AlignVCenter
                            text: tile.graphic.name || ""
                            color: tile.current ? Theme.bright : tile.graphic.inCollection ? Theme.text : Theme.muted
                            elide: Text.ElideRight
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                        }
                    }
                }

                Text {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: dock.shown.length === 0
                    text: EngineController.motionState === "loading" ? qsTr("Loading the titles…")
                        : EngineController.motionState !== "" ? EngineController.motionState
                        : dock.graphics.length === 0 ? qsTr("No titles yet: add one with +")
                        : dock.view.collectionOnly ? qsTr("No title of this scene collection matches")
                        : qsTr("No title matches")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                text: !dock.selected ? qsTr("No title selected")
                    : dock.selected.name + (dock.stateText(dock.selected) ? "  ·  " + dock.stateText(dock.selected) : "")
                color: Theme.muted
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            Divider {}
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Layout.bottomMargin: 2
                spacing: 2
                DockButton {
                    iconName: "edit"
                    tip: qsTr("Edit in Flux Motion")
                    enabled: dock.selected !== null
                    onClicked: EngineController.editGraphic(dock.currentId)
                }
                DockButton {
                    iconName: "copy"
                    tip: qsTr("Duplicate")
                    enabled: dock.selected !== null
                    onClicked: EngineController.duplicateGraphic(dock.currentId)
                }
                DockButton {
                    iconName: "remove"
                    tip: qsTr("Delete")
                    enabled: dock.selected !== null
                    onClicked: deletePopup.start(dock.selected)
                }
                DockButton {
                    id: moreButton
                    iconName: "dots"
                    tip: qsTr("More")
                    enabled: dock.selected !== null
                    onClicked: {
                        contextMenu.items = dock.titleItems(dock.selected)
                        const p = moreButton.mapToItem(dock, 0, 0)
                        contextMenu.x = Math.min(p.x, dock.width - contextMenu.width - 4)
                        contextMenu.y = Math.max(0, p.y - contextMenu.implicitHeight - 4)
                        contextMenu.open()
                    }
                }
                Item { Layout.fillWidth: true }
                DockButton {
                    iconName: "scene"
                    text: parent.width > 330 ? qsTr("Add to scene") : ""
                    tip: qsTr("Add the title to the scene")
                    enabled: dock.selected !== null
                    onClicked: EngineController.addGraphicToScene(dock.currentId)
                }
                DockButton {
                    iconName: "cue"
                    tip: qsTr("Cue to program")
                    enabled: dock.canCue
                    textColor: enabled ? dock.queuedColor : Theme.disabled
                    onClicked: EngineController.cueGraphic(dock.currentId, -1)
                }
                DockButton {
                    iconName: "uncue"
                    tip: qsTr("Uncue")
                    enabled: dock.selected !== null && (dock.selected.active || dock.selected.pending)
                    textColor: enabled ? dock.onAirColor : Theme.disabled
                    onClicked: { dock.stopPlaylist(); EngineController.uncueGraphic(dock.currentId) }
                }
            }
        }

        /* ── Live text (here, or in its own window) ── */
        Item {
            id: liveHolder
            SplitView.minimumHeight: 110
            SplitView.minimumWidth: 220
            SplitView.fillWidth: true
            SplitView.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent
                visible: dock.liveDetached
                spacing: 8
                Text {
                    text: qsTr("The live text is in its own window.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
                FluxButton {
                    Layout.alignment: Qt.AlignHCenter
                    iconName: "app-window"
                    text: qsTr("Bring it back")
                    compact: true
                    onClicked: dock.detachLiveText(false)
                }
            }
        ColumnLayout {
            id: liveText
            anchors.fill: parent
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 28
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                SectionLabel {
                    text: qsTr("Live text")
                    Layout.fillWidth: true
                }
                Text {
                    visible: dock.playlist
                    text: qsTr("Playlist · %1 s").arg(dock.view.playlistHold)
                    color: dock.queuedColor
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                    font.weight: Font.DemiBold
                }
                Text {
                    readonly property string cueState: dock.titleState(dock.selected)
                    visible: cueState === "onair" || cueState === "ending"
                    text: dock.selected ? dock.clock(dock.selected.remaining) : ""
                    color: dock.stateColor(cueState)
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.Bold
                }
                DockButton {
                    iconName: "eye"
                    tip: dock.view.cuePreview ? qsTr("Hide the cue preview") : qsTr("Show a preview of the selected row")
                    checkable: true
                    checked: dock.view.cuePreview
                    textColor: dock.view.cuePreview ? Theme.accentText : Theme.text
                    onClicked: dock.setView({ cuePreview: !dock.view.cuePreview })
                }
                DockButton {
                    iconName: "app-window"
                    tip: dock.liveDetached ? qsTr("Bring the live text back to the dock") : qsTr("Live text in its own window")
                    onClicked: dock.detachLiveText(!dock.liveDetached)
                }
            }

            /* The selected row as it will look at the hold point. */
            Rectangle {
                visible: dock.view.cuePreview && dock.selected !== null
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(220, Math.round(width * 9 / 16))
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                Layout.bottomMargin: 6
                radius: 4
                gradient: Gradient {
                    GradientStop { position: 0; color: "#3a4150" }
                    GradientStop { position: 1; color: "#1c2028" }
                }
                Image {
                    anchors.fill: parent
                    source: dock.previewImage
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
                Text {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 6
                    text: dock.hasRows ? (dock.selectedRow >= 0 ? qsTr("Preview · row %1").arg(dock.selectedRow + 1)
                                                                  : qsTr("Preview · select a row"))
                                       : qsTr("Preview")
                    color: Theme.bright
                    style: Text.Outline
                    styleColor: "#000000"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }

            /* Column headers: cue, number, then one per exposed value (or
             * the title itself for a title without live text). */
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                color: Theme.raised
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 4
                    anchors.rightMargin: 4
                    spacing: 0
                    Item { Layout.preferredWidth: 30 }
                    Text {
                        visible: dock.hasRows
                        text: "#"
                        color: Theme.muted
                        horizontalAlignment: Text.AlignRight
                        Layout.preferredWidth: 22
                        Layout.rightMargin: 8
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    Repeater {
                        model: dock.hasRows ? dock.columns : [qsTr("Title")]
                        delegate: Text {
                            required property string modelData
                            required property int index
                            text: modelData + (dock.kinds[index] === "s" ? "  ⋅ " + qsTr("every row") : "")
                            color: Theme.muted
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.rightMargin: 6
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }

            ListView {
                id: cueList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                model: !dock.selected ? 0 : dock.hasRows ? dock.rowCount : 1
                currentIndex: dock.selectedRow
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                delegate: Rectangle {
                    id: cueRow
                    required property int index
                    readonly property string cueState: dock.hasRows ? dock.rowState(index) : dock.titleState(dock.selected)
                    readonly property bool chosen: dock.selectedRow === index
                    readonly property var values: dock.hasRows ? (dock.cells[index] || []) : [dock.selected ? dock.selected.name : ""]
                    readonly property int lines: {
                        let most = 1
                        for (let i = 0; i < values.length; ++i)
                            most = Math.max(most, Math.min(4, String(values[i]).split("\n").length))
                        return most
                    }
                    width: ListView.view.width
                    height: Math.max(30, 12 + lines * 17)
                    color: cueState === "onair" ? Qt.rgba(208 / 255, 48 / 255, 48 / 255, 72 / 255)
                         : cueState === "queued" ? Qt.rgba(40 / 255, 184 / 255, 79 / 255, 72 / 255)
                         : cueState === "ending" ? Qt.rgba(1, 202 / 255, 74 / 255, 88 / 255)
                         : chosen ? Theme.selection
                         : cueHover.hovered ? Theme.hover
                         : index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
                    HoverHandler { id: cueHover }
                    TapHandler {
                        onTapped: dock.selectedRow = cueRow.index
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 4
                        anchors.rightMargin: 4
                        spacing: 0
                        DockButton {
                            Layout.preferredWidth: 30
                            iconName: "cue"
                            tip: dock.hasRows ? qsTr("Cue this row to program") : qsTr("Cue to program")
                            enabled: dock.canCue
                            textColor: !enabled ? Theme.disabled : cueRow.cueState !== "" ? dock.stateColor(cueRow.cueState) : dock.idleColor
                            onClicked: dock.cueClick(cueRow.index)
                        }
                        Text {
                            visible: dock.hasRows
                            text: cueRow.index + 1
                            color: cueRow.cueState !== "" ? dock.stateColor(cueRow.cueState) : Theme.muted
                            horizontalAlignment: Text.AlignRight
                            Layout.preferredWidth: 22
                            Layout.rightMargin: 8
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        Repeater {
                            model: dock.hasRows ? dock.columns.length : 1
                            delegate: Item {
                                id: cell
                                required property int index
                                readonly property string value: cueRow.values[index] !== undefined ? String(cueRow.values[index]) : ""
                                readonly property string kind: dock.hasRows ? (dock.kinds[index] || "t") : "-"
                                readonly property bool editable: kind === "t" || kind === "s"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.preferredWidth: 1
                                Layout.rightMargin: 6
                                Text {
                                    anchors.fill: parent
                                    anchors.topMargin: 6
                                    anchors.bottomMargin: 6
                                    visible: !editor.visible
                                    text: cell.kind === "i" ? cell.value.replace(/^.*[\\\/]/, "") : cell.value
                                    color: cueRow.cueState !== "" || cueRow.chosen ? Theme.bright : Theme.text
                                    elide: Text.ElideRight
                                    maximumLineCount: 4
                                    verticalAlignment: Text.AlignVCenter
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    font.italic: cell.kind === "i"
                                }
                                TapHandler {
                                    onTapped: dock.selectedRow = cueRow.index
                                    /* Double-click edits the value, or chooses an image file;
                                     * a title without live text is taken instead. */
                                    onDoubleTapped: cell.editable ? editor.start()
                                                    : cell.kind === "i" ? dock.chooseImage(cueRow.index, cell.index)
                                                    : dock.takeRow(cueRow.index)
                                }
                                TextArea {
                                    id: editor
                                    visible: false
                                    anchors.fill: parent
                                    anchors.topMargin: 2
                                    anchors.bottomMargin: 2
                                    color: Theme.bright
                                    selectByMouse: true
                                    wrapMode: TextEdit.NoWrap
                                    topPadding: 3
                                    bottomPadding: 3
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    background: Rectangle { color: Theme.input; radius: 3; border.color: Theme.accent }
                                    function start() {
                                        dock.selectedRow = cueRow.index
                                        text = cell.value
                                        visible = true
                                        forceActiveFocus()
                                        selectAll()
                                    }
                                    function finish(keep) {
                                        if (!visible) return
                                        visible = false
                                        if (keep && text !== cell.value)
                                            EngineController.setCueCell(dock.currentId, cueRow.index, cell.index, text)
                                    }
                                    Keys.onPressed: (event) => {
                                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                                && !(event.modifiers & Qt.ShiftModifier)) {
                                            finish(true)
                                            event.accepted = true
                                        } else if (event.key === Qt.Key_Escape) {
                                            finish(false)
                                            event.accepted = true
                                        }
                                    }
                                    onActiveFocusChanged: if (!activeFocus) finish(true)
                                }
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: !dock.selected || (dock.hasRows && dock.rowCount === 0)
                    text: !dock.selected ? qsTr("Select a title")
                        : qsTr("No cue rows: add one with +")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }

            Divider {}
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                spacing: 2
                DockButton {
                    iconName: "add"
                    tip: dock.selectedRow >= 0 ? qsTr("Add a row (a copy of the selected one)") : qsTr("Add a row")
                    enabled: dock.hasRows
                    onClicked: EngineController.addCueRow(dock.currentId, dock.selectedRow)
                }
                DockButton {
                    iconName: "remove"
                    tip: qsTr("Delete the selected row")
                    enabled: dock.hasRows && dock.selectedRow >= 0 && dock.selectedRow < dock.rowCount
                    onClicked: EngineController.deleteCueRow(dock.currentId, dock.selectedRow)
                }
                DockButton {
                    iconName: "move-up"
                    tip: qsTr("Move the row up")
                    enabled: dock.hasRows && dock.selectedRow > 0
                    onClicked: EngineController.moveCueRow(dock.currentId, dock.selectedRow, -1)
                }
                DockButton {
                    iconName: "move-down"
                    tip: qsTr("Move the row down")
                    enabled: dock.hasRows && dock.selectedRow >= 0 && dock.selectedRow < dock.rowCount - 1
                    onClicked: EngineController.moveCueRow(dock.currentId, dock.selectedRow, 1)
                }
                DockButton {
                    id: dataButton
                    iconName: "file-import"
                    tip: qsTr("Live text data")
                    enabled: dock.hasRows
                    onClicked: {
                        dataMenu.items = [
                            { icon: "file-import", label: qsTr("Import data…"),
                              run: () => { dataImportDialog.append = false; dataImportDialog.open() } },
                            { icon: "file-import", label: qsTr("Append data…"),
                              run: () => { dataImportDialog.append = true; dataImportDialog.open() } },
                            { icon: "file-export", label: qsTr("Export data…"), run: () => dataExportDialog.open() }
                        ]
                        const p = dataButton.mapToItem(dock, 0, 0)
                        dataMenu.x = Math.min(p.x, dock.width - dataMenu.width - 4)
                        dataMenu.y = Math.max(0, p.y - dataMenu.implicitHeight - 4)
                        dataMenu.open()
                    }
                }
                RowMenu { id: dataMenu }
                DockButton {
                    id: sourcesButton
                    iconName: "database"
                    tip: qsTr("Data sources, table mapping and variables")
                    enabled: dock.selected !== null
                    textColor: dock.dataEnabled(dock.selected) ? Theme.accentText : enabled ? Theme.text : Theme.disabled
                    onClicked: {
                        dataMenu.items = dock.dataItems(dock.selected)
                        const p = sourcesButton.mapToItem(dock, 0, 0)
                        dataMenu.x = Math.min(p.x, dock.width - dataMenu.width - 4)
                        dataMenu.y = Math.max(0, p.y - dataMenu.implicitHeight - 4)
                        dataMenu.open()
                    }
                }
                DockButton {
                    id: persistenceButton
                    iconName: "stack-2"
                    tip: qsTr("Persistence between rows")
                    enabled: dock.hasRows
                    textColor: !enabled ? Theme.disabled : dock.textPersistence ? Theme.accentBright
                             : dock.backgroundPersistence ? Theme.accentText : Theme.text
                    onClicked: {
                        dataMenu.items = dock.persistenceItems().concat(["-",
                            { icon: "eye", label: qsTr("Select a row before cue"), checked: dock.view.selectBeforeCue,
                              run: () => dock.setView({ selectBeforeCue: !dock.view.selectBeforeCue }) }])
                        const p = persistenceButton.mapToItem(dock, 0, 0)
                        dataMenu.x = Math.min(p.x, dock.width - dataMenu.width - 4)
                        dataMenu.y = Math.max(0, p.y - dataMenu.implicitHeight - 4)
                        dataMenu.open()
                    }
                }
                Item { Layout.fillWidth: true }
                DockButton {
                    visible: parent.width > 400
                    iconName: "move-up"
                    tip: qsTr("Cue the previous row")
                    enabled: dock.hasRows && dock.canCue
                    onClicked: dock.step(-1)
                }
                DockButton {
                    visible: parent.width > 400
                    iconName: "move-down"
                    tip: qsTr("Cue the next row")
                    enabled: dock.hasRows && dock.canCue
                    onClicked: dock.step(1)
                }
                DockButton {
                    id: playlistButton
                    iconName: "playlist"
                    tip: dock.playlist ? qsTr("Stop the playlist") : qsTr("Playlist: take the rows one after another")
                    enabled: dock.hasRows && dock.canCue
                    checkable: true
                    checked: dock.playlist
                    textColor: dock.playlist ? dock.queuedColor : enabled ? Theme.text : Theme.disabled
                    onClicked: dock.playlist ? dock.stopPlaylist() : dock.startPlaylist()
                    /* Right-click: the playlist's settings. */
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: playlistMenu.open()
                    }
                }
                DockButton {
                    iconName: "settings"
                    tip: qsTr("Playlist settings")
                    enabled: dock.hasRows
                    onClicked: playlistMenu.visible ? playlistMenu.close() : playlistMenu.open()
                    Popup {
                        id: playlistMenu
                        x: parent.width - width
                        y: -height - 4
                        width: 250
                        padding: 6
                        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
                        contentItem: Column {
                            spacing: 0
                            NumberField {
                                width: playlistMenu.width - 24
                                x: 10
                                height: 34
                                label: qsTr("Hold each row")
                                suffix: "s"
                                value: dock.view.playlistHold
                                onCommitted: (v) => dock.setView({ playlistHold: Math.max(1, Math.min(3600, v)) })
                            }
                            SelectableRow {
                                width: playlistMenu.width - 12
                                iconName: dock.view.playlistLoop ? "check" : "repeat"
                                label: qsTr("Loop")
                                selected: dock.view.playlistLoop
                                onClicked: dock.setView({ playlistLoop: !dock.view.playlistLoop })
                            }
                            SelectableRow {
                                width: playlistMenu.width - 12
                                iconName: dock.view.playlistReverse ? "check" : "arrows-shuffle"
                                label: qsTr("Reverse order")
                                selected: dock.view.playlistReverse
                                onClicked: dock.setView({ playlistReverse: !dock.view.playlistReverse })
                            }
                        }
                    }
                }
                DockButton {
                    text: parent.width > 340 ? qsTr("Take") : ""
                    iconName: "cue"
                    tip: qsTr("Cue the selected row to program")
                    enabled: dock.canCue && (!dock.hasRows || dock.selectedRow >= 0)
                    textColor: enabled ? dock.queuedColor : Theme.disabled
                    onClicked: dock.takeRow(dock.hasRows ? dock.selectedRow : 0)
                }
            }
        }
        }
    }
}
