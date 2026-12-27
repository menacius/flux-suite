import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The transition table: what runs from each scene (row) to each other one
 * (column), and between the cameras of each virtual set. A cell without a rule
 * shows, dimmed, what it gets from "Any" or the transition in use. Cells are
 * picked as files are: Ctrl adds, Shift takes all between, a header its whole
 * row or column. */
FluxWindow {
    id: win
    title: qsTr("Transition Table")
    width: 980
    height: 620
    minimumWidth: 640
    minimumHeight: 420

    readonly property int cellWidth: 150
    readonly property int cellHeight: 42
    readonly property int nameWidth: 170

    /* The tables: the scenes, then each source with cameras to change between. */
    readonly property var tables: {
        const list = [{ source: 0, name: qsTr("Scenes"), icon: "scene", items: [] }]
        const bySource = {}
        for (const c of EngineController.cameras) {
            if (!bySource[c.source]) {
                bySource[c.source] = { source: c.source, name: qsTr("Cameras: %1").arg(c.sourceName),
                                       icon: "source-virtual-set", items: [] }
                list.push(bySource[c.source])
            }
            bySource[c.source].items.push({ id: c.camera, name: c.name, color: "", hidden: false })
        }
        return list.filter(t => t.source === 0 || t.items.length > 1)
    }
    property int source: 0
    readonly property int tableIndex: Math.max(0, tables.findIndex(t => t.source === source))
    readonly property bool ofScenes: tables[tableIndex].source === 0
    property bool showHidden: false
    readonly property bool anyHidden: EngineController.scenes.some(s => s.hidden)
    /* Kept as text: the cameras' list is new at every change of a camera. */
    readonly property string itemsKey: JSON.stringify(
        [{ id: "", name: ofScenes ? qsTr("Any scene") : qsTr("Any camera"), color: "", hidden: false }].concat(ofScenes
            ? EngineController.scenes.filter(s => win.showHidden || !s.hidden)
                .map(s => ({ id: s.id, name: s.name, color: s.color, hidden: s.hidden }))
            : tables[tableIndex].items))
    readonly property var items: JSON.parse(itemsKey)
    readonly property bool on: EngineController.transitionTableEnabled

    readonly property var rules: {
        const map = {}
        for (const rule of EngineController.transitionTable)
            if (rule.source === win.tables[win.tableIndex].source)
                map[key(rule.from, rule.to)] = rule
        return map
    }
    function key(from, to) { return JSON.stringify([from, to]) }
    function transitionOf(id) { return EngineController.transitions.find(t => t.id === id) || ({}) }
    /* From a scene to itself nothing changes; any to any is the one in use. */
    function usable(from, to) { return from !== to }

    /* ---- the picked cells: key -> true ---- */
    property var picked: ({})
    property var anchor: null /* {row, column} */
    readonly property var cells: Object.keys(picked).map(k => JSON.parse(k)).map(c => ({ from: c[0], to: c[1] }))
    onItemsKeyChanged: { picked = {}; anchor = null }
    onSourceChanged: { picked = {}; anchor = null }

    function pickBlock(row0, column0, row1, column1, add) {
        const next = add ? Object.assign({}, picked) : {}
        for (let r = Math.min(row0, row1); r <= Math.max(row0, row1); ++r)
            for (let c = Math.min(column0, column1); c <= Math.max(column0, column1); ++c)
                if (usable(items[r].id, items[c].id))
                    next[key(items[r].id, items[c].id)] = true
        picked = next
    }
    function pick(row, column, modifiers) {
        const ctrl = (modifiers & Qt.ControlModifier) !== 0
        if ((modifiers & Qt.ShiftModifier) && anchor) {
            pickBlock(anchor.row, anchor.column, row, column, ctrl)
            return
        }
        anchor = { row: row, column: column }
        const k = key(items[row].id, items[column].id)
        if (ctrl && picked[k]) {
            const next = Object.assign({}, picked)
            delete next[k]
            picked = next
        } else {
            pickBlock(row, column, row, column, ctrl)
        }
    }
    function apply(transition, ms) {
        if (cells.length)
            EngineController.setTransitionRules(tables[tableIndex].source, cells, transition, ms)
    }

    Shortcut { sequence: "Delete"; onActivated: win.apply(0, 0) }

    /* What the picked cells have in common: -1 where they differ. */
    readonly property var common: {
        let transition = null, ms = null
        for (const k of Object.keys(picked)) {
            const rule = rules[k]
            const t = rule ? rule.transition : 0
            transition = transition === null || transition === t ? t : -1
            if (rule)
                ms = ms === null || ms === rule.ms ? rule.ms : -1
        }
        return { transition: transition === null ? 0 : transition, ms: ms === null || ms < 0 ? EngineController.transitionMs : ms }
    }
    readonly property bool commonTimed: common.transition > 0 && transitionOf(common.transition).hasDuration === true

    function nameOf(id) { return (items.find(i => i.id === id) || {}).name || "" }
    readonly property string pickedText: {
        if (cells.length === 0)
            return qsTr("Pick a cell to set its transition")
        if (cells.length === 1)
            return qsTr("%1 → %2").arg(nameOf(cells[0].from)).arg(nameOf(cells[0].to))
        return qsTr("%1 changes picked").arg(cells.length)
    }

    component HeaderCell: Rectangle {
        id: header
        property var item
        property bool isColumn: false
        signal chosen(var modifiers)
        color: headerHover.hovered ? Theme.hover : Theme.gutter
        border.color: Theme.border
        border.width: 1
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 8
            spacing: 6
            Rectangle {
                visible: !!header.item.color
                implicitWidth: 8; implicitHeight: 8; radius: Theme.r(4)
                color: header.item.color || "transparent"
            }
            Text {
                Layout.fillWidth: true
                text: header.item.name
                elide: Text.ElideRight
                horizontalAlignment: header.isColumn ? Text.AlignHCenter : Text.AlignLeft
                color: header.item.id === "" ? Theme.accentText : header.item.hidden ? Theme.muted : Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
            }
        }
        HoverHandler { id: headerHover }
        ToolTip.visible: headerHover.hovered
        ToolTip.delay: 600
        ToolTip.text: isColumn ? qsTr("Every change to: %1").arg(item.name) : qsTr("Every change from: %1").arg(item.name)
        TapHandler {
            acceptedModifiers: Qt.KeyboardModifierMask
            onTapped: header.chosen(point.modifiers)
        }
    }

    windowContent: ColumnLayout {
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                FormChoice {
                    objectName: "tableChoice"
                    Layout.preferredWidth: 280
                    model: win.tables
                    textRole: "name"
                    currentIndex: win.tableIndex
                    onActivated: (i) => win.source = win.tables[i].source
                }
                FluxButton {
                    iconName: "visible"; compact: true
                    visible: win.ofScenes && win.anyHidden
                    checked: win.showHidden
                    ToolTip.visible: hovered
                    ToolTip.text: win.showHidden ? qsTr("Leave hidden scenes out") : qsTr("Show all scenes, hidden ones too")
                    onClicked: win.showHidden = !win.showHidden
                }
                Item { Layout.fillWidth: true }
                FluxSwitch {
                    objectName: "tableSwitch"
                    Layout.fillWidth: false
                    text: qsTr("Use the table")
                    checked: win.on
                    onToggled: (on) => EngineController.transitionTableEnabled = on
                }
            }
            FormHint {
                Layout.fillWidth: true
                text: !win.on ? qsTr("The table is off: only the transitions from any scene (the scenes' own overrides) are used.")
                    : win.ofScenes ? qsTr("Rows are the scene that leaves, columns the one that comes. The exact pair goes first, then the row's “Any scene”, then the column's; without a rule, the transition in use.")
                    : qsTr("Rows are the camera that leaves, columns the one that comes, with Transition or the T-bar in studio mode, or with a scene that shows the set from another camera. A rule between the two scenes goes first.")
            }

            Item {
                id: grid
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                opacity: win.on ? 1 : 0.75

                Rectangle {
                    width: win.nameWidth
                    height: win.cellHeight
                    color: Theme.gutter
                    border.color: Theme.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("From ↓   To →")
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
                Item { /* what comes */
                    x: win.nameWidth
                    width: Math.min(parent.width - x, body.contentWidth)
                    height: win.cellHeight
                    clip: true
                    Row {
                        x: -body.contentX
                        Repeater {
                            model: win.items
                            HeaderCell {
                                required property var modelData
                                required property int index
                                item: modelData
                                isColumn: true
                                width: win.cellWidth
                                height: win.cellHeight
                                onChosen: (modifiers) => {
                                    body.forceActiveFocus()
                                    win.pickBlock(0, index, win.items.length - 1, index, (modifiers & Qt.ControlModifier) !== 0)
                                }
                            }
                        }
                    }
                }
                Item { /* what leaves */
                    y: win.cellHeight
                    width: win.nameWidth
                    height: Math.min(parent.height - y, body.contentHeight)
                    clip: true
                    Column {
                        y: -body.contentY
                        Repeater {
                            model: win.items
                            HeaderCell {
                                required property var modelData
                                required property int index
                                item: modelData
                                width: win.nameWidth
                                height: win.cellHeight
                                onChosen: (modifiers) => {
                                    body.forceActiveFocus()
                                    win.pickBlock(index, 0, index, win.items.length - 1, (modifiers & Qt.ControlModifier) !== 0)
                                }
                            }
                        }
                    }
                }
                Flickable {
                    id: body
                    x: win.nameWidth
                    y: win.cellHeight
                    width: parent.width - x
                    height: parent.height - y
                    clip: true
                    contentWidth: win.items.length * win.cellWidth
                    contentHeight: win.items.length * win.cellHeight
                    boundsBehavior: Flickable.StopAtBounds
                    focus: true
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

                    /* Only the rows in sight have their cells. */
                    Repeater {
                        model: win.items
                        delegate: Loader {
                            id: row
                            required property var modelData
                            required property int index
                            y: index * win.cellHeight
                            active: y + win.cellHeight > body.contentY - 1 && y < body.contentY + body.height + 1
                            sourceComponent: Row {
                                Repeater {
                                    model: win.items
                                    delegate: Rectangle {
                                        id: cell
                                        required property var modelData
                                        required property int index
                                        readonly property string from: row.modelData.id
                                        readonly property string to: modelData.id
                                        readonly property string cellKey: win.key(from, to)
                                        readonly property bool usable: win.usable(from, to)
                                        readonly property bool inUse: from === "" && to === ""
                                        readonly property var rule: win.rules[cellKey]
                                        readonly property bool picked: win.picked[cellKey] === true
                                        /* A rule that is off does not hold, except a scene's own. */
                                        readonly property bool holds: win.on || (win.ofScenes && from === "")
                                        readonly property var shown: {
                                            EngineController.transitions; EngineController.transitionTable
                                            EngineController.transitionTableEnabled
                                            EngineController.currentTransition; EngineController.transitionMs
                                            if (rule) {
                                                const t = win.transitionOf(rule.transition)
                                                return { name: t.name || "", ms: rule.ms, hasDuration: t.hasDuration === true }
                                            }
                                            /* "To any" without a rule says nothing. */
                                            return inUse || (usable && to !== "")
                                                ? EngineController.transitionBetween(win.tables[win.tableIndex].source, from, to) : ({})
                                        }
                                        objectName: "cell:" + from + ":" + to
                                        width: win.cellWidth
                                        height: win.cellHeight
                                        color: picked ? Theme.selection : cellHover.hovered && usable ? Theme.hover
                                             : usable || inUse ? Theme.input : Theme.gutter
                                        border.color: picked ? Theme.accent : Theme.border
                                        border.width: 1

                                        Rectangle { /* a rule of its own */
                                            visible: cell.rule !== undefined
                                            x: 1; y: 1
                                            width: 3; height: parent.height - 2
                                            color: cell.holds ? Theme.accent : Theme.disabled
                                        }
                                        Column {
                                            anchors.centerIn: parent
                                            width: parent.width - 18
                                            visible: cell.usable || cell.inUse
                                            Text {
                                                width: parent.width
                                                text: cell.shown.name || "–"
                                                horizontalAlignment: Text.AlignHCenter
                                                elide: Text.ElideRight
                                                color: cell.rule === undefined ? Theme.disabled : cell.holds ? Theme.bright : Theme.muted
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSize
                                            }
                                            Text {
                                                width: parent.width
                                                visible: cell.shown.hasDuration === true
                                                text: qsTr("%1 ms").arg(cell.shown.ms)
                                                horizontalAlignment: Text.AlignHCenter
                                                color: cell.rule === undefined ? Theme.disabled : Theme.muted
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.smallFontSize
                                            }
                                        }
                                        HoverHandler { id: cellHover }
                                        ToolTip.visible: cellHover.hovered && cell.inUse
                                        ToolTip.delay: 400
                                        ToolTip.text: qsTr("The transition in use, chosen in the Scene Transitions dock")
                                        TapHandler {
                                            acceptedModifiers: Qt.KeyboardModifierMask
                                            onTapped: {
                                                body.forceActiveFocus() /* a duration being typed is for the cells picked before */
                                                win.pick(row.index, cell.index, point.modifiers)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            /* The picked cells. */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Text {
                    objectName: "pickedText"
                    Layout.fillWidth: true
                    text: win.pickedText
                    elide: Text.ElideRight
                    color: win.cells.length ? Theme.text : Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                NumberField {
                    Layout.fillWidth: false
                    visible: win.cells.length > 0 && win.commonTimed
                    label: qsTr("Duration")
                    suffix: "ms"
                    from: 50; to: 20000
                    value: win.common.ms
                    onCommitted: (v) => win.apply(win.common.transition, v)
                }
                FormChoice {
                    id: transitionChoice
                    objectName: "transitionChoice"
                    Layout.preferredWidth: 220
                    enabled: win.cells.length > 0
                    model: [{ id: 0, name: qsTr("No rule"), icon: "none" }]
                        .concat(EngineController.transitions.map(t => ({ id: t.id, name: t.name, icon: "transition" })))
                    textRole: "name"
                    displayText: win.common.transition < 0 ? qsTr("Different") : currentText
                    currentIndex: win.common.transition < 0 ? -1 : model.findIndex(t => t.id === win.common.transition)
                    onActivated: (i) => win.apply(model[i].id, win.common.ms)
                }
                FluxButton {
                    iconName: "remove"; compact: true
                    enabled: Object.keys(win.picked).some(k => win.rules[k] !== undefined)
                    ToolTip.visible: hovered; ToolTip.text: qsTr("Remove the rules of the picked cells (Delete)")
                    onClicked: win.apply(0, 0)
                }
            }
        }
        WindowFooter { onCloseClicked: win.close() }
    }
}
