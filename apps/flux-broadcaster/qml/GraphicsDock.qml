import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* Graphics: the Flux Motion titles, laid out and worked like the Flux Motion
 * dock in OBS (the same buttons, in the same places, with the same menus).
 *
 * Titles: in the header, as the Scenes dock's, View, visible titles only,
 * Delete and Add (menu); then search, the list and the status line. The rest
 * of a title's actions are in its context menu.
 *
 * Live Text Cues: in the header Move up, Move down, Import (data, external
 * data), Settings, Delete and Add row; one row per cue with its cue button,
 * check box and values; under them Playlist (hold for its settings), countdown
 * and Persistence (hold for its settings).
 *
 * Cue Preview: a section of its own, with "select a row before cue" and
 * "show cue preview". Cue states use the dock's colours: red on air, green
 * queued, yellow while the outro plays. The view is kept in layouts.json
 * ("views.graphics"). */
Panel {
    id: dock
    title: qsTr("Graphics")
    property var manager

    readonly property var view: Object.assign({ mode: "grid", gridSize: 90, listSize: 32, visibleOnly: false, 
                                                columnWidths: ({}),
                                                playlistHold: 5, playlistLoop: false, playlistReverse: false,
                                                playlistRestartOnActive: false, playlistStopOnInactive: false,
                                                linesPerRow: 1,
                                                cuePreview: false, selectBeforeCue: false },
                                              (manager && manager.views && manager.views.graphics) || {})
    readonly property string mode: ["list", "thumbs", "grid"].indexOf(view.mode) >= 0 ? view.mode : "grid"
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
            if (view.visibleOnly && !g.shown) continue
            if (filter !== "" && (g.name || "").toLowerCase().indexOf(filter) < 0) continue
            result.push(i)
        }
        return result
    }
    readonly property var selected: {
        for (let i = 0; i < graphics.length; ++i)
            if (graphics[i].id === selectedId)
                return graphics[i]
        return (shown.length > 0 && graphics[shown[0]]) || null
    }
    readonly property string currentId: selected ? selected.id : ""
    readonly property var columns: selected && selected.columns ? selected.columns : []
    readonly property var cells: selected && selected.cells ? selected.cells : []
    readonly property string kinds: selected && selected.kinds ? selected.kinds : ""
    readonly property int rowCount: selected && selected.rows ? selected.rows.length : 0
    readonly property bool hasRows: columns.length > 0
    readonly property bool canCue: selected !== null && selected.inCollection

    /* The Flux Motion dock's cue colours (live_cue_state_color), as the theme has them. */
    readonly property color onAirColor: Theme.cueOnAir
    readonly property color queuedColor: Theme.cueQueued
    readonly property color endingColor: Theme.cueEnding
    readonly property color idleColor: Theme.cueIdle

    /* What a title is (the OBS dock's badge icons) and how many scene
     * windows it has, from the Graphics server. */
    function typeIcon(g) { return (g && g.meta && g.meta.typeIcon) || "" }
    function windowCount(g) { return g && g.meta && g.meta.masks ? g.meta.masks.length : 0 }
    function typeTip(g) {
        const names = { "title-type-text": qsTr("Text graphic"), "title-type-graphic": qsTr("Graphic"),
                        "title-type-mask": qsTr("Mask"), "title-type-stinger": qsTr("Stinger"),
                        "title-type-virtual-set": qsTr("Virtual set") }
        return names[typeIcon(g)] || ""
    }
    function titleState(t) {
        if (!t) return ""
        if (t.ending) return "ending"
        if (t.active) return "onair"
        if (t.pending) return "queued"
        return ""
    }
    /* A title on air that changed since the row was cued: its cue button
     * blinks as a reload, and a click cues the row again with the changes. */
    function needsReload(g) { return !!g && g.active === true && g.ending !== true && g.changes === true }
    property bool blink: false
    Timer {
        interval: 500
        repeat: true
        running: dock.needsReload(dock.selected)
        onTriggered: dock.blink = !dock.blink
        onRunningChanged: dock.blink = false
    }
    /* Cues the row again with the changes: the server hands the row over to
     * itself, with the title's playback mode and the persistence setting. */
    function reloadRowOnAir(row) {
        stopPlaylist()
        selectedRow = row
        EngineController.cueGraphic(currentId, hasRows ? row : -1, true)
    }
    function stateColor(state) {
        return state === "ending" ? endingColor : state === "onair" ? onAirColor
             : state === "queued" ? queuedColor : idleColor
    }
    function rowState(row) {
        /* Cued without a row (on activation): the title shows its first. */
        if (!selected || Math.max(0, selected.row) !== row) return ""
        return titleState(selected)
    }
    function clock(seconds) {
        const s = Math.max(0, seconds)
        const m = Math.floor(s / 60)
        const rest = s - m * 60
        return m + ":" + (rest < 10 ? "0" : "") + rest.toFixed(1)
    }
    /* Titles picked with Ctrl or Shift: more than one only deletes. */
    property var picked: []
    readonly property var pickedIds: picked.length > 1 ? picked : (currentId !== "" ? [currentId] : [])
    readonly property bool single: pickedIds.length === 1
    function select(id) {
        selectedId = id
        picked = [id]
        clearRows()
    }
    /* Dragging titles onto the Sources dock adds them to the scene. */
    readonly property string dragMime: "application/x-flux-graphic"
    function dragPayload(id) {
        return (pickedIds.indexOf(id) >= 0 ? pickedIds : [id]).join("\n")
    }
    function pick(id, modifiers) {
        if (modifiers & Qt.ControlModifier) {
            const next = pickedIds.slice()
            const at = next.indexOf(id)
            if (at >= 0 && next.length > 1) next.splice(at, 1)
            else if (at < 0) next.push(id)
            selectedId = next.indexOf(id) >= 0 ? id : next[0]
            picked = next
            clearRows()
        } else if (modifiers & Qt.ShiftModifier) {
            const ids = shown.map(i => graphics[i].id)
            const a = ids.indexOf(currentId), b = ids.indexOf(id)
            if (a < 0 || b < 0) { select(id); return }
            picked = ids.slice(Math.min(a, b), Math.max(a, b) + 1)
            clearRows()
        } else
            select(id)
    }

    /* Rows: the highlighted ones, and the checked ones (which win). */
    property var highlighted: []
    property var checkedRows: []
    property int armedRow: -1 // "select a row before cue": the row in preview
    function clearRows() {
        selectedRow = -1
        highlighted = []
        checkedRows = []
        armedRow = -1
    }
    readonly property var actionRows: {
        const rows = checkedRows.length > 0 ? checkedRows.slice()
                   : highlighted.length > 0 ? highlighted.slice() : selectedRow >= 0 ? [selectedRow] : []
        return rows.filter(r => r < rowCount).sort((a, b) => a - b)
    }
    function selectRow(row, modifiers) {
        if (modifiers & Qt.ControlModifier) {
            const next = highlighted.slice()
            const at = next.indexOf(row)
            if (at >= 0) next.splice(at, 1)
            else next.push(row)
            highlighted = next
        } else if (modifiers & Qt.ShiftModifier && selectedRow >= 0) {
            const next = []
            for (let i = Math.min(row, selectedRow); i <= Math.max(row, selectedRow); ++i)
                next.push(i)
            highlighted = next
            return
        } else
            highlighted = [row]
        selectedRow = row
    }
    function toggleChecked(row) {
        const next = checkedRows.slice()
        const at = next.indexOf(row)
        if (at >= 0) next.splice(at, 1)
        else next.push(row)
        checkedRows = next
    }
    function refreshed(done) {
        return (ok, r) => {
            EngineController.refreshMotionTitles()
            if (done) done(ok, r)
        }
    }
    function addRow() {
        const rows = actionRows
        calls.call("row-add", [currentId, rows.length === 1 ? rows[0] : -1, "end"], refreshed((ok, r) => {
            if (!ok) return
            checkedRows = []
            highlighted = [parseInt(r)]
            selectedRow = parseInt(r)
        }))
    }
    function deleteRows() {
        const rows = actionRows
        for (let i = rows.length - 1; i >= 0; --i)
            EngineController.deleteCueRow(currentId, rows[i])
        clearRows()
    }
    function moveRow(delta) {
        if (actionRows.length === 0) return
        const row = actionRows[0]
        if (row + delta < 0 || row + delta >= rowCount) return
        EngineController.moveCueRow(currentId, row, delta)
        checkedRows = []
        highlighted = [row + delta]
        selectedRow = row + delta
    }
    function clearAllCues() {
        const empty = []
        for (let r = 0; r < rowCount; ++r)
            empty.push((cells[r] || []).map(() => ""))
        calls.call("rows-set", [currentId, false, empty], refreshed())
    }
    function takeRow(row) {
        if (!selected) return false
        selectedRow = row
        return EngineController.cueGraphic(selected.id, hasRows ? row : -1)
    }
    /* A row's cue button: the row on air or queued is uncued; with "select
     * a row before cue" the first click previews the row, the second takes. */
    function cueClick(row) {
        const state = hasRows ? rowState(row) : titleState(selected)
        if (state === "onair" && needsReload(selected)) {
            reloadRowOnAir(row)
            return
        }
        if (state === "onair" || state === "queued") {
            stopPlaylist()
            EngineController.uncueGraphic(currentId)
            return
        }
        if (view.selectBeforeCue && armedRow !== row) {
            armedRow = row
            selectRow(row, 0)
            return
        }
        armedRow = -1
        takeRow(row)
    }
    function stateText(g) {
        if (!g.inCollection) return qsTr("Not in this scene collection")
        if (!g.inProgram) return qsTr("Not in the program scene")
        return g.status || ""
    }

    /* ── column widths, kept per title ── */
    property var dragWidths: null // while a column border is dragged
    function columnWidth(column, tableWidth) {
        const own = dragWidths || view.columnWidths[currentId] || []
        if (own[column] > 0) return own[column]
        const count = hasRows ? columns.length : 1
        return Math.max(110, Math.floor((tableWidth - 88) / Math.max(1, count)))
    }
    /* Number, cue button and check box: they do not scroll with the columns. */
    readonly property int fixedWidth: hasRows ? 84 : 58
    function tableWidth(available) {
        let width = 88
        const count = hasRows ? columns.length : 1
        for (let i = 0; i < count; ++i)
            width += columnWidth(i, available)
        return Math.max(available, width)
    }
    function resizeColumn(column, width, available) {
        const count = hasRows ? columns.length : 1
        const next = []
        for (let i = 0; i < count; ++i)
            next.push(columnWidth(i, available))
        next[column] = Math.max(50, Math.round(width))
        dragWidths = next
    }
    function keepColumns() {
        if (!dragWidths) return
        const all = Object.assign({}, view.columnWidths)
        all[currentId] = dragWidths
        setView({ columnWidths: all })
        dragWidths = null
    }

    /* ── a cell's own menu, as in the Flux Motion dock ── */
    function textItems(editor) {
        const some = editor.selectedText !== ""
        return [
            { icon: "undo", label: qsTr("Undo"), enabled: editor.canUndo, run: () => editor.undo() },
            { icon: "redo", label: qsTr("Redo"), enabled: editor.canRedo, run: () => editor.redo() },
            "-",
            { icon: "scissors", label: qsTr("Cut"), enabled: some, run: () => editor.cut() },
            { icon: "copy", label: qsTr("Copy"), enabled: some, run: () => editor.copy() },
            { icon: "clipboard", label: qsTr("Paste"), enabled: editor.canPaste, run: () => editor.paste() },
            { icon: "remove", label: qsTr("Delete"), enabled: some, run: () => editor.remove(editor.selectionStart, editor.selectionEnd) },
            "-",
            { icon: "select-all", label: qsTr("Select all"), enabled: editor.length > 0, run: () => editor.selectAll() }
        ]
    }
    function cellMenu(anchor, x, y, row, column, editor) {
        calls.call("cell-info", [currentId, row, column], (found, info) => {
            calls.call("vars-get", [], (ok, data) => {
                const variables = ok ? data.variables || [] : []
                const sources = ok ? data.sources || [] : []
                const managed = found && info.state === "table"
                let items = []
                if (editor && !managed)
                    items = textItems(editor).concat(["-",
                        { icon: "variable", label: qsTr("Insert Variable"), enabled: variables.length > 0,
                          run: () => Qt.callLater(dock.variableMenu, anchor, x, y, editor, variables) },
                        { icon: "add", label: qsTr("New Variable..."), run: () => variablesWindow.edit() },
                        "-"])
                else if (!editor && !managed)
                    items = [{ icon: "photo", label: qsTr("Choose image…"), run: () => dock.chooseImage(row, column) }, "-"]
                if (found) {
                    if (managed)
                        items.push({ icon: "table", label: qsTr("Externally managed table value"), enabled: false, run: () => {} }, "-",
                                   { icon: "edit", label: qsTr("Convert to editable value"),
                                     run: () => calls.call("cell-detach", [dock.currentId, row, column], dock.refreshed()) })
                    else {
                        items.push({ icon: "link", label: qsTr("Bind external data…"), enabled: sources.length > 0,
                                     run: () => bindPopup.start(row, column, sources, info) })
                        if (info.state === "bound")
                            items.push({ icon: "unlink", label: qsTr("Remove external binding"),
                                         run: () => calls.call("cell-bind", [dock.currentId, row, column, "", ""], dock.refreshed()) })
                        if (info.state === "detached")
                            items.push({ icon: "restart", label: qsTr("Restore table managed value"),
                                         run: () => calls.call("cell-restore", [dock.currentId, row, column], dock.refreshed()) })
                    }
                }
                if (items.length > 0 && items[items.length - 1] === "-")
                    items.pop()
                dock.openMenu(anchor, items, x, y)
            })
        })
    }
    function variableMenu(anchor, x, y, editor, variables) {
        openMenu(anchor, variables.slice(0, 20).map(v => ({
            icon: "variable", label: v.name, run: () => editor.insert(editor.cursorPosition, "{!" + v.name + "!}")
        })), x, y)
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
    property double nextDue: 0
    property string countdown: ""
    Timer {
        interval: 200
        repeat: true
        running: dock.playlist
        triggeredOnStart: true
        onTriggered: {
            const left = Math.max(0, (dock.nextDue - Date.now()) / 1000)
            dock.countdown = left.toFixed(left < 10 ? 1 : 0) + "s"
        }
    }
    function stopPlaylist() {
        playlist = false
        playlistTimer.stop()
    }
    Timer {
        id: playlistTimer
        interval: Math.max(0.5, dock.view.playlistHold) * 1000
        repeat: true
        onRunningChanged: if (running) dock.nextDue = Date.now() + interval
        onTriggered: {
            dock.nextDue = Date.now() + interval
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
    /* As in the Flux Motion dock: the playlist may stop when its title leaves
     * the program, and start again from the top when it comes back. */
    readonly property bool selectedInProgram: selected !== null && selected.inProgram === true
    property string programTitle: ""   // whose inProgram was last seen
    property string playedTitle: ""    // the title the playlist ran last
    onSelectedInProgramChanged: {
        if (programTitle !== currentId) {
            programTitle = currentId
            return
        }
        if (!selectedInProgram && playlist && view.playlistStopOnInactive)
            stopPlaylist()
        else if (selectedInProgram && view.playlistRestartOnActive && playedTitle === currentId) {
            stopPlaylist()
            selectedRow = -1
            Qt.callLater(startPlaylist)
        }
    }
    onPlaylistChanged: if (playlist) { playedTitle = playlistTitle; programTitle = playlistTitle }

    Component.onCompleted: {
        EngineController.refreshMotionTitles()
        loadPersistence()
    }
    /* The variables' values, as the OBS dock shows them: a {!NAME!} in a cue
     * cell reads as the variable's current value, in italics. Editing shows
     * the authored text. */
    property var varValues: ({})
    function loadVariables() {
        calls.call("vars-get", [], (ok, data) => {
            if (!ok) return
            const map = {}
            for (const v of data.variables || []) {
                const key = String(v.name).trim().toLowerCase()
                if (!(key in map) || v.scope !== "global")
                    map[key] = String(v.current === undefined ? "" : v.current)
            }
            varValues = map
        })
    }
    function escapeHtml(t) {
        return t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }
    function hasVariable(t) { return t.indexOf("{!") >= 0 }
    function styledLine(t) {
        let out = "", at = 0
        const re = /\{!([^!]*)!\}/g
        let m
        while ((m = re.exec(t)) !== null) {
            const key = m[1].trim().toLowerCase()
            if (!(key in varValues)) continue
            out += escapeHtml(t.slice(at, m.index)) + "<i>" + escapeHtml(varValues[key]) + "</i>"
            at = m.index + m[0].length
        }
        return out + escapeHtml(t.slice(at))
    }
    onCellsChanged: if (hasRows) Qt.callLater(loadVariables)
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
        if (what === "details") detailsPopup.start(g, false)
        else if (what === "data") dataWindow.edit(g.id)
        else if (what === "mapping") mappingWindow.edit(g.id)
        else if (what === "variables") variablesWindow.edit()
        else if (what === "templates") templateWindow.edit()
        else if (what === "live") detachLiveText(true)
        else if (what === "preview") { setView({ selectBeforeCue: true, cuePreview: true }); armedRow = 0 }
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
            { icon: "photo", label: qsTr("Background persistence"), checked: dock.backgroundPersistence,
              run: () => dock.setPersistence(!dock.backgroundPersistence, dock.textPersistence) },
            { icon: "text", label: qsTr("Text persistence"), checked: dock.textPersistence, enabled: dock.backgroundPersistence,
              run: () => dock.setPersistence(dock.backgroundPersistence, !dock.textPersistence) }
        ]
    }

    /* ── Cue preview: the selected row at the title's hold point ── */
    property string previewImage: ""
    property string previewTallImage: "" // the 9:16 design's, where the title has one
    property string previewKey: ""
    readonly property bool previewTall: !!(selected && selected.meta && selected.meta.portrait)
    readonly property int previewRow: view.selectBeforeCue ? armedRow : -1
    readonly property string wantedPreview: view.cuePreview && selected && previewRow >= 0
                                            ? selected.id + "/" + previewRow + "/" + previewTall + "/" + JSON.stringify(cells[previewRow] || []) : ""
    onWantedPreviewChanged: previewTimer.restart()
    Timer {
        id: previewTimer
        interval: 150
        onTriggered: {
            const wanted = dock.wantedPreview
            if (wanted === "") { dock.previewImage = ""; dock.previewTallImage = ""; dock.previewKey = ""; return }
            if (wanted === dock.previewKey) return
            calls.call("preview-image", [dock.selected.id, dock.previewRow, 640], (ok, png) => {
                if (wanted !== dock.wantedPreview) return
                dock.previewKey = wanted
                dock.previewImage = ok && png !== "" ? "data:image/png;base64," + png : ""
            })
            if (!dock.previewTall) { dock.previewTallImage = ""; return }
            calls.call("preview-image", [dock.selected.id, dock.previewRow, 360, "portrait"], (ok, png) => {
                if (wanted !== dock.wantedPreview) return
                dock.previewTallImage = ok && png !== "" ? "data:image/png;base64," + png : ""
            })
        }
    }

    /* ── Windows ── */
    DataSourcesWindow { id: dataWindow }
    TableMappingWindow { id: mappingWindow }
    VariablesWindow { id: variablesWindow }
    TemplateLibraryWindow { id: templateWindow; onAdded: (id) => dock.pendingSelect = id }
    function dataEnabled(g) { return !!(g && g.meta && g.meta.dataEnabled) }
    readonly property bool usesData: !!(selected && selected.meta && selected.meta.usesData)
    readonly property bool hasData: selected !== null && (hasRows || usesData)
    property string notice: ""
    Timer { id: noticeTimer; interval: 4000; onTriggered: dock.notice = "" }
    function say(text) {
        notice = text
        noticeTimer.restart()
    }
    function refreshData() {
        calls.call("data-refresh", [""])
        say(qsTr("External data refreshed"))
    }
    function dataSourcesItems() {
        const on = dataEnabled(selected)
        return [
            { icon: "fxm-import", label: qsTr("Import data"), run: () => { dataImportDialog.append = false; dataImportDialog.open() } },
            { icon: "fxm-import", label: qsTr("Import and append data"),
              run: () => { dataImportDialog.append = true; dataImportDialog.open() } },
            { icon: "fxm-export", label: qsTr("Export data"), run: () => dataExportDialog.open() },
            "-",
            { icon: "fxm-import", label: qsTr("Populate from external table"), run: () => mappingWindow.edit(dock.currentId) },
            "-",
            { icon: "fxm-globe", label: on ? qsTr("Disable external data source") : qsTr("Enable external data source"),
              run: () => calls.call("data-enabled", [dock.currentId, !on], dock.refreshed()) },
            { icon: "fxm-globe", label: qsTr("External data source settings"), run: () => dataWindow.edit(dock.currentId) },
            { icon: "fxm-globe", label: qsTr("Refresh external data"), run: () => dock.refreshData() },
            "-",
            { icon: "fxm-edit", label: qsTr("Variables"), run: () => variablesWindow.edit() }
        ]
    }
    function playlistItems() {
        const toggle = (key) => () => { const change = {}; change[key] = !dock.view[key]; dock.setView(change) }
        return [
            { icon: "repeat", label: qsTr("Loop"), checked: view.playlistLoop, run: toggle("playlistLoop") },
            { icon: "undo", label: qsTr("Reverse order"), checked: view.playlistReverse, run: toggle("playlistReverse") },
            { icon: "restart", label: qsTr("Restart on source active"), checked: view.playlistRestartOnActive, run: toggle("playlistRestartOnActive") },
            { icon: "stop", label: qsTr("Stop on source inactive"), checked: view.playlistStopOnInactive, run: toggle("playlistStopOnInactive") },
            "-",
            { spin: true, icon: "clock", label: qsTr("Hold seconds"), suffix: "s", value: view.playlistHold,
              min: 1, max: 3600,
              commit: (v) => dock.setView({ playlistHold: v }) }
        ]
    }
    function settingsItems() {
        return [
            { icon: "transition", label: qsTr("Uncue before scene transition"), checked: EngineController.uncueEnabled,
              run: () => EngineController.uncueEnabled = !EngineController.uncueEnabled },
            "-",
            { spin: true, icon: "text", label: qsTr("Live text lines per row"), value: view.linesPerRow,
              min: 1, max: 8,
              commit: (v) => dock.setView({ linesPerRow: v }) },
            "-",
            { icon: "cue", label: qsTr("Select row before cue"), checked: view.selectBeforeCue,
              run: () => { dock.armedRow = -1; dock.setView({ selectBeforeCue: !dock.view.selectBeforeCue }) } },
            { icon: "eye", label: qsTr("Show cue preview"), checked: view.cuePreview, enabled: view.selectBeforeCue === true,
              run: () => dock.setView({ cuePreview: !dock.view.cuePreview }) },
            { icon: "fxm-list-view", label: qsTr("Open Live Text columns window"), checked: dock.liveDetached,
              enabled: dock.hasRows || dock.liveDetached, run: () => dock.detachLiveText(!dock.liveDetached) }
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

    /* ── The live text: in the Live Text Cues dock, or a window of its own ── */
    property Item cuesHost
    property Item cuesToolsHost
    property bool liveDetached: false
    function placeCues() {
        cueTools.parent = liveDetached ? liveWindowTools : cuesToolsHost
        cues.parent = liveDetached ? liveWindowFrame : cuesHost
        detachedNote.parent = cuesHost
    }
    onCuesHostChanged: if (cuesHost && cuesToolsHost) placeCues()
    onCuesToolsHostChanged: if (cuesHost && cuesToolsHost) placeCues()
    function detachLiveText(on) {
        if (on === liveDetached) return
        liveDetached = on
        placeCues()
        if (on) liveWindow.open()
        else liveWindow.close()
    }
    FluxWindow {
        id: liveWindow
        title: dock.selected ? qsTr("Live text · %1").arg(dock.selected.name) : qsTr("Live text")
        width: 900
        height: 560
        minimumWidth: 420
        minimumHeight: 240
        escapeCloses: false
        windowContent: Item {
            Row {
                id: liveWindowTools
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: 4
                spacing: 2
            }
            Item {
                id: liveWindowFrame
                anchors.fill: parent
                anchors.topMargin: 36
            }
        }
        onClosed: dock.detachLiveText(false)
    }

    /* From the right: Add, Remove, Visibility, View, as the Scenes dock. */
    actions: [
        FluxButton {
            id: viewButton
            iconName: dock.mode === "grid" ? "view-grid" : dock.mode === "thumbs" ? "view-thumbs" : "view-list"
            compact: true; tone: "transparent"
            ToolTip.visible: hovered && !viewMenu.visible; ToolTip.text: qsTr("View")
            onClicked: viewMenu.visible ? viewMenu.close() : viewMenu.open()
        }
    ]
    toolbar: [
        FluxButton {
            iconName: "visible"; compact: true; tone: "transparent"
            checked: dock.view.visibleOnly === true
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Show only graphics used by currently visible or active sources")
            onClicked: dock.setView({ visibleOnly: !dock.view.visibleOnly })
        },
        FluxButton {
            iconName: "remove"; compact: true; tone: "transparent"; enabled: dock.selected !== null
            ToolTip.visible: hovered; ToolTip.text: qsTr("Delete")
            onClicked: dock.deleteTitles()
        },
        FluxButton {
            id: addTitleButton
            iconName: "add"; compact: true; tone: "transparent"
            ToolTip.visible: hovered; ToolTip.text: qsTr("Add a blank graphic or create one from a template")
            onClicked: dock.openMenu(addTitleButton, dock.addItems())
        }
    ]

    /* View options, under the view button, as the Scenes dock's. */
    Popup {
        id: viewMenu
        margins: 4
        x: dock.width - width - 4
        y: 4
        width: 230
        padding: 6
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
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
                    from: dock.mode === "grid" ? 90 : 28
                    to: dock.mode === "grid" ? 300 : 110
                    value: dock.mode === "grid" ? dock.view.gridSize : dock.view.listSize
                    onMoved: dock.setView(dock.mode === "grid" ? { gridSize: value } : { listSize: value })
                }
            }
        }
    }

    /* The live text's buttons, in its header (placeCues). */
    Row {
        id: cueTools
        spacing: 2
        visible: parent !== dock.bodyItem
        DockButton {
            iconName: "settings"
            tip: qsTr("Configure live text cue table display settings")
            enabled: dock.selected !== null
            instantMenu: true
            menuItems: () => dock.settingsItems()
        }
        DockButton { iconName: "remove"; tip: qsTr("Delete the selected cue rows")
                     enabled: dock.hasRows && dock.actionRows.length > 0; onTapped: dock.deleteRows() }
        DockButton { iconName: "move-down"; tip: qsTr("Move cue down")
                     enabled: dock.hasRows && dock.actionRows.length > 0 && dock.actionRows[0] < dock.rowCount - 1
                     onTapped: dock.moveRow(1) }
        DockButton { iconName: "move-up"; tip: qsTr("Move cue up")
                     enabled: dock.hasRows && dock.actionRows.length > 0 && dock.actionRows[0] > 0
                     onTapped: dock.moveRow(-1) }
        DockButton {
            iconName: "file-import"
            tip: qsTr("Import: data and external data")
            enabled: dock.hasData
            textColor: dock.dataEnabled(dock.selected) ? dock.queuedColor : Theme.text
            instantMenu: true
            menuItems: () => dock.dataSourcesItems()
        }
        DockButton { iconName: "add"; tip: qsTr("Add a cue row"); enabled: dock.hasRows; onTapped: dock.addRow() }
    }

    /* A dock toolbar button. menuItems: a menu that opens on click
     * (instantMenu), or by holding the button or right-clicking it, like the
     * Flux Motion dock's long-press buttons. */
    component DockButton: FluxButton {
        id: button
        property string tip
        property var menuItems: null
        property bool instantMenu: false
        property bool lit: false      // checked: filled
        property bool outlined: false // half on: framed
        property bool held: false
        signal tapped()
        compact: true
        tone: "transparent"
        leftPadding: text ? 8 : 6
        rightPadding: text ? 8 : 6
        opacity: enabled ? 1 : 0.35
        ToolTip.visible: hovered && tip !== ""
        ToolTip.text: tip
        ToolTip.delay: 500
        background: Rectangle {
            radius: Theme.radius
            color: button.lit ? Theme.selection : button.down ? Qt.darker(Theme.hover, 1.15)
                 : button.hovered ? Theme.hover : "transparent"
            border.color: button.lit || button.outlined ? Theme.accent : "transparent"
        }
        function openMenu() {
            if (menuItems) dock.openMenu(button, menuItems())
        }
        onPressedChanged: {
            if (pressed) {
                held = false
                if (menuItems && !instantMenu) holdTimer.restart()
            } else
                holdTimer.stop()
        }
        onClicked: {
            if (instantMenu) openMenu()
            else if (!held) tapped()
        }
        Timer {
            id: holdTimer
            interval: 250
            onTriggered: if (button.pressed) { button.held = true; button.openMenu() }
        }
        TapHandler {
            enabled: button.menuItems !== null
            acceptedButtons: Qt.RightButton
            onTapped: button.openMenu()
        }
    }
    component Separator: Rectangle {
        Layout.preferredWidth: 1
        Layout.preferredHeight: 18
        Layout.leftMargin: 3
        Layout.rightMargin: 3
        color: Theme.border
    }
    component CheckMark: Item {
        id: mark
        property bool checked: false
        signal toggle()
        Layout.preferredWidth: 26
        Layout.preferredHeight: 22
        Rectangle {
            anchors.centerIn: parent
            width: 14; height: 14; radius: Theme.r(3)
            color: mark.checked ? Theme.accent : Theme.input
            border.color: mark.checked ? Theme.accent : Theme.borderStrong
            FluxIcon { anchors.centerIn: parent; visible: mark.checked; name: "check"; size: 11; color: Theme.onAccent }
        }
        TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: mark.toggle() }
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
    /* A menu of rows: [{ icon, label, enabled, checked, run }] or "-" between groups. */
    component RowMenu: Popup {
        id: rowMenu
        property var items: []
        width: 290
        padding: 6
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: Column {
            spacing: 0
            Repeater {
                model: rowMenu.items
                delegate: Loader {
                    required property var modelData
                    width: rowMenu.width - 12
                    sourceComponent: modelData === "-" ? separatorItem : modelData.spin === true ? spinItem : rowItem
                    Component {
                        id: spinItem
                        RowLayout {
                            id: spin
                            width: rowMenu.width - 24
                            height: 34
                            spacing: 4
                            property real current: modelData.value // the items are a snapshot
                            function set(v) {
                                current = Math.max(modelData.min, Math.min(modelData.max, Math.round(v)))
                                modelData.commit(current)
                            }
                            FluxIcon { Layout.leftMargin: 10; name: modelData.icon || ""; size: 16; color: Theme.muted }
                            Text {
                                Layout.fillWidth: true
                                Layout.leftMargin: 2
                                text: modelData.label
                                color: Theme.muted
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                            }
                            StepButton { text: "−"; enabled: spin.current > modelData.min; onClicked: spin.set(spin.current - 1) }
                            NumberField {
                                compact: true
                                label: ""
                                Layout.preferredWidth: 60
                                suffix: modelData.suffix || ""
                                value: spin.current
                                onCommitted: (v) => spin.set(v)
                            }
                            StepButton { text: "+"; enabled: spin.current < modelData.max; onClicked: spin.set(spin.current + 1) }
                        }
                    }
                    Component {
                        id: separatorItem
                        Item { height: 7; Rectangle { anchors.centerIn: parent; width: parent.width; height: 1; color: Theme.border } }
                    }
                    Component {
                        id: rowItem
                        SelectableRow {
                            width: rowMenu.width - 12
                            height: 30
                            iconName: modelData.icon || ""
                            label: modelData.label
                            enabled: modelData.enabled !== false
                            opacity: enabled ? 1 : 0.4
                            onClicked: { rowMenu.close(); modelData.run() }
                            trailing: FluxSwitch { // shows the state; the row takes the click
                                visible: modelData.checked !== undefined
                                enabled: false
                                width: 36
                                spacing: 0
                                checked: modelData.checked === true
                            }
                        }
                    }
                }
            }
        }
    }
    component StepButton: AbstractButton {
        id: step
        implicitWidth: 26
        implicitHeight: 26
        autoRepeat: true
        opacity: enabled ? 1 : 0.4
        contentItem: Text {
            text: step.text
            color: Theme.bright
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize + 2
        }
        background: Rectangle {
            radius: Theme.r(4)
            color: step.down ? Theme.selection : step.hovered ? Theme.hover : Theme.input
            border.color: Theme.border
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
            radius: Theme.r(1.5)
            color: Theme.border
            Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: Theme.r(1.5); color: Theme.accent }
        }
        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: 12; height: 12; radius: Theme.r(6)
            color: slider.pressed ? Theme.handlePressed : Theme.handle
            border.color: Theme.handleBorder
        }
    }
    /* A title's stored screenshot; its border shows the cue state. */
    component GraphicThumb: Rectangle {
        id: thumb
        property var graphic: ({})
        readonly property string cueState: dock.titleState(graphic)
        color: Theme.gutter
        radius: Theme.r(3)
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
            radius: Theme.r(3)
        }
    }

    /* One menu for every button and context click, in whichever window the
     * anchor is (the live text may be in its own). */
    property var menuEditor: null // being edited under a cell's menu
    RowMenu {
        id: menu
        onClosed: {
            const editor = dock.menuEditor
            if (!editor) return
            Qt.callLater(() => {
                if (menu.visible || !editor) return
                dock.menuEditor = null
                editor.menuOpen = false
                if (editor.visible) editor.forceActiveFocus()
            })
        }
    }
    /* Without x and y the menu belongs to the button: under it (over it when
     * there is no room), left edges in line, or right edges at the window's
     * side. With them it opens at the pointer and flips around it. */
    function openMenu(anchor, items, x, y) {
        const host = anchor.Overlay.overlay
        const atButton = x === undefined
        menu.close()
        menu.parent = host
        menu.items = items
        /* From the items: the column has not laid its rows out yet. */
        const height = menu.topPadding + menu.bottomPadding
            + items.reduce((sum, i) => sum + (i === "-" ? 7 : i.spin === true ? 34 : 30), 0)
        const from = anchor.mapToItem(host, atButton ? 0 : x, atButton ? anchor.height : y)
        const left = from.x + menu.width <= host.width - 4 ? from.x
                   : from.x + (atButton ? anchor.width : 0) - menu.width
        const above = from.y - (atButton ? anchor.height : 0) - height
        const top = from.y + height <= host.height - 4 ? from.y : above
        menu.x = Math.max(4, Math.min(left, host.width - menu.width - 4))
        menu.y = Math.max(4, Math.min(top, host.height - height - 4))
        menu.open()
    }
    function addItems() {
        return [
            { icon: "add", label: qsTr("Add blank graphic"), run: () => EngineController.newGraphic("") },
            { icon: "template", label: qsTr("Add from templates library"), run: () => templateWindow.edit() },
            { icon: "file-import", label: qsTr("Import"), run: () => importDialog.open() }
        ]
    }

    function editTitle() { if (single) EngineController.editGraphic(currentId) }
    function addToScene() { if (single) EngineController.addGraphicToScene(currentId) }
    function duplicateTitle() { if (single) EngineController.duplicateGraphic(currentId) }
    function deleteTitles() { if (selected) deletePopup.start(graphics.filter(g => pickedIds.indexOf(g.id) >= 0)) }
    /* The title's context menu, as in the Flux Motion dock. */
    function openContextMenu(g, item, x, y) {
        if (pickedIds.indexOf(g.id) < 0)
            select(g.id)
        openMenu(item, [
            { icon: "fxm-edit", label: qsTr("Edit"), run: () => EngineController.editGraphic(g.id) },
            { icon: "fxm-add-to-scene", label: qsTr("Add to scene"), run: () => EngineController.addGraphicToScene(g.id) },
            "-",
            { icon: "fxm-duplicate", label: qsTr("Duplicate"), run: () => EngineController.duplicateGraphic(g.id) },
            { icon: "fxm-rename", label: qsTr("Edit Details"), run: () => detailsPopup.start(g, false) },
            { icon: "fxm-export", label: qsTr("Export"), run: () => detailsPopup.start(g, true) },
            "-",
            { icon: "fxm-delete", label: qsTr("Delete"), run: () => dock.deleteTitles() }
        ], x, y)
    }

    /* Title files dropped on the dock are imported, as in the Flux Motion dock. */
    DropArea {
        anchors.fill: parent
        onEntered: (drag) => drag.accepted = drag.hasUrls && EngineController.acceptsFiles(drag.urls, "graphics")
        onDropped: (drop) => EngineController.dropFiles(drop.urls, "graphics")
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import a graphic")
        nameFilters: [qsTr("Graphics and projects (*.fxm *.fxmt *.fxmp *.fxmproj)")]
        onAccepted: EngineController.importGraphic(selectedFile)
    }
    FileDialog {
        id: exportDialog
        property string titleId
        title: qsTr("Export the graphic")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "fxm"
        nameFilters: [qsTr("Graphic (*.fxm)")]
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

    component Field: TextField {
        id: field
        Layout.fillWidth: true
        color: Theme.bright
        selectByMouse: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: field.activeFocus ? Theme.accent : Theme.border }
    }
    component FieldLabel: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }

    /* Edit Details, and the same before an export. */
    Popup {
        id: detailsPopup
        property var graphic: ({})
        property bool forExport: false
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        padding: 14
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        function start(g, exporting) {
            graphic = g
            forExport = exporting
            const meta = g.meta || {}
            nameField.text = g.name
            descriptionField.text = meta.description || ""
            creatorField.text = meta.creator || ""
            dateField.text = meta.creationDate || new Date().toISOString().slice(0, 19) + "Z"
            categoryField.text = ""
            open()
            nameField.forceActiveFocus()
        }
        function save(done) {
            const id = graphic.id
            const details = { name: nameField.text, description: descriptionField.text,
                              creator: creatorField.text, creationDate: dateField.text }
            calls.call("details", [id, details], dock.refreshed((ok, r) => {
                if (!ok) { dock.say(r); return }
                if (done) done(id)
            }))
            close()
        }
        contentItem: ColumnLayout {
            spacing: 6
            SectionLabel { text: detailsPopup.forExport ? qsTr("Export template details") : qsTr("Edit template metadata") }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 140
                color: Theme.gutter
                radius: Theme.r(4)
                Image {
                    anchors.fill: parent
                    anchors.margins: 2
                    source: detailsPopup.graphic.thumbnail || ""
                    fillMode: Image.PreserveAspectFit
                    mipmap: true
                }
            }
            FieldLabel { text: qsTr("Graphic") }
            Field { id: nameField }
            FieldLabel { text: qsTr("Description") }
            TextArea {
                id: descriptionField
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: Theme.bright
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: descriptionField.activeFocus ? Theme.accent : Theme.border }
            }
            FieldLabel { text: qsTr("Creator") }
            Field { id: creatorField }
            FieldLabel { text: qsTr("Creation date") }
            Field { id: dateField }
            FieldLabel { visible: detailsPopup.forExport; text: qsTr("Template library category") }
            Field { id: categoryField; visible: detailsPopup.forExport }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton {
                    visible: detailsPopup.forExport
                    text: qsTr("Save in Template Library")
                    compact: true
                    enabled: nameField.text.trim() !== "" && categoryField.text.trim() !== ""
                    opacity: enabled ? 1 : 0.4
                    onClicked: {
                        const category = categoryField.text
                        detailsPopup.save((id) => calls.call("template-save", [id, category],
                            (ok, r) => dock.say(ok ? qsTr("Saved in the template library") : r)))
                    }
                }
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: detailsPopup.close() }
                FluxButton {
                    text: qsTr("Save")
                    compact: true
                    tone: Theme.accent
                    enabled: nameField.text.trim() !== ""
                    onClicked: detailsPopup.save(detailsPopup.forExport
                                                 ? (id) => { exportDialog.titleId = id; exportDialog.open() } : null)
                }
            }
        }
    }

    /* Delete, with the Flux Motion dock's choice to remove its sources too. */
    Popup {
        id: deletePopup
        property var graphics: []
        readonly property int sources: graphics.reduce((n, g) => n + (g.sources || []).length, 0)
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 380
        padding: 12
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        function start(list) { if (list.length === 0) return; graphics = list; removeSources.checked = false; open() }
        contentItem: ColumnLayout {
            spacing: 10
            Image {
                visible: deletePopup.graphics.length === 1 && !!deletePopup.graphics[0].thumbnail
                source: visible ? deletePopup.graphics[0].thumbnail : ""
                Layout.preferredWidth: 240
                Layout.preferredHeight: 135
                Layout.alignment: Qt.AlignHCenter
                fillMode: Image.PreserveAspectFit
                mipmap: true
            }
            SectionLabel {
                Layout.fillWidth: true
                text: deletePopup.graphics.length === 1 ? qsTr("Delete “%1”?").arg(deletePopup.graphics[0].name)
                                                         : qsTr("Delete %1 selected graphics?").arg(deletePopup.graphics.length)
            }
            FluxSwitch {
                id: removeSources
                visible: deletePopup.sources > 0
                text: qsTr("Delete sources containing it (%1)").arg(deletePopup.sources)
                onToggled: (on) => checked = on
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("No"); compact: true; onClicked: deletePopup.close() }
                FluxButton {
                    text: qsTr("Yes")
                    compact: true
                    tone: dock.onAirColor
                    onClicked: {
                        for (const g of deletePopup.graphics)
                            EngineController.deleteGraphic(g.id, removeSources.visible && removeSources.checked)
                        deletePopup.close()
                    }
                }
            }
        }
    }

    /* A cell bound to one field of a data source. */
    Popup {
        id: bindPopup
        property int row: -1
        property int column: -1
        property var sources: []
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 380
        padding: 12
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        function start(r, c, list, info) {
            row = r
            column = c
            sources = list
            sourceBox.currentIndex = Math.max(0, list.findIndex(s => s.id === info.source))
            fieldBox.currentIndex = Math.max(0, (list[sourceBox.currentIndex].fields || []).indexOf(info.field))
            open()
        }
        contentItem: ColumnLayout {
            spacing: 8
            SectionLabel { text: qsTr("Bind external data") }
            FieldLabel { text: qsTr("Source") }
            FormChoice { iconName: "database";
                id: sourceBox
                Layout.fillWidth: true
                model: bindPopup.sources.map(s => s.name)
                onActivated: fieldBox.currentIndex = 0
            }
            FieldLabel { text: qsTr("Field") }
            FormChoice { iconName: "table";
                id: fieldBox
                Layout.fillWidth: true
                model: (bindPopup.sources[sourceBox.currentIndex] || {}).fields || []
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: bindPopup.close() }
                FluxButton {
                    text: qsTr("Bind")
                    compact: true
                    tone: Theme.accent
                    enabled: fieldBox.currentIndex >= 0 && fieldBox.count > 0
                    onClicked: {
                        calls.call("cell-bind", [dock.currentId, bindPopup.row, bindPopup.column,
                                                 bindPopup.sources[sourceBox.currentIndex].id, fieldBox.currentText],
                                   dock.refreshed((ok, r) => { if (!ok) dock.say(r) }))
                        bindPopup.close()
                    }
                }
            }
        }
    }

    Popup {
        id: clearPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        padding: 12
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: ColumnLayout {
            spacing: 10
            SectionLabel { text: qsTr("Clear all live text cues") }
            Text {
                Layout.fillWidth: true
                text: qsTr("Every value of every row is emptied.")
                color: Theme.text
                wrapMode: Text.WordWrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("No"); compact: true; onClicked: clearPopup.close() }
                FluxButton { text: qsTr("Yes"); compact: true; tone: dock.onAirColor
                             onClicked: { dock.clearAllCues(); clearPopup.close() } }
            }
        }
    }

    /* ── Titles ── */
    ColumnLayout {
        id: titlesPane
        anchors.fill: parent
        spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.rightMargin: 4
                Layout.topMargin: 6
                spacing: 4
                TextField {
                    id: search
                    Layout.fillWidth: true
                    implicitHeight: 26
                    placeholderText: qsTr("Search graphics")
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
                        radius: Theme.r(4)
                        border.color: search.activeFocus ? Theme.accent : Theme.border
                    }
                    onTextChanged: dock.filter = text.toLowerCase()
                }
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
                    Keys.onDeletePressed: dock.deleteTitles()
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => {
                            if (!titleList.itemAt(point.position.x + titleList.contentX, point.position.y + titleList.contentY))
                                dock.openMenu(titleList, dock.addItems(), point.position.x, point.position.y)
                        }
                    }
                    delegate: Rectangle {
                        id: titleRow
                        required property int index
                        readonly property var graphic: dock.graphics[dock.shown[index]] || ({})
                        readonly property bool current: dock.pickedIds.indexOf(graphic.id) >= 0
                        readonly property string cueState: dock.titleState(graphic)
                        width: ListView.view.width
                        height: dock.mode === "thumbs" ? dock.view.listSize + 8 : 34
                        color: current ? Theme.selection
                             : titleHover.hovered ? Theme.hover
                             : index % 2 ? Theme.stripe : "transparent"
                        HoverHandler { id: titleHover }
                        DragHandler {
                            id: titleRowDrag
                            target: null
                            acceptedButtons: Qt.LeftButton
                            onActiveChanged: if (active && dock.pickedIds.indexOf(titleRow.graphic.id) < 0) dock.select(titleRow.graphic.id)
                        }
                        Drag.active: titleRowDrag.active
                        Drag.dragType: Drag.Automatic
                        Drag.supportedActions: Qt.CopyAction
                        Drag.mimeData: ({ "application/x-flux-graphic": dock.dragPayload(titleRow.graphic.id) })
                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onTapped: (point) => { titleList.forceActiveFocus(); dock.pick(titleRow.graphic.id, point.modifiers) }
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
                                visible: dock.mode === "thumbs"
                                graphic: titleRow.graphic
                                Layout.preferredHeight: dock.view.listSize
                                Layout.preferredWidth: Math.round(dock.view.listSize * 16 / 9)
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
                                    visible: text !== ""
                                    text: dock.stateText(titleRow.graphic)
                                    color: Theme.muted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                            }
                            Text {
                                visible: dock.windowCount(titleRow.graphic) > 0
                                text: qsTr("Scene windows: %1").arg(dock.windowCount(titleRow.graphic))
                                color: Theme.muted
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.smallFontSize
                            }
                            FluxIcon {
                                visible: dock.typeIcon(titleRow.graphic) !== ""
                                name: dock.typeIcon(titleRow.graphic)
                                size: 15
                                color: Theme.muted
                                HoverHandler { id: typeHover }
                                ToolTip.visible: typeHover.hovered
                                ToolTip.text: dock.typeTip(titleRow.graphic)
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
                    Keys.onDeletePressed: dock.deleteTitles()
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => {
                            if (!titleGrid.itemAt(point.position.x + titleGrid.contentX, point.position.y + titleGrid.contentY))
                                dock.openMenu(titleGrid, dock.addItems(), point.position.x, point.position.y)
                        }
                    }
                    delegate: Item {
                        id: tile
                        required property int index
                        readonly property var graphic: dock.graphics[dock.shown[index]] || ({})
                        readonly property bool current: dock.pickedIds.indexOf(graphic.id) >= 0
                        readonly property string cueState: dock.titleState(graphic)
                        width: titleGrid.cellWidth
                        height: titleGrid.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 2
                            radius: Theme.r(5)
                            color: tile.current ? Theme.selection : tileHover.hovered ? Theme.raised : "transparent"
                        }
                        HoverHandler { id: tileHover }
                        DragHandler {
                            id: tileDrag
                            target: null
                            acceptedButtons: Qt.LeftButton
                            onActiveChanged: if (active && dock.pickedIds.indexOf(tile.graphic.id) < 0) dock.select(tile.graphic.id)
                        }
                        Drag.active: tileDrag.active
                        Drag.dragType: Drag.Automatic
                        Drag.supportedActions: Qt.CopyAction
                        Drag.mimeData: ({ "application/x-flux-graphic": dock.dragPayload(tile.graphic.id) })
                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onTapped: (point) => { titleGrid.forceActiveFocus(); dock.pick(tile.graphic.id, point.modifiers) }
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
                        /* As the OBS dock's tiles: the type at the top left; a
                         * title with scene windows says how many instead. */
                        Rectangle {
                            visible: dock.windowCount(tile.graphic) === 0 && dock.typeIcon(tile.graphic) !== ""
                            anchors.left: tileThumb.left
                            anchors.top: tileThumb.top
                            anchors.margins: 3
                            width: 20; height: 20
                            radius: Theme.r(4)
                            color: "#96000000"
                            FluxIcon { anchors.centerIn: parent; name: dock.typeIcon(tile.graphic); size: 14; color: "#ffffff" }
                        }
                        Rectangle {
                            visible: dock.windowCount(tile.graphic) > 0
                            anchors.right: tileThumb.right
                            anchors.top: tileThumb.top
                            anchors.margins: 3
                            width: windowsText.implicitWidth + 10
                            height: windowsText.implicitHeight + 3
                            radius: Theme.r(4)
                            color: "#af000000"
                            Text {
                                id: windowsText
                                anchors.centerIn: parent
                                /* A tile too narrow for the words keeps the number. */
                                readonly property string words: qsTr("Scene windows: %1").arg(dock.windowCount(tile.graphic))
                                text: windowsMetrics.advanceWidth(words) + 16 > tileThumb.width
                                      ? String(dock.windowCount(tile.graphic)) : words
                                color: "#ffffff"
                                font.family: Theme.fontFamily
                                font.pixelSize: 10
                                FontMetrics { id: windowsMetrics; font: windowsText.font }
                            }
                        }
                        Text {
                            visible: tile.cueState === "onair" || tile.cueState === "ending"
                            anchors.right: tileThumb.right
                            anchors.bottom: tileThumb.bottom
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
                    text: EngineController.motionState === "loading" ? qsTr("Loading the graphics…")
                        : EngineController.motionState !== "" ? EngineController.motionState
                        : dock.graphics.length === 0 ? qsTr("No graphics yet: add one with +")
                        : dock.view.visibleOnly ? qsTr("No visible graphic matches")
                        : qsTr("No graphic matches")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                Layout.preferredHeight: 18
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: {
                        if (dock.notice !== "") return dock.notice
                        if (dock.pickedIds.length > 1) return qsTr("%1 graphics selected").arg(dock.pickedIds.length)
                        if (!dock.selected) return qsTr("No graphic selected")
                        const meta = dock.selected.meta
                        if (!meta || meta.layers === undefined) return ""
                        return qsTr("%1 layers  ·  %2s").arg(meta.layers).arg(Number(meta.duration).toFixed(1))
                    }
                    color: Theme.muted
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
        }

    /* ── Live text cues and the cue preview ── */
    ColumnLayout {
        id: detachedNote
        anchors.centerIn: parent
        width: parent ? parent.width - 24 : 0
        visible: dock.liveDetached
        spacing: 8
        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("The live text columns are in their own window.")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        FluxButton {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Show Live Text columns window")
            compact: true
            onClicked: liveWindow.open()
        }
    }
    SplitView {
        id: cues
        anchors.fill: parent
        /* Side by side in a wide, short dock. */
        orientation: width > height * 1.6 ? Qt.Horizontal : Qt.Vertical
        handle: Rectangle {
            implicitHeight: 5
            implicitWidth: 5
            color: SplitHandle.pressed ? Theme.accent : SplitHandle.hovered ? Theme.borderStrong : Theme.border
        }

        ColumnLayout {
            id: liveText
            SplitView.fillWidth: true
            SplitView.fillHeight: true
            SplitView.minimumHeight: 130
            SplitView.minimumWidth: 300
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 26
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                SectionLabel {
                    text: dock.selected ? dock.selected.name : qsTr("Live Text (select a graphic)")
                    Layout.fillWidth: true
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
            }

            /* Column headers: number, cue, check all, then one per exposed
             * value (or the title itself for a title without live text). */
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                color: Theme.raised
                clip: true
                RowLayout {
                    x: 4
                    height: parent.height
                    spacing: 0
                    Item { Layout.preferredWidth: 26 }
                    Item { Layout.preferredWidth: 28 }
                    CheckMark {
                        visible: dock.hasRows
                        checked: dock.rowCount > 0 && dock.checkedRows.length === dock.rowCount
                        onToggle: {
                            const all = []
                            if (dock.checkedRows.length !== dock.rowCount)
                                for (let i = 0; i < dock.rowCount; ++i) all.push(i)
                            dock.checkedRows = all
                        }
                    }
                }
                Item {
                x: dock.fixedWidth
                width: cueList.width - x - 4
                height: parent.height
                clip: true
                RowLayout {
                    x: -cueList.contentX
                    height: parent.height
                    width: dock.tableWidth(cueList.width) - dock.fixedWidth - 4
                    spacing: 0
                    Repeater {
                        model: dock.hasRows ? dock.columns : [qsTr("Graphic")]
                        delegate: Item {
                            id: heading
                            required property string modelData
                            required property int index
                            Layout.preferredWidth: dock.columnWidth(index, cueList.width)
                            Layout.fillHeight: true
                            Text {
                                anchors.fill: parent
                                anchors.rightMargin: 8
                                verticalAlignment: Text.AlignVCenter
                                text: heading.modelData + (dock.kinds[heading.index] === "s" ? "  ⋅ " + qsTr("every row") : "")
                                color: Theme.muted
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.smallFontSize
                                font.weight: Font.DemiBold
                            }
                            /* The column's border: drag it to resize. */
                            Rectangle {
                                anchors.right: parent.right
                                anchors.rightMargin: 3
                                width: 1
                                height: parent.height - 8
                                anchors.verticalCenter: parent.verticalCenter
                                color: grip.containsMouse || grip.pressed ? Theme.accent : Theme.borderStrong
                            }
                            MouseArea {
                                id: grip
                                anchors.right: parent.right
                                width: 8
                                height: parent.height
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SplitHCursor
                                property real from: 0
                                property real wide: 0
                                onPressed: (mouse) => { from = mapToItem(dock, mouse.x, 0).x; wide = heading.width }
                                onPositionChanged: (mouse) => {
                                    if (pressed)
                                        dock.resizeColumn(heading.index, wide + mapToItem(dock, mouse.x, 0).x - from, cueList.width)
                                }
                                onReleased: dock.keepColumns()
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
                }
            }

            ListView {
                id: cueList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.HorizontalAndVerticalFlick
                contentWidth: dock.tableWidth(width)
                ScrollBar.vertical: ScrollBar {}
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => {
                        if (!cueList.itemAt(point.position.x + cueList.contentX, point.position.y + cueList.contentY))
                            dock.openEmptyRowMenu(cueList, point.position.x, point.position.y)
                    }
                }
                ScrollBar.horizontal: ScrollBar { policy: cueList.contentWidth > cueList.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
                /* Shift and the wheel: across the columns. */
                WheelHandler {
                    parent: cueList
                    target: null
                    acceptedModifiers: Qt.ShiftModifier
                    onWheel: (event) => cueList.contentX = Math.max(0, Math.min(cueList.contentWidth - cueList.width,
                                            cueList.contentX - (event.angleDelta.y || event.angleDelta.x) * 0.75))
                }
                model: !dock.selected ? 0 : dock.hasRows ? dock.rowCount : 1
                currentIndex: dock.selectedRow
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                delegate: Rectangle {
                    id: cueRow
                    required property int index
                    readonly property string cueState: dock.hasRows ? dock.rowState(index) : dock.titleState(dock.selected)
                    readonly property bool reload: cueState === "onair" && dock.needsReload(dock.selected)
                    readonly property bool chosen: dock.highlighted.indexOf(index) >= 0 || dock.selectedRow === index
                    readonly property var values: dock.hasRows ? (dock.cells[index] || []) : [dock.selected ? dock.selected.name : ""]
                    width: cueList.contentWidth
                    height: Math.max(30, 12 + dock.view.linesPerRow * 17)
                    color: cueState === "onair" ? Qt.alpha(dock.onAirColor, 72 / 255)
                         : cueState === "queued" ? Qt.alpha(dock.queuedColor, 72 / 255)
                         : cueState === "ending" ? Qt.alpha(dock.endingColor, 88 / 255)
                         : chosen ? Theme.selection
                         : cueHover.hovered ? Theme.hover
                         : index % 2 ? Theme.stripe : "transparent"
                    HoverHandler { id: cueHover }
                    TapHandler {
                        onTapped: (point) => dock.selectRow(cueRow.index, point.modifiers)
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => dock.openRowMenu(cueRow.index, cueRow, point.position.x, point.position.y)
                    }
                    RowLayout {
                        x: cueList.contentX + 4
                        height: parent.height
                        spacing: 0
                        Text {
                            text: cueRow.index + 1
                            color: cueRow.cueState !== "" ? dock.stateColor(cueRow.cueState) : Theme.muted
                            horizontalAlignment: Text.AlignRight
                            Layout.preferredWidth: 22
                            Layout.rightMargin: 4
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        DockButton {
                            Layout.preferredWidth: 28
                            iconName: cueRow.reload ? "refresh" : "fxm-cue"
                            tip: cueRow.reload ? qsTr("Reload the cue with the changes") : qsTr("Play cue")
                            enabled: dock.canCue
                            textColor: cueRow.reload ? (dock.blink ? "#e63737" : dock.endingColor)
                                     : cueRow.cueState !== "" ? dock.stateColor(cueRow.cueState)
                                     : dock.armedRow === cueRow.index ? dock.queuedColor : dock.idleColor
                            onTapped: dock.cueClick(cueRow.index)
                        }
                        CheckMark {
                            visible: dock.hasRows
                            checked: dock.checkedRows.indexOf(cueRow.index) >= 0
                            onToggle: dock.toggleChecked(cueRow.index)
                        }
                    }
                    Item {
                    x: cueList.contentX + dock.fixedWidth
                    width: cueList.width - dock.fixedWidth - 4
                    height: parent.height
                    clip: true
                    RowLayout {
                        x: -cueList.contentX
                        height: parent.height
                        width: cueRow.width - dock.fixedWidth - 4
                        spacing: 0
                        Repeater {
                            model: dock.hasRows ? dock.columns.length : 1
                            delegate: Item {
                                id: cell
                                required property int index
                                readonly property string value: cueRow.values[index] !== undefined ? String(cueRow.values[index]) : ""
                                readonly property string kind: dock.hasRows ? (dock.kinds[index] || "t") : "-"
                                readonly property bool editable: kind === "t" || kind === "s"
                                Layout.fillHeight: true
                                Layout.preferredWidth: dock.columnWidth(index, cueList.width) - 6
                                Layout.rightMargin: 6
                                /* A value stays in its column, each of its lines
                                 * cut short on its own. */
                                clip: true
                                Column {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: !editor.visible
                                    Repeater {
                                        model: {
                                            const all = (cell.kind === "i" ? cell.value.replace(/^.*[\\\/]/, "")
                                                                           : cell.value).split("\n")
                                            const lines = all.slice(0, dock.view.linesPerRow)
                                            if (all.length > lines.length)
                                                lines[lines.length - 1] += " …"
                                            return lines
                                        }
                                        delegate: Text {
                                            required property string modelData
                                            width: parent.width
                                            text: cell.kind !== "i" && dock.hasVariable(modelData) ? dock.styledLine(modelData) : modelData
                                            textFormat: cell.kind !== "i" && dock.hasVariable(modelData) ? Text.StyledText : Text.PlainText
                                            color: cueRow.cueState !== "" || cueRow.chosen ? Theme.bright : Theme.text
                                            elide: Text.ElideRight
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSize
                                            font.italic: cell.kind === "i"
                                        }
                                    }
                                }
                                TapHandler {
                                    /* A click edits the value; an image is chosen, and a title
                                     * without live text taken, on a double click. */
                                    onTapped: (point) => {
                                        dock.selectRow(cueRow.index, point.modifiers)
                                        if (cell.editable && !(point.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)))
                                            editor.startAt(point.position.x, point.position.y - 2)
                                    }
                                    onDoubleTapped: if (cell.kind === "i") dock.chooseImage(cueRow.index, cell.index)
                                                    else if (!cell.editable) dock.takeRow(cueRow.index)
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
                                    background: Rectangle { color: Theme.input; radius: Theme.r(3); border.color: Theme.accent }
                                    property bool menuOpen: false
                                    function start() {
                                        if (visible) return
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
                                    /* A click puts the cursor where it was. */
                                    function startAt(x, y) {
                                        if (visible) return
                                        start()
                                        deselect()
                                        cursorPosition = positionAt(x, y)
                                    }
                                    onActiveFocusChanged: if (!activeFocus && !menuOpen) finish(true)
                                }
                                /* Above the editor, so the row's own menu does not open too. */
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: cell.kind !== "-"
                                    acceptedButtons: Qt.RightButton
                                    cursorShape: cell.editable ? Qt.IBeamCursor : Qt.ArrowCursor
                                    onClicked: (mouse) => {
                                        dock.selectRow(cueRow.index, 0)
                                        if (cell.editable && !editor.visible) {
                                            editor.start()
                                        }
                                        editor.menuOpen = cell.editable
                                        dock.menuEditor = cell.editable ? editor : null
                                        dock.cellMenu(cell, mouse.x, mouse.y, cueRow.index, cell.index,
                                                      cell.editable ? editor : null)
                                    }
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: !dock.selected || (dock.hasRows && dock.rowCount === 0)
                    text: !dock.selected ? qsTr("Select a graphic")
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
                spacing: 1
                DockButton {
                    iconName: "fxm-play"
                    tip: qsTr("Automatically cue live text rows as a playlist")
                    enabled: dock.hasRows && dock.canCue
                    lit: dock.playlist
                    menuItems: () => dock.playlistItems()
                    onTapped: dock.playlist ? dock.stopPlaylist() : dock.startPlaylist()
                }
                Text {
                    visible: dock.playlist
                    Layout.preferredWidth: 30
                    horizontalAlignment: Text.AlignHCenter
                    text: dock.countdown
                    color: Theme.text
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize
                }
                DockButton {
                    iconName: "fxm-persistence"
                    tip: qsTr("Configure live cue persistence behavior")
                    enabled: dock.hasRows
                    lit: enabled && dock.backgroundPersistence && dock.textPersistence
                    outlined: enabled && dock.backgroundPersistence && !dock.textPersistence
                    menuItems: () => dock.persistenceItems()
                    onTapped: {
                        const on = !(dock.backgroundPersistence || dock.textPersistence)
                        dock.setPersistence(on, on)
                    }
                }
                Item { Layout.fillWidth: true }
            }
        }

        /* ── Cue preview: the row selected before its cue ── */
        ColumnLayout {
            visible: dock.view.selectBeforeCue === true && dock.view.cuePreview === true && dock.armedRow >= 0
                     && dock.selected !== null
            SplitView.preferredHeight: 230
            SplitView.preferredWidth: 300
            SplitView.minimumHeight: 150
            SplitView.minimumWidth: 220
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 6
                Layout.bottomMargin: 0
                SectionLabel { text: qsTr("Cue Preview (Read-only)"); Layout.fillWidth: true }
                Text {
                    text: qsTr("Row %1").arg(dock.armedRow + 1)
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                FluxButton { Layout.fillWidth: true; Layout.preferredWidth: 1; compact: true; text: qsTr("Cancel Preview")
                             onClicked: dock.armedRow = -1 }
                FluxButton { Layout.fillWidth: true; Layout.preferredWidth: 1; compact: true; tone: Theme.accent
                             text: qsTr("Cue to Program"); enabled: dock.canCue
                             onClicked: { const row = dock.armedRow; dock.armedRow = -1; dock.takeRow(row) } }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 6
                Layout.topMargin: 0
                radius: Theme.r(4)
                color: Theme.gutter
                RowLayout {
                    anchors.fill: parent
                    spacing: 6
                    Image {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 16 * 16
                        Layout.preferredHeight: 0
                        source: dock.previewImage
                        fillMode: Image.PreserveAspectFit
                        mipmap: true
                    }
                    Image {
                        visible: dock.previewTall
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 9 * 9
                        Layout.preferredHeight: 0
                        source: dock.previewTallImage
                        fillMode: Image.PreserveAspectFit
                        mipmap: true
                    }
                }
            }
        }
    }

    function openEmptyRowMenu(item, x, y) {
        openMenu(item, [
            { icon: "fxm-add", label: qsTr("Add row"), enabled: hasRows, run: () => dock.addRow() },
            "-",
            { icon: "none", label: qsTr("Clear all live text cues"), enabled: hasRows && rowCount > 0, run: () => clearPopup.open() }
        ], x, y)
    }
    function openRowMenu(row, item, x, y) {
        if (highlighted.indexOf(row) < 0)
            selectRow(row, 0)
        openMenu(item, [
            { icon: "fxm-cue", label: qsTr("Play cue"), enabled: canCue, run: () => dock.cueClick(row) },
            "-",
            { icon: "fxm-add", label: qsTr("Add row"), enabled: hasRows, run: () => dock.addRow() },
            { icon: "fxm-delete", label: qsTr("Delete"), enabled: hasRows && actionRows.length > 0, run: () => dock.deleteRows() },
            "-",
            { icon: "none", label: qsTr("Clear all live text cues"), enabled: hasRows && rowCount > 0, run: () => clearPopup.open() }
        ], x, y)
    }
}
