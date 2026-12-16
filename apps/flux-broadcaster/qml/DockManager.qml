import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* The window's docks: which area each one is in (left, right, bottom), in
 * what order, which are hidden and how big they are; named layout profiles;
 * the hotkeys. Everything is kept in layouts.json (LayoutStore).
 *
 * The docks are created once (in `holder`) and moved into slots: an area is
 * a SplitView, and apply() fills it with one slot per dock. A dock keeps its
 * state when it moves. */
Item {
    id: manager

    /* Set by the window. */
    property var docks: ({})            // id -> Panel
    property var areas: ({})            // "left" | "right" | "bottom" -> SplitView
    property Item centre                // the monitors and the bottom area, for drop zones
    property Item workspace             // the whole workspace, for drop zones
    property Item holder                // where docks that are not shown wait

    readonly property var areaNames: ["left", "right", "bottom"]
    readonly property var dockNames: ({
        scenes: qsTr("Scenes"), sources: qsTr("Sources"), properties: qsTr("Properties"),
        performance: qsTr("Performance"), mixer: qsTr("Audio mixer"), titles: qsTr("Titles"),
        outputs: qsTr("Outputs")
    })
    readonly property var dockIcons: ({
        scenes: "scene", sources: "source-display", properties: "settings", performance: "encode",
        mixer: "volume", titles: "source-title", outputs: "output"
    })
    /* The dock that takes the spare room of its area, in this order. */
    readonly property var fillOrder: ["sources", "properties", "outputs", "titles", "mixer", "scenes", "performance"]

    function defaultLayout() {
        return {
            areas: { left: ["scenes", "sources"], right: ["properties", "performance"],
                     bottom: ["mixer", "titles", "outputs"] },
            hidden: [],
            sizes: { left: 270, right: 310, bottom: 262,
                     docks: { scenes: 260, performance: 318, mixer: 220, titles: 640 } }
        }
    }

    property var layout: defaultLayout()
    property var profiles: ({})
    property string profile: ""
    readonly property var profileNames: Object.keys(profiles).sort((a, b) => a.localeCompare(b))
    property int revision: 0            // bumps when the layout changes (menus re-read it)

    /* ── hotkeys ── */
    readonly property var hotkeyCommands: {
        const list = [
            { id: "palette", label: qsTr("Command palette") },
            { id: "fade", label: qsTr("Fade to program (studio mode)") },
            { id: "cut", label: qsTr("Cut to program (studio mode)") },
            { id: "studio", label: qsTr("Studio mode") },
            { id: "live", label: qsTr("Go live / end") },
            { id: "record", label: qsTr("Start / stop recording") },
            { id: "replay", label: qsTr("Save replay buffers") },
            { id: "addSource", label: qsTr("Add source") },
            { id: "addScene", label: qsTr("Add scene") }
        ]
        for (let i = 1; i <= 9; ++i)
            list.push({ id: "scene" + i, label: qsTr("Scene %1").arg(i) })
        return list
    }
    readonly property var defaultHotkeys: {
        const keys = { palette: "Ctrl+K", fade: "Space", cut: "Return", studio: "Ctrl+Shift+M",
                       live: "Ctrl+Shift+L", record: "Ctrl+Shift+R", replay: "Ctrl+Shift+B",
                       addSource: "Ctrl+N", addScene: "Ctrl+Shift+N" }
        for (let i = 1; i <= 9; ++i)
            keys["scene" + i] = "Ctrl+" + i
        return keys
    }
    property var hotkeyOverrides: ({})
    /* View options of docks (the scenes dock's thumbnails), by dock. */
    property var views: ({})
    function setView(key, value) {
        const next = Object.assign({}, views)
        next[key] = value
        views = next
        saveTimer.restart()
    }
    readonly property var hotkeys: Object.assign({}, defaultHotkeys, hotkeyOverrides)

    function setHotkey(command, sequence) {
        const next = Object.assign({}, hotkeyOverrides)
        if (sequence === defaultHotkeys[command])
            delete next[command]
        else
            next[command] = sequence
        hotkeyOverrides = next
        store()
    }
    function resetHotkeys() { hotkeyOverrides = {}; store() }
    /* Commands that share a key with another. */
    function hotkeyConflicts() {
        const seen = {}, clash = {}
        for (const c of hotkeyCommands) {
            const key = hotkeys[c.id]
            if (!key) continue
            if (seen[key]) { clash[c.id] = true; clash[seen[key]] = true } else seen[key] = c.id
        }
        return clash
    }

    /* ── layout ──
     * layout.areas.<area> is a list of groups: { docks, current, tabs,
     * tabPosition }. A group of one dock shows no tabs. */
    function copy(value) { return JSON.parse(JSON.stringify(value)) }
    function newGroup(id) { return { docks: [id], current: id, tabs: "both", tabPosition: "top" } }

    /* Every dock exactly once, known areas only; plain dock names (the
     * first format) become groups of one. */
    function normalized(candidate) {
        const base = defaultLayout()
        const result = { areas: { left: [], right: [], bottom: [] }, hidden: [],
                         sizes: Object.assign({}, base.sizes, (candidate && candidate.sizes) || {}) }
        result.sizes.docks = Object.assign({}, (candidate && candidate.sizes && candidate.sizes.docks) || {})
        const placed = {}
        const source = (candidate && candidate.areas) || base.areas
        for (const area of areaNames) {
            for (const entry of (source[area] || [])) {
                const g = typeof entry === "string" ? newGroup(entry) : entry
                const ids = (g.docks || []).filter(id => docks[id] && !placed[id])
                if (ids.length === 0) continue
                for (const id of ids) placed[id] = true
                result.areas[area].push({
                    docks: ids,
                    current: ids.indexOf(g.current) >= 0 ? g.current : ids[0],
                    tabs: ["text", "icon", "both"].indexOf(g.tabs) >= 0 ? g.tabs : "both",
                    tabPosition: ["top", "bottom", "left", "right"].indexOf(g.tabPosition) >= 0 ? g.tabPosition : "top"
                })
            }
        }
        for (const area of areaNames)
            for (const id of base.areas[area])
                if (!placed[id]) { result.areas[area].push(newGroup(id)); placed[id] = true }
        for (const id of ((candidate && candidate.hidden) || []))
            if (docks[id] && result.hidden.indexOf(id) < 0) result.hidden.push(id)
        return result
    }

    /* { area, group, index } of a dock in a layout (default: the current one). */
    function find(id, l) {
        l = l || layout
        for (const area of areaNames)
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
        const next = copy(layout)
        if (areas.left && areas.left.visible) next.sizes.left = Math.round(areas.left.width)
        if (areas.right && areas.right.visible) next.sizes.right = Math.round(areas.right.width)
        if (areas.bottom && areas.bottom.visible) next.sizes.bottom = Math.round(areas.bottom.height)
        for (const area of areaNames) {
            const split = areas[area]
            if (!split) continue
            for (let i = 0; i < split.count; ++i) {
                const slot = split.itemAt(i)
                if (!slot || !slot.group || slot.fill) continue
                for (const id of slot.group.docks)
                    next.sizes.docks[id] = Math.round(area === "bottom" ? slot.width : slot.height)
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

    function apply() {
        for (const area of areaNames) {
            const split = areas[area]
            while (split.count > 0)
                split.takeItem(0).destroy()
        }
        for (const id in docks) releaseDock(id)
        const base = defaultLayout()
        for (const area of areaNames) {
            const split = areas[area]
            const groups = layout.areas[area]
            let fill = -1
            for (const id of fillOrder) {
                for (let g = 0; g < groups.length && fill < 0; ++g)
                    if (groupShown(groups[g]).indexOf(id) >= 0) fill = g
                if (fill >= 0) break
            }
            for (let g = 0; g < groups.length; ++g) {
                if (groupShown(groups[g]).length === 0) continue
                /* A size the user gave it, else the default one in its default area. */
                let size = -1
                for (const id of groups[g].docks) {
                    let own = layout.sizes.docks[id] || -1
                    if (own < 0 && base.areas[area].indexOf(id) >= 0) own = base.sizes.docks[id] || -1
                    size = Math.max(size, own)
                }
                const slot = groupComponent.createObject(split, {
                    manager: manager, area: area, groupIndex: g, group: copy(groups[g]),
                    fill: g === fill, size: size
                })
                split.addItem(slot)
            }
        }
        areas.left.SplitView.preferredWidth = layout.sizes.left
        areas.right.SplitView.preferredWidth = layout.sizes.right
        areas.bottom.SplitView.preferredHeight = layout.sizes.bottom
        for (const area of areaNames)
            areas[area].hasDocks = areas[area].count > 0
        ++revision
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
        if (f.removedGroup) next.areas[f.area].splice(f.group, 1)
        return f
    }

    /* Into its own group at position `index` of `area` (index counts groups). */
    function moveDock(id, area, index) {
        change(next => {
            const from = takeOut(next, id)
            if (from && from.area === area && from.removedGroup && from.group < index) --index
            if (!from || from.area !== area) delete next.sizes.docks[id]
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
    /* Out of its tabs, into its own group just after them. */
    function detach(id) {
        const f = find(id)
        if (!f || layout.areas[f.area][f.group].docks.length < 2) return
        moveDock(id, f.area, f.group + 1)
    }
    /* Moves the dock's group along its area. */
    function shift(id, delta) {
        const f = find(id)
        if (!f) return
        const target = f.group + delta
        if (target < 0 || target >= layout.areas[f.area].length) return
        change(next => {
            const g = next.areas[f.area].splice(f.group, 1)[0]
            next.areas[f.area].splice(target, 0, g)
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
        layout = normalized(data.current)
        apply()
    }
    function store() {
        LayoutStore.save(JSON.stringify({ current: layout, profiles: profiles, profile: profile,
                                          hotkeys: hotkeyOverrides, views: views }))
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
     * a group, or { tab: other dock, line: its rectangle } to join its tabs
     * (the middle half of a dock). */
    function targetAt(p) {
        for (const area of areaNames) {
            const split = areas[area]
            if (!split.visible || split.count === 0) continue
            const r = rectOf(split)
            if (!inside(r, p)) continue
            const horizontal = area === "bottom"
            for (let i = 0; i < split.count; ++i) {
                const slot = split.itemAt(i)
                const s = rectOf(slot)
                if (!inside(s, p)) continue
                const along = horizontal ? (p.x - s.x) / s.width : (p.y - s.y) / s.height
                const alone = slot.group.docks.length === 1 && slot.group.docks[0] === dragging
                if (along > 0.25 && along < 0.75 && !alone)
                    return { tab: slot.current, line: s, area: area }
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
            const index = i < split.count ? split.itemAt(i).groupIndex : layout.areas[area].length
            return { area: area, index: index, line: line }
        }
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
    function dragMoved(id, p) {
        dragging = id
        const target = targetAt(p)
        dropTarget = target && target.tab === id ? null : target
        ghost.x = p.x + 14
        ghost.y = p.y + 10
    }
    function dragFinished(id, p) {
        const target = targetAt(p)
        dragging = ""
        dropTarget = null
        if (!target) return
        if (target.tab) tabWith(id, target.tab)
        else moveDock(id, target.area, target.index)
    }

    Rectangle {
        parent: Overlay.overlay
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
        parent: Overlay.overlay
        visible: manager.dragging !== ""
        width: ghostText.implicitWidth + 20
        height: 26
        radius: Theme.radius
        color: Theme.raised
        border.color: manager.dropTarget ? Theme.accent : Theme.borderStrong
        opacity: 0.95
        Text {
            id: ghostText
            anchors.centerIn: parent
            text: manager.dockNames[manager.dragging] || ""
            color: Theme.bright
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
    }

    Component {
        id: groupComponent
        TabGroup {}
    }
}
