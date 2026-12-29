import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The filters of a source or a scene, in order, with add, remove and move
 * under the list. target is "video:<source id>", "audio:<source id>" or
 * "scene:<scene index>"; type is video or audio. */
ColumnLayout {
    id: pane
    property string title
    property string target
    property string type: "video"
    property var list: []
    property int current: 0
    readonly property var kinds: EngineController.filterKinds(type)
    readonly property var selected: current >= 0 && current < list.length ? list[current] : null
    readonly property var selectedKind: selected ? kindOf(selected.kind) : null
    /* The controls of the selected filter are made again only when another
     * kind of filter is selected: a value change keeps them, so a dragged
     * slider stays under the mouse. */
    readonly property string selectedKindId: selected ? selected.kind : ""
    property var params: []
    onSelectedKindIdChanged: params = selectedKind ? selectedKind.params : []

    /* The list whose selected filter is shown. */
    property bool active: false
    signal picked()

    spacing: 4

    function reload() {
        if (storing)
            return
        list = target !== "" ? EngineController.filters(target) : []
        if (current >= list.length)
            current = list.length - 1
        if (current < 0 && list.length > 0)
            current = 0
    }
    function kindOf(kind) {
        for (const k of kinds)
            if (k.kind === kind)
                return k
        return null
    }
    /* Our own change: the list is already right, and reading it back would
     * rebuild the controls under a dragged slider. */
    property bool storing: false
    /* live: a slider being dragged. The engine shows each step; the release
     * stores the change for good (one undo step, saved). */
    function store(next, live) {
        list = next
        storing = true
        EngineController.setFilters(target, next, live === true)
        storing = false
    }
    function copy() { return JSON.parse(JSON.stringify(list)) }
    function add(kind) {
        const k = kindOf(kind)
        const values = {}
        for (const p of k.params)
            if (p.type !== "file" && p.type !== "heading" && p.type !== "vsteditor") {
                values[p.key] = p.value
                if (p.keyHigh)
                    values[p.keyHigh] = p.valueHigh
            }
        /* A plugin filter keeps its state by this number. */
        if (k.plugin) {
            values["_uid"] = 1 + Math.floor(Math.random() * 2147483646)
            if (k.private)
                values["_private"] = 1
        }
        /* The name is the kind's, numbered when there is one already. */
        let name = k.label, n = 2
        while (list.some(f => f.name === name))
            name = k.label + " " + n++
        const next = copy()
        const filter = { kind: kind, name: name, enabled: true, values: values }
        if (k.text)
            filter.text = k.text
        next.push(filter)
        store(next)
        current = next.length - 1
        picked()
    }
    function setValue(key, value, live) {
        const next = copy()
        next[current].values[key] = value
        store(next, live)
    }
    /* A range changes both its ends at once (one stored change). */
    function setRange(keyLow, low, keyHigh, high, live) {
        /* From never goes past to. */
        if (low > high)
            low = high
        const next = copy()
        next[current].values[keyLow] = low
        next[current].values[keyHigh] = high
        store(next, live)
    }
    function setField(index, key, value) {
        const next = copy()
        next[index][key] = value
        store(next)
    }
    function move(index, by) {
        const to = index + by
        if (to < 0 || to >= list.length)
            return
        const next = copy()
        const item = next.splice(index, 1)[0]
        next.splice(to, 0, item)
        store(next)
        current = to
    }
    function remove(index) {
        const next = copy()
        next.splice(index, 1)
        store(next)
        current = Math.min(current, next.length - 1)
    }
    function reset() {
        if (!selected || !selectedKind)
            return
        const next = copy()
        for (const p of selectedKind.params)
            if (p.type !== "file" && p.type !== "heading") {
                next[current].values[p.key] = p.value
                if (p.keyHigh)
                    next[current].values[p.keyHigh] = p.valueHigh
            }
        store(next)
        /* The controls show the new values. */
        params = []
        params = selectedKind.params
    }
    function hex(value) { return "#" + ("000000" + Math.round(value).toString(16)).slice(-6) }

    onTargetChanged: { current = 0; reload() }
    Component.onCompleted: reload()
    Connections {
        target: EngineController
        function onFiltersChanged(changed) { if (changed === pane.target) pane.reload() }
        function onLayersChanged() { pane.reload() }
        function onScenesChanged() { pane.reload() }
    }

    Text {
        text: pane.title
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
    }
    Rectangle {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 70
        color: Theme.input
        radius: Theme.r(4)
        border.color: Theme.border
        Text {
            visible: pane.list.length === 0
            anchors.centerIn: parent
            text: qsTr("No filters")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        ListView {
            anchors.fill: parent
            anchors.margins: 1
            clip: true
            model: pane.list
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool chosen: pane.active && index === pane.current
                width: ListView.view.width
                height: 30
                color: chosen ? Theme.selection : rowHover.hovered ? Theme.hover : "transparent"
                HoverHandler { id: rowHover }
                TapHandler { onTapped: { pane.current = row.index; pane.picked() } }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 4
                    anchors.rightMargin: 6
                    spacing: 4
                    IconToggle {
                        name: "visible"
                        on: row.modelData.enabled
                        size: 14
                        onClicked: pane.setField(row.index, "enabled", !row.modelData.enabled)
                    }
                    Text {
                        Layout.fillWidth: true
                        text: row.modelData.name || (pane.kindOf(row.modelData.kind) || {}).label || row.modelData.kind
                        color: row.modelData.enabled ? (row.chosen ? Theme.bright : Theme.text) : Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
    RowLayout {
        spacing: 4
        FluxButton {
            id: addButton
            iconName: "add"
            compact: true
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Add a filter")
            onClicked: addMenu.popup(addButton, 0, addButton.height)
        }
        FluxButton {
            iconName: "remove"; compact: true; enabled: pane.selected !== null
            opacity: enabled ? 1 : 0.4
            ToolTip.visible: hovered; ToolTip.text: qsTr("Remove the filter")
            onClicked: { pane.picked(); pane.remove(pane.current) }
        }
        FluxButton {
            iconName: "move-up"; compact: true; enabled: pane.current > 0
            opacity: enabled ? 1 : 0.4
            ToolTip.visible: hovered; ToolTip.text: qsTr("Move up")
            onClicked: { pane.picked(); pane.move(pane.current, -1) }
        }
        FluxButton {
            iconName: "move-down"; compact: true; enabled: pane.current >= 0 && pane.current < pane.list.length - 1
            opacity: enabled ? 1 : 0.4
            ToolTip.visible: hovered; ToolTip.text: qsTr("Move down")
            onClicked: { pane.picked(); pane.move(pane.current, 1) }
        }
        FluxMenu {
            id: addMenu
            /* Video filters come in groups, each a submenu; audio ones do not. */
            readonly property var groups: {
                const names = []
                for (const k of pane.kinds)
                    if (k.group && names.indexOf(k.group) < 0)
                        names.push(k.group)
                return names
            }
            Repeater {
                model: pane.kinds.filter(k => !k.group)
                delegate: FluxMenuItem {
                    required property var modelData
                    iconName: "filter"
                    text: modelData.label
                    onTriggered: pane.add(modelData.kind)
                }
            }
            Instantiator {
                model: addMenu.groups
                delegate: FluxMenu {
                    id: groupMenu
                    required property string modelData
                    title: modelData
                    iconName: "filter"
                    Repeater {
                        model: pane.kinds.filter(k => k.group === groupMenu.modelData)
                        delegate: FluxMenuItem {
                            required property var modelData
                            iconName: "filter"
                            text: modelData.label
                            onTriggered: pane.add(modelData.kind)
                        }
                    }
                }
                onObjectAdded: (index, object) => addMenu.insertMenu(index, object)
                onObjectRemoved: (index, object) => addMenu.removeMenu(object)
            }
        }
    }
}
