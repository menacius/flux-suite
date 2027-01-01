import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* The window's docks: which area each one is in (left, right, bottom), in
 * what order, which are hidden and how big they are; named layout profiles;
 * the hotkeys. Everything is kept in layouts.json (LayoutStore).
 *
 * Docks can also live in windows of their own (DockWindow), for another
 * screen: each window is one more area, named in layout.windows ({ id, x, y,
 * width, height, maximized }) and laid out as the bottom one is.
 *
 * The docks are created once (in `holder`) and moved into slots: an area is
 * a SplitView, and apply() fills it with one slot per group of docks (tabs).
 * Groups can stack: one under the other in the bottom area, side by side in
 * the left and right ones (a DockStack). A dock keeps its state when it
 * moves. */
Item {
    id: manager

    /* Set by the window. */
    property var docks: ({})            // id -> Panel
    property var areas: ({})            // "left" | "right" | "bottom" -> SplitView
    /* The dock windows are shown only once the app is (Main.appReady). */
    property bool ready: false
    onReadyChanged: {
        for (const area in dockWindows)
            dockWindows[area].reveal(idsOf(layout.areas[area]).some(id => !isHidden(id)))
    }
    property Item centre                // the monitors and the bottom area, for drop zones
    property Item workspace             // the whole workspace, for drop zones
    property Item holder                // where docks that are not shown wait
    property Window mainWindow
    /* The interface's shortcuts, for the windows of docks. */
    property var shortcutCommands: []
    property var shortcutKeys: ({})
    signal shortcutUndoRedo(bool again, Item focusItem)

    /* Another program's docks instead of the Broadcaster's (Flux Vision):
     * { names, icons, fill, layout, beside }, as dockNames, dockIcons,
     * fillOrder and defaultLayout() are; beside: the dock that a new one
     * starts next to, in a layout saved before it was there. */
    property var ownDocks: null
    property string programName: "Flux Broadcaster"
    /* A combination is being chosen: the docks' windows leave the keys alone. */
    property bool shortcutsPaused: false
    /* A window of docks was made, and is not shown yet. */
    signal windowMade(var win)

    /* The plugins' docks ({key, title, icon}), beside our own. */
    property var pluginDocks: []
    /* key -> [badge, alternate] (FluxBadge values), for the tabs. */
    property var dockBadges: ({})
    function withPlugins(own, field) {
        const all = Object.assign({}, own)
        for (const d of pluginDocks) all[d.key] = d[field]
        return all
    }

    readonly property var areaNames: ["left", "right", "bottom"]   // the main window's
    function areasOf(l) { return areaNames.concat((l.windows || []).map(w => w.id)) }
    /* Groups side by side (the bottom area, a window) or one under the other. */
    function isRow(area) { return area === "bottom" || areaNames.indexOf(area) < 0 }
    property var dockWindows: ({})      // area id -> DockWindow
    /* The dock windows are full screen with the main one (Settings →
     * General). A minimised main window changes nothing. */
    property bool windowsFullScreen: false
    readonly property bool fullScreenTogether: AppSettings.values.fullScreenDockWindows === true
    onFullScreenTogetherChanged: followFullScreen()
    function followFullScreen() {
        const v = mainWindow ? mainWindow.visibility : Window.Windowed
        if (v === Window.Minimized || v === Window.Hidden)
            return
        windowsFullScreen = fullScreenTogether && v === Window.FullScreen
        /* One on the main window's screen stays behind it. */
        if (windowsFullScreen)
            Qt.callLater(mainWindow.requestActivate)
    }
    Connections {
        target: manager.mainWindow
        function onVisibilityChanged() { manager.followFullScreen() }
    }
    function splitOf(area) { return areas[area] || (dockWindows[area] ? dockWindows[area].split : null) }
    function inWindow(id) { const f = find(id); return f !== null && areaNames.indexOf(f.area) < 0 }
    readonly property var dockNames: ownDocks ? ownDocks.names : withPlugins({
        scenes: qsTr("Scenes"), sources: qsTr("Sources"), properties: qsTr("Properties"),
        performance: qsTr("Performance stats"), mixer: qsTr("Audio mixer"), titles: qsTr("Graphics"),
        outputs: qsTr("Outputs"), masks: qsTr("Cameras & Masks"), cues: qsTr("Live Text Cues"),
        keyer: qsTr("Downstream Keyer"), teleprompter: qsTr("Teleprompter"), transitions: qsTr("Scene Transitions"), media: qsTr("Media Controls")
    }, "title")
    readonly property var dockIcons: ownDocks ? ownDocks.icons : withPlugins({
        scenes: "scene", sources: "source-display", properties: "settings", performance: "encode",
        mixer: "volume", titles: "source-title", outputs: "output", masks: "source-camera",
        cues: "playlist", keyer: "stack-2", teleprompter: "teleprompter", transitions: "transition", media: "play"
    }, "icon")
    /* The dock that takes the spare room of its area, in this order. */
    readonly property var fillOrder: ownDocks ? ownDocks.fill : ["sources", "properties", "outputs", "cues", "titles", "mixer", "scenes", "performance"]

    /* The dock ids of an area's entries (names or groups). */
    function idsOf(entries) {
        return entries.reduce((all, e) => all.concat(typeof e === "string" ? e : e.docks), [])
    }
    function defaultLayout() {
        if (ownDocks)
            return copy(ownDocks.layout)
        const group = (ids, more) => Object.assign({ docks: ids, current: ids[0], tabs: "both", tabPosition: "top",
                                                     stacked: false }, more || {})
        /* A plugin's dock starts as a tab beside Graphics. */
        return {
            areas: { left: [],
                     right: [group(["titles", "properties", "masks", "keyer", "teleprompter"].concat(pluginDocks.map(d => d.key)),
                                   { tabs: "icon", tabPosition: "left" }),
                             group(["cues"])],
                     bottom: [group(["scenes", "transitions"]), group(["sources", "media"]), group(["mixer"]), group(["outputs"]),
                              group(["performance"], { stacked: true })] },
            hidden: ["properties"],
            windows: [],
            sizes: { left: 366, right: 480, bottom: 592,
                     cross: { mixer: 284, outputs: 385, sources: 339 },
                     docks: { scenes: 273, mixer: 599, outputs: 598, performance: 598, properties: 300, masks: 240,
                              titles: 560 } }
        }
    }

    /* A locked layout: docks cannot be closed or dragged (still resized). */
    property bool locked: false
    function setLocked(on) { locked = on; store() }

    property var layout: defaultLayout()
    property var profiles: ({})
    property string profile: ""
    readonly property var profileNames: Object.keys(profiles).sort((a, b) => a.localeCompare(b))
    property int revision: 0            // bumps when the layout changes (menus re-read it)

    /* ── hotkeys ── the app's own combinations (HotkeyActions has the list
     * of actions): command -> [combination]. */
    readonly property var defaultHotkeys: {
        const keys = { palette: "Ctrl+K", settings: "Ctrl+,", fullScreen: "F11", fade: "Space", cut: "Return", studio: "Ctrl+Shift+M",
                       live: "Ctrl+Shift+L", record: "Ctrl+Shift+R", replay: "Ctrl+Shift+B",
                       addSource: "Ctrl+N", addScene: "Ctrl+Shift+N", undo: "Ctrl+Z", redo: "Ctrl+Y",
                       /* The teleprompter's have none until one is set. */
                       prompterPlay: "", prompterStop: "", prompterRestart: "", prompterTop: "",
                       prompterFaster: "", prompterSlower: "", prompterNext: "", prompterPrevious: "" }
        for (let i = 1; i <= 9; ++i)
            keys["scene" + i] = "Ctrl+" + i
        /* A new install has none; they are set in Settings → Hotkeys. */
        if (AppSettings.values.standardHotkeys === false)
            for (const id in keys)
                keys[id] = ""
        return keys
    }
    property var hotkeyOverrides: ({})
    /* View options of docks (scenes and graphics: thumbnails), by dock. */
    property var views: ({})
    function setView(key, value) {
        const next = Object.assign({}, views)
        next[key] = value
        views = next
        saveTimer.restart()
    }
    /* keys undefined: back to the standard. */
    function setHotkey(command, keys) {
        const next = Object.assign({}, hotkeyOverrides)
        if (keys === undefined)
            delete next[command]
        else
            next[command] = keys
        hotkeyOverrides = next
        store()
    }

    /* ── layout ──
     * layout.areas.<area> is a list of groups: { docks, current, tabs,
     * tabPosition, stacked }. A group of one dock shows no tabs. A stacked
     * group shares the place of the group before it, across the area (under
     * it in the bottom area). sizes.docks is a dock's size along its area,
     * sizes.cross across it (in a stack). */
    function copy(value) { return JSON.parse(JSON.stringify(value)) }
    function newGroup(id) { return { docks: [id], current: id, tabs: "both", tabPosition: "top", stacked: false } }
    /* The stacks of an area's groups: [first, last] index ranges. */
    function stacksOf(groups) {
        const result = []
        for (let g = 0; g < groups.length; ++g) {
            if (g > 0 && groups[g].stacked && result.length > 0) result[result.length - 1][1] = g
            else result.push([g, g])
        }
        return result
    }
    function stackRange(id, l) {
        const f = find(id, l)
        if (!f) return null
        return stacksOf((l || layout).areas[f.area]).find(r => r[0] <= f.group && f.group <= r[1]) || null
    }
    function inStack(id) { const r = stackRange(id); return r !== null && r[1] > r[0] }
    function stackIndexOf(id) {
        const f = find(id)
        if (!f) return -1
        return stacksOf(layout.areas[f.area]).findIndex(r => r[0] <= f.group && f.group <= r[1])
    }
    function stackCount(area) { return stacksOf(layout.areas[area] || []).length }

    /* Every dock exactly once, known areas only; plain dock names (the
     * first format) become groups of one. */
    function normalized(candidate) {
        const base = defaultLayout()
        candidate = candidate || base
        const result = { areas: { left: [], right: [], bottom: [] }, hidden: [], windows: [],
                         sizes: Object.assign({}, base.sizes, (candidate && candidate.sizes) || {}) }
        result.sizes.docks = Object.assign({}, (candidate && candidate.sizes && candidate.sizes.docks) || {})
        result.sizes.cross = Object.assign({}, (candidate && candidate.sizes && candidate.sizes.cross) || {})
        const placed = {}
        const source = (candidate && candidate.areas) || base.areas
        for (const w of ((candidate && candidate.windows) || [])) {
            if (!/^w[0-9]+$/.test(w.id) || result.areas[w.id]) continue
            result.areas[w.id] = []
            result.windows.push({ id: w.id, x: w.x || 0, y: w.y || 0, width: w.width || 480, height: w.height || 420,
                                  maximized: w.maximized === true })
        }
        for (const area of areasOf(result)) {
            /* A dropped group that headed a stack: the next one heads it now. */
            let newHead = false
            for (const entry of (source[area] || [])) {
                const g = typeof entry === "string" ? newGroup(entry) : entry
                const ids = (g.docks || []).filter(id => docks[id] && !placed[id])
                if (ids.length === 0) {
                    if (g.stacked !== true) newHead = true
                    continue
                }
                for (const id of ids) placed[id] = true
                result.areas[area].push({
                    docks: ids,
                    current: ids.indexOf(g.current) >= 0 ? g.current : ids[0],
                    tabs: ["text", "icon", "both"].indexOf(g.tabs) >= 0 ? g.tabs : "both",
                    tabPosition: ["top", "bottom", "left", "right"].indexOf(g.tabPosition) >= 0 ? g.tabPosition : "top",
                    stacked: g.stacked === true && !newHead && result.areas[area].length > 0
                })
                newHead = false
            }
        }
        for (const area of areaNames)
            for (const id of idsOf(base.areas[area]))
                if (!placed[id]) {
                    /* A layout saved before a dock existed: Scene Transitions
                     * starts as a tab beside Scenes, Cameras & Masks beside
                     * Performance, the keyer beside
                     * Graphics (as the teleprompter does), and the live text
                     * cues below Graphics. */
                    const holding = other => {
                        for (const a of areasOf(result)) {
                            const at = result.areas[a].findIndex(g => g.docks.indexOf(other) >= 0)
                            if (at >= 0) return { groups: result.areas[a], at: at }
                        }
                        return null
                    }
                    const beside = ownDocks ? holding(ownDocks.beside[id]) : id === "transitions" ? holding("scenes") : id === "masks" ? holding("performance") : id === "media" ? holding("sources") : id === "keyer" || id === "teleprompter" || id.startsWith("plugin:") || id.startsWith("web:") ? holding("titles") : null
                    const above = id === "cues" ? holding("titles") : null
                    if (beside) beside.groups[beside.at].docks.push(id)
                    else if (above) {
                        above.groups.splice(above.at + 1, 0, newGroup(id))
                        /* Graphics held the live text: its height is shared now. */
                        result.sizes.docks.titles = base.sizes.docks.titles
                    } else result.areas[area].push(newGroup(id))
                    placed[id] = true
                }
        for (const id of ((candidate && candidate.hidden) || []))
            if (docks[id] && result.hidden.indexOf(id) < 0) result.hidden.push(id)
        /* A window with no docks left is gone. */
        for (const w of result.windows)
            if (result.areas[w.id].length === 0) delete result.areas[w.id]
        result.windows = result.windows.filter(w => result.areas[w.id] !== undefined)
        return result
    }

    /* Where the docks of another profile's accounts were, for its return:
     * { id: { area, window, group, index, beside, current, hidden, entry,
     * size, cross } }. */
    property var places: ({})
    function rememberPlaces(ids) {
        capture()
        const next = Object.assign({}, places)
        for (const id of ids) {
            const f = find(id)
            if (!f) continue
            const g = layout.areas[f.area][f.group]
            next[id] = { area: f.area, window: layout.windows.find(w => w.id === f.area) || null, group: f.group, index: f.index,
                         beside: g.docks.filter(d => d !== id), current: g.current === id, hidden: isHidden(id),
                         entry: { tabs: g.tabs, tabPosition: g.tabPosition, stacked: g.stacked },
                         size: layout.sizes.docks[id], cross: (layout.sizes.cross || {})[id] }
        }
        places = next
    }
    /* Docks just made go where they were; the ids without a place. */
    function restorePlaces(ids) {
        const known = ids.filter(id => places[id])
        known.sort((a, b) => places[a].group - places[b].group || places[a].index - places[b].index)
        if (known.length > 0) change(next => {
            for (const id of known) takeOut(next, id)
            for (const id of known) {
                const p = places[id]
                const mate = p.beside.find(d => docks[d] && find(d, next))
                if (mate) {
                    const f = find(mate, next)
                    const g = next.areas[f.area][f.group]
                    g.docks.splice(Math.min(p.index, g.docks.length), 0, id)
                    if (p.current) g.current = id
                } else {
                    if (!next.areas[p.area] && p.window) {
                        next.windows.push(copy(p.window))
                        next.areas[p.area] = []
                    }
                    const groups = next.areas[p.area] || next.areas.right
                    const at = Math.min(p.group, groups.length)
                    groups.splice(at, 0, Object.assign(newGroup(id), p.entry, { stacked: p.entry.stacked === true && at > 0 }))
                }
                if (p.size !== undefined) next.sizes.docks[id] = p.size
                if (p.cross !== undefined) next.sizes.cross[id] = p.cross
                next.hidden = next.hidden.filter(h => h !== id)
                if (p.hidden) next.hidden.push(id)
            }
        })
        return ids.filter(id => !places[id])
    }

    /* The set of docks changed (browser docks come and go). */
    function refreshDocks() {
        capture()
        layout = normalized(layout)
        apply()
        ++revision
        store()
    }

    /* { area, group, index } of a dock in a layout (default: the current one). */
    function find(id, l) {
        l = l || layout
        for (const area of areasOf(l))
            for (let g = 0; g < l.areas[area].length; ++g) {
                const index = l.areas[area][g].docks.indexOf(id)
                if (index >= 0) return { area: area, group: g, index: index }
            }
        return null
    }
    function areaOf(id) { const f = find(id); return f ? f.area : "" }
    function groupOf(id) { const f = find(id); return f ? layout.areas[f.area][f.group] : null }
    function isHidden(id) { return layout.hidden.indexOf(id) >= 0 }
    function groupShown(g) { return g.docks.filter(id => !isHidden(id)) }

    /* Reads the sizes the user dragged to into `layout`. */
    function capture() {
        /* Areas just built have not their sizes yet: the layout's hold. */
        if (settling.running) return
        const next = copy(layout)
        if (areas.left && areas.left.visible) next.sizes.left = Math.round(areas.left.width)
        if (areas.right && areas.right.visible) next.sizes.right = Math.round(areas.right.width)
        if (areas.bottom && areas.bottom.visible) next.sizes.bottom = Math.round(areas.bottom.height)
        next.sizes.cross = next.sizes.cross || {}
        for (const w of next.windows)
            if (dockWindows[w.id]) dockWindows[w.id].remember(w)
        for (const area of areasOf(next)) {
            const split = splitOf(area)
            if (!split) continue
            const along = item => Math.round(isRow(area) ? item.width : item.height)
            const across = item => Math.round(isRow(area) ? item.height : item.width)
            for (let i = 0; i < split.count; ++i) {
                const slot = split.itemAt(i)
                if (!slot) continue
                if (slot.isStack) {
                    for (let k = 0; k < slot.count; ++k) {
                        const member = slot.itemAt(k)
                        if (!member || !member.group) continue
                        for (const id of member.group.docks) {
                            if (!slot.fill) next.sizes.docks[id] = along(slot)
                            if (!member.fill) next.sizes.cross[id] = across(member)
                        }
                    }
                    continue
                }
                if (!slot.group || slot.fill) continue
                for (const id of slot.group.docks)
                    next.sizes.docks[id] = along(slot)
            }
        }
        layout = next
    }

    function releaseDock(id) {
        const dock = docks[id]
        if (dock && dock.parent !== holder) {
            dock.anchors.fill = undefined
            dock.parent = holder
        }
    }

    Timer { id: settling; interval: 100 }
    function apply() {
        settling.restart()
        const empty = split => { while (split.count > 0) split.takeItem(0).destroy() }
        for (const area of areaNames) empty(areas[area])
        for (const area in dockWindows) empty(dockWindows[area].split)
        for (const id in docks) releaseDock(id)
        syncWindows()
        const base = defaultLayout()
        for (const area of areasOf(layout)) {
            const split = splitOf(area)
            const groups = layout.areas[area]
            let fill = -1
            for (const id of fillOrder) {
                for (let g = 0; g < groups.length && fill < 0; ++g)
                    if (groupShown(groups[g]).indexOf(id) >= 0) fill = g
                if (fill >= 0) break
            }
            /* A size the user gave it, else the default one in its default area. */
            const alongSize = g => {
                let size = -1
                for (const id of groups[g].docks) {
                    let own = layout.sizes.docks[id] || -1
                    if (own < 0 && idsOf(base.areas[area] || []).indexOf(id) >= 0) own = base.sizes.docks[id] || -1
                    size = Math.max(size, own)
                }
                return size
            }
            const crossSize = g => {
                let size = -1
                for (const id of groups[g].docks)
                    size = Math.max(size, (layout.sizes.cross || {})[id] || -1)
                return size
            }
            for (const range of stacksOf(groups)) {
                const members = []
                for (let g = range[0]; g <= range[1]; ++g)
                    if (groupShown(groups[g]).length > 0) members.push(g)
                if (members.length === 0) continue
                if (members.length === 1) {
                    const g = members[0]
                    split.addItem(groupComponent.createObject(split, {
                        manager: manager, area: area, groupIndex: g, headIndex: range[0], group: copy(groups[g]),
                        fill: g === fill, size: alongSize(g)
                    }))
                    continue
                }
                const stack = stackComponent.createObject(split, {
                    manager: manager, area: area, headIndex: range[0], fill: members.indexOf(fill) >= 0,
                    size: Math.max(...members.map(alongSize))
                })
                split.addItem(stack)
                members.forEach((g, k) => stack.addItem(groupComponent.createObject(stack, {
                    manager: manager, area: area, groupIndex: g, headIndex: range[0], group: copy(groups[g]),
                    inStack: true, fill: k === members.length - 1, size: crossSize(g)
                })))
            }
        }
        areas.left.SplitView.preferredWidth = layout.sizes.left
        areas.right.SplitView.preferredWidth = layout.sizes.right
        areas.bottom.SplitView.preferredHeight = layout.sizes.bottom
        for (const area of areasOf(layout))
            splitOf(area).hasDocks = splitOf(area).count > 0
        ++revision
        for (const area in dockWindows)
            dockWindows[area].reveal(idsOf(layout.areas[area]).some(id => !isHidden(id)))
    }

    /* A window for each of the layout's, kept while it stays. */
    function syncWindows() {
        const next = {}
        for (const w of layout.windows) {
            next[w.id] = dockWindows[w.id] || windowComponent.createObject(null, { manager: manager, area: w.id })
            if (!dockWindows[w.id]) windowMade(next[w.id])
        }
        for (const area in dockWindows)
            if (!next[area]) { dockWindows[area].hide(); dockWindows[area].destroy() }
        dockWindows = next
        for (const w of layout.windows)
            next[w.id].place(w)
    }
    function windowGeometry(area) { return layout.windows.find(w => w.id === area) || null }
    function windowTitle(area) {
        const groups = layout.areas[area] || []
        return groups.map(g => dockNames[g.current] || "").filter(n => n).join(", ")
    }

    /* The dock into a window of its own: at `at` (screen coordinates), else
     * over the main window. */
    function popOut(id, at) {
        const dock = docks[id]
        if (!dock || locked) return
        const shown = dock.parent !== holder
        const width = Math.max(420, shown ? Math.round(dock.width) + 16 : 0)
        const height = Math.max(360, shown ? Math.round(dock.height) + 16 : 0)
        let x, y
        if (at) {
            x = at.x - 60
            y = at.y - 12
        } else {
            /* Over the main window, where it was asked for: which other screen
             * is free for it only the user knows (one may show the program). */
            x = mainWindow.x + Math.max(40, (mainWindow.width - width) / 2)
            y = mainWindow.y + Math.max(40, (mainWindow.height - height) / 2)
        }
        change(next => {
            takeOut(next, id)
            let n = 1
            while (next.areas["w" + n]) ++n
            next.windows.push({ id: "w" + n, x: Math.round(x), y: Math.round(y), width: width, height: height,
                                maximized: false })
            next.areas["w" + n] = [newGroup(id)]
            next.hidden = next.hidden.filter(h => h !== id)
        })
        /* In front of the main window, also on the same screen. */
        Qt.callLater(() => {
            const win = docks[id] ? docks[id].Window.window : null
            if (win && win !== mainWindow) { win.raise(); win.requestActivate() }
        })
    }
    /* Back to the area the dock starts in. */
    function homeArea(id) {
        const f = find(id, defaultLayout())
        return f ? f.area : "right"
    }
    function dockBack(id) {
        if (inWindow(id)) moveDock(id, homeArea(id), 9999)
    }
    function closeWindow(area) {
        if (!layout.areas[area]) return
        change(next => {
            for (const g of next.areas[area]) {
                g.stacked = false
                next.areas[homeArea(g.docks[0])].push(g)
            }
            next.areas[area] = []
        })
    }
    /* The program is closing: the windows stay as they are saved. */
    property bool shuttingDown: false
    function shutdown() {
        capture()
        store()
        shuttingDown = true
        saveTimer.stop()
    }

    /* Changes go through here: take the dragged sizes, change, rebuild, keep. */
    function change(mutate) {
        capture()
        const next = copy(layout)
        mutate(next)
        layout = normalized(next)
        apply()
        store()
    }

    /* Takes a dock out of its group in `next`; drops the group if it empties.
     * Returns where it was. */
    function takeOut(next, id) {
        const f = find(id, next)
        if (!f) return null
        const g = next.areas[f.area][f.group]
        g.docks.splice(f.index, 1)
        if (g.current === id) g.current = g.docks[Math.max(0, f.index - 1)] || ""
        f.removedGroup = g.docks.length === 0
        if (f.removedGroup) {
            next.areas[f.area].splice(f.group, 1)
            /* It headed a stack: the next group heads it now. */
            const after = next.areas[f.area][f.group]
            if (after && g.stacked !== true) after.stacked = false
        }
        return f
    }

    /* Into its own group at position `index` of `area` (index counts groups). */
    function moveDock(id, area, index) {
        change(next => {
            const from = takeOut(next, id)
            if (from && from.area === area && from.removedGroup && from.group < index) --index
            if (!from || from.area !== area) delete next.sizes.docks[id]
            /* A window that emptied takes no dock back. */
            if (!next.areas[area]) return
            index = Math.max(0, Math.min(index, next.areas[area].length))
            next.areas[area].splice(index, 0, newGroup(id))
            next.hidden = next.hidden.filter(h => h !== id)
        })
    }
    /* As a tab of the group that holds `other`. */
    function tabWith(id, other) {
        if (id === other) return
        change(next => {
            takeOut(next, id)
            const f = find(other, next)
            if (!f) return
            const g = next.areas[f.area][f.group]
            g.docks.push(id)
            g.current = id
            next.hidden = next.hidden.filter(h => h !== id)
        })
    }
    /* As a tab of the group that holds `other`, before the tab `before` ("":
     * last). Also how tabs change their order. */
    function insertTab(id, other, before) {
        if (id === other || id === before) return
        change(next => {
            takeOut(next, id)
            const f = find(other, next)
            if (!f) return
            const g = next.areas[f.area][f.group]
            const at = g.docks.indexOf(before)
            g.docks.splice(at < 0 ? g.docks.length : at, 0, id)
            g.current = id
            next.hidden = next.hidden.filter(h => h !== id)
        })
    }
    /* Into a group of its own stacked with the group that holds `other`:
     * after it (under it in the bottom area) or before it. */
    function stackWith(id, other, after) {
        if (id === other) return
        change(next => {
            takeOut(next, id)
            const f = find(other, next)
            if (!f) return
            const groups = next.areas[f.area]
            const g = newGroup(id)
            if (after) {
                g.stacked = true
                groups.splice(f.group + 1, 0, g)
            } else {
                g.stacked = groups[f.group].stacked === true
                groups[f.group].stacked = true
                groups.splice(f.group, 0, g)
            }
            next.hidden = next.hidden.filter(h => h !== id)
        })
    }
    /* The dock's group out of its stack, to a place of its own after it. */
    function unstack(id) {
        const range = stackRange(id)
        if (!range || range[0] === range[1]) return
        change(next => {
            const f = find(id, next)
            const groups = next.areas[f.area]
            const g = groups.splice(f.group, 1)[0]
            if (g.stacked !== true && groups[f.group]) groups[f.group].stacked = false
            g.stacked = false
            groups.splice(range[1], 0, g)
            delete next.sizes.cross[id]
        })
    }
    /* Out of its tabs, into its own group just after them (in the same
     * stack, if they are stacked). */
    function detach(id) {
        const f = find(id)
        if (!f || layout.areas[f.area][f.group].docks.length < 2) return
        if (inStack(id)) {
            stackWith(id, layout.areas[f.area][f.group].docks.find(d => d !== id), true)
            return
        }
        moveDock(id, f.area, stacksOf(layout.areas[f.area]).find(r => r[0] <= f.group && f.group <= r[1])[1] + 1)
    }
    /* Moves the dock's stack (or group) along its area. */
    function shift(id, delta) {
        const f = find(id)
        if (!f) return
        const from = stackIndexOf(id)
        const target = from + delta
        if (from < 0 || target < 0 || target >= stackCount(f.area)) return
        change(next => {
            const groups = next.areas[f.area]
            const chunks = stacksOf(groups).map(r => groups.slice(r[0], r[1] + 1))
            const moved = chunks.splice(from, 1)[0]
            chunks.splice(target, 0, moved)
            next.areas[f.area] = [].concat(...chunks)
        })
    }
    function setHidden(id, hidden) {
        change(next => {
            next.hidden = next.hidden.filter(h => h !== id)
            if (hidden) next.hidden.push(id)
            else {
                const g = next.areas[find(id, next).area][find(id, next).group]
                g.current = id
            }
        })
    }
    /* A tab click: no rebuild, the group shows it already. */
    function setCurrent(area, groupIndex, id) {
        const next = copy(layout)
        const g = next.areas[area][groupIndex]
        if (!g || g.current === id) return
        g.current = id
        layout = next
        ++revision
        store()
    }
    /* The dock in front of the tabs it is among, without a rebuild. */
    function bring(id) {
        const f = find(id)
        if (!f) return
        if (isHidden(id)) { setHidden(id, false); return }
        const split = splitOf(f.area)
        for (let i = 0; split && i < split.count; ++i) {
            const item = split.itemAt(i)
            const slots = []
            if (item.isStack) { for (let k = 0; k < item.count; ++k) slots.push(item.itemAt(k)) }
            else slots.push(item)
            for (const slot of slots)
                if (slot.group.docks.indexOf(id) >= 0 && slot.current !== id) slot.select(id)
        }
    }
    function setGroupOption(area, groupIndex, key, value) {
        change(next => {
            const g = next.areas[area][groupIndex]
            if (g) g[key] = value
        })
    }
    function resetLayout() {
        layout = normalized(defaultLayout())
        profile = ""
        apply()
        store()
    }

    /* ── profiles ── */
    function saveProfile(name) {
        name = String(name).trim()
        if (!name) return
        capture()
        const next = Object.assign({}, profiles)
        next[name] = copy(layout)
        profiles = next
        profile = name
        store()
    }
    function applyProfile(name) {
        if (!profiles[name]) return
        layout = normalized(copy(profiles[name]))
        profile = name
        apply()
        store()
    }
    function deleteProfile(name) {
        const next = Object.assign({}, profiles)
        delete next[name]
        profiles = next
        if (profile === name) profile = ""
        store()
    }

    /* ── storage ── */
    function load() {
        let data = {}
        try { data = JSON.parse(LayoutStore.load()) } catch (e) {}
        profiles = data.profiles || {}
        profile = data.profile || ""
        hotkeyOverrides = data.hotkeys || {}
        views = data.views || {}
        places = data.places || {}
        locked = data.locked === true
        layout = normalized(data.current)
        apply()
    }
    function store() {
        LayoutStore.save(JSON.stringify({ current: layout, profiles: profiles, profile: profile,
                                          hotkeys: hotkeyOverrides, views: views, places: places, locked: locked }))
    }
    /* After the user drags a boundary. */
    function sizesChanged() { saveTimer.restart() }
    Timer { id: saveTimer; interval: 400; onTriggered: { manager.capture(); manager.store() } }

    /* ── dragging a dock by its title bar ── */
    property string dragging: ""
    property var dropTarget: null       // { area, index }

    function rectOf(item) {
        const p = item.mapToItem(null, 0, 0)
        return Qt.rect(p.x, p.y, item.width, item.height)
    }
    function inside(r, p) { return p.x >= r.x && p.x < r.x + r.width && p.y >= r.y && p.y < r.y + r.height }

    /* Where a drop at p would put the dock: { area, index, line } to insert
     * a group, { tab: other dock, line: its rectangle } to join its tabs
     * (the middle of a dock), or { stack: other dock, after, line } to stack
     * with it (the edges across the area: top and bottom in the bottom
     * area, left and right in the others). `win` is the window p is in. */
    function targetAt(p, win) {
        const dockArea = Object.keys(dockWindows).find(a => dockWindows[a] === win)
        for (const area of (dockArea ? [dockArea] : areaNames)) {
            const split = splitOf(area)
            if (!split.visible || split.count === 0) continue
            const r = rectOf(split)
            if (!inside(r, p)) continue
            const horizontal = isRow(area)
            for (let i = 0; i < split.count; ++i) {
                const item = split.itemAt(i)
                const slots = []
                if (item.isStack) { for (let k = 0; k < item.count; ++k) slots.push(item.itemAt(k)) }
                else slots.push(item)
                for (const slot of slots) {
                    const s = rectOf(slot)
                    if (!inside(s, p)) continue
                    const tabs = slot.tabDropAt(p)
                    if (tabs) return tabs
                    const along = horizontal ? (p.x - s.x) / s.width : (p.y - s.y) / s.height
                    const across = horizontal ? (p.y - s.y) / s.height : (p.x - s.x) / s.width
                    const alone = slot.group.docks.length === 1 && slot.group.docks[0] === dragging
                    if (!alone && (across < 0.22 || across > 0.78)) {
                        const after = across > 0.5
                        const anchor = slot.group.docks.find(d => d !== dragging) || slot.current
                        const line = horizontal ? Qt.rect(s.x, after ? s.y + s.height - 2 : s.y - 2, s.width, 4)
                                                : Qt.rect(after ? s.x + s.width - 2 : s.x - 2, s.y, 4, s.height)
                        return { stack: anchor, after: after, line: line, area: area }
                    }
                    if (along > 0.25 && along < 0.75 && !alone)
                        return { tab: slot.current, line: s, area: area }
                }
            }
            let i = split.count
            for (let k = 0; k < split.count; ++k) {
                const s = rectOf(split.itemAt(k))
                if (horizontal ? p.x < s.x + s.width / 2 : p.y < s.y + s.height / 2) { i = k; break }
            }
            let line
            if (i < split.count) {
                const s = rectOf(split.itemAt(i))
                line = horizontal ? Qt.rect(s.x - 5, r.y, 4, r.height) : Qt.rect(r.x, s.y - 5, r.width, 4)
            } else {
                const s = rectOf(split.itemAt(split.count - 1))
                line = horizontal ? Qt.rect(s.x + s.width + 1, r.y, 4, r.height)
                                  : Qt.rect(r.x, s.y + s.height + 1, r.width, 4)
            }
            const index = i < split.count ? split.itemAt(i).headIndex : layout.areas[area].length
            return { area: area, index: index, line: line }
        }
        if (dockArea) return null
        /* An empty area: drop on the edge where it would be. */
        const w = rectOf(workspace)
        const edge = 56
        if (!areas.left.visible && p.x < w.x + edge)
            return { area: "left", index: 0, line: Qt.rect(w.x, w.y, 6, w.height) }
        if (!areas.right.visible && p.x > w.x + w.width - edge)
            return { area: "right", index: 0, line: Qt.rect(w.x + w.width - 6, w.y, 6, w.height) }
        const c = rectOf(centre)
        if (!areas.bottom.visible && inside(c, p) && p.y > c.y + c.height - edge)
            return { area: "bottom", index: 0, line: Qt.rect(c.x, c.y + c.height - 6, c.width, 6) }
        return null
    }
    /* The window under a point of `from`, and the point in it; null outside
     * every window of the program. The windows of docks come first. */
    function windowAt(p, from) {
        const x = from.x + p.x, y = from.y + p.y
        const all = Object.values(dockWindows).concat([mainWindow])
        const win = all.find(w => w.visible && w.visibility !== Window.Minimized
                                  && x >= w.x && x < w.x + w.width && y >= w.y && y < w.y + w.height)
        return { win: win || null, point: win ? Qt.point(x - win.x, y - win.y) : p, global: Qt.point(x, y) }
    }
    property Item dragOverlay: null
    function dragMoved(id, p, from) {
        if (locked) return
        from = from || mainWindow
        const at = windowAt(p, from)
        dragging = id
        const target = at.win ? targetAt(at.point, at.win) : null
        dropTarget = target && (target.tab === id || target.stack === id) ? null : target
        const over = at.win || from
        dragOverlay = over.contentItem.Overlay.overlay
        outside = at.win === null
        ghost.x = Math.max(0, Math.min(at.point.x + 14, over.width - ghost.width))
        ghost.y = Math.max(0, Math.min(at.point.y + 10, over.height - ghost.height))
    }
    property bool outside: false
    function dragFinished(id, p, from) {
        if (locked) return
        const at = windowAt(p, from || mainWindow)
        const target = at.win ? targetAt(at.point, at.win) : null
        dragging = ""
        dropTarget = null
        outside = false
        if (!at.win) { popOut(id, at.global); return }
        if (!target) return
        if (target.strip) insertTab(id, target.strip, target.before)
        else if (target.tab) tabWith(id, target.tab)
        else if (target.stack) stackWith(id, target.stack, target.after)
        else moveDock(id, target.area, target.index)
    }

    Rectangle {
        parent: manager.dragOverlay
        visible: manager.dropTarget !== null
        x: manager.dropTarget ? manager.dropTarget.line.x : 0
        y: manager.dropTarget ? manager.dropTarget.line.y : 0
        width: manager.dropTarget ? manager.dropTarget.line.width : 0
        height: manager.dropTarget ? manager.dropTarget.line.height : 0
        radius: manager.dropTarget && manager.dropTarget.tab ? Theme.radius : 2
        color: manager.dropTarget && manager.dropTarget.tab ? Qt.rgba(0.89, 0.44, 0.1, 0.22) : Theme.accent
        border.width: manager.dropTarget && manager.dropTarget.tab ? 2 : 0
        border.color: Theme.accent
    }
    Rectangle {
        id: ghost
        parent: manager.dragOverlay
        visible: manager.dragging !== ""
        width: ghostText.implicitWidth + 20
        height: 26
        radius: Theme.radius
        color: Theme.raised
        border.color: manager.dropTarget || manager.outside ? Theme.accent : Theme.borderStrong
        opacity: 0.95
        Text {
            id: ghostText
            anchors.centerIn: parent
            text: manager.outside ? qsTr("%1 → new window").arg(manager.dockNames[manager.dragging] || "")
                                  : manager.dockNames[manager.dragging] || ""
            color: Theme.bright
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
    }

    Component {
        id: windowComponent
        DockWindow {}
    }
    Component {
        id: groupComponent
        TabGroup {}
    }
    Component {
        id: stackComponent
        DockStack {}
    }
}
