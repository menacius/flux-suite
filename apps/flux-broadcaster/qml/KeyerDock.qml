import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The downstream keyer: graphics and scenes held over the program, through
 * its transitions. Each is switched on and off on its own, or is part of a
 * group, which goes on and off as one: by hand, or with the scenes assigned
 * to it. The first of the list is on top. The Transitions row is the scene
 * transitions: it is always on, and what is listed above it stays over them. */
Panel {
    id: dock
    title: qsTr("Downstream Keyer")

    readonly property var keys: EngineController.keys
    readonly property var groups: EngineController.keyGroups
    /* The keys without a group, then each group and its keys (those of a
     * closed group `hidden`); rows: what the list shows. */
    readonly property var allRows: {
        const list = keys.filter(k => k.group === 0).map(k => ({ key: k }))
        for (const group of groups) {
            list.push({ header: group })
            for (const k of keys.filter(k => k.group === group.group))
                list.push({ key: k, hidden: group.expanded === false })
        }
        /* The Transitions layer: before the unit (a loose key, or a group) it
         * sits over. */
        const at = EngineController.transitionsLayer
        let unit = 0, place = list.length
        for (let i = 0; i < list.length; ++i) {
            if (list[i].key && list[i].key.group !== 0)
                continue
            if (unit++ === at) {
                place = i
                break
            }
        }
        list.splice(place, 0, { transitions: true })
        return list
    }
    readonly property var rows: allRows.filter(r => !r.hidden)

    /* Dragged: the row `from` (of rows) put before the row `to` (rows.length:
     * the end). A group goes with its keys and never into another group, nor
     * among the keys of their own; the order is then the keyer's. */
    function drop(from, to) {
        const all = allRows.slice()
        const moving = rows[from]
        if (!moving)
            return
        const start = all.indexOf(moving)
        let count = 1
        if (moving.header)
            while (start + count < all.length && all[start + count].key && all[start + count].key.group === moving.header.group)
                ++count
        let at = to < rows.length ? all.indexOf(rows[to]) : all.length
        if (at > start && at < start + count)
            return /* onto itself */
        const block = all.splice(start, count)
        if (at > start)
            at -= count
        if (moving.header) {
            /* After the keys of their own, and not between a header and its keys. */
            const firstHeader = all.findIndex(r => r.header)
            if (firstHeader >= 0) {
                let looseEnd = 0
                for (let i = 0; i < firstHeader; ++i)
                    if (all[i].key)
                        looseEnd = i + 1
                at = Math.max(at, looseEnd)
            }
            while (at > 0 && at < all.length && all[at].key && all[at].key.group !== 0)
                ++at
        }
        all.splice(at, 0, ...block)
        EngineController.arrangeKeys(all.map(r => r.transitions ? { transitions: true }
                                              : r.header ? { group: r.header.group } : { key: r.key.key }))
    }
    function startRename(group) {
        const at = rows.findIndex(r => r.header && r.header.group === group)
        if (at >= 0)
            Qt.callLater(() => list.renaming = at)
    }
    readonly property int units: keys.filter(k => k.group === 0).length + groups.length

    function sceneNames(ids) {
        return EngineController.scenes.filter(s => ids.indexOf(Number(s.id)) >= 0).map(s => s.name).join(", ")
    }

    toolbar: FluxButton {
        id: addButton
        iconName: "add"
        compact: true
        tone: "transparent"
        textColor: Theme.muted
        ToolTip.visible: hovered && !addMenu.visible
        ToolTip.text: qsTr("Add a graphic, a scene or a group")
        onClicked: addMenu.visible ? addMenu.close() : addMenu.openFor(0, addButton)
    }

    /* What to add: to the keyer, or to one of its groups. */
    Popup {
        id: addMenu
        property int group: 0
        function openFor(target, anchor) {
            group = target
            parent = anchor
            open()
        }
        x: parent ? parent.width - width : 0
        y: parent ? parent.height + 2 : 0
        width: 240
        margins: 8
        padding: 4
        /* The button's own click toggles it. */
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: Flickable {
            implicitHeight: Math.min(choices.implicitHeight, 360)
            contentHeight: choices.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Column {
                id: choices
                width: parent.width
                SelectableRow {
                    visible: addMenu.group === 0
                    width: choices.width
                    iconName: "add"
                    label: qsTr("New group")
                    onClicked: { addMenu.close(); EngineController.addKeyGroup() }
                }
                FormLabel { text: qsTr("Graphics"); leftPadding: 8; topPadding: 4; bottomPadding: 2 }
                Repeater {
                    model: EngineController.graphics
                    delegate: SelectableRow {
                        required property var modelData
                        width: choices.width
                        iconName: "source-title"
                        label: modelData.name
                        onClicked: { addMenu.close(); EngineController.addKeyGraphic(modelData.id, addMenu.group) }
                    }
                }
                FormHint {
                    visible: EngineController.graphics.length === 0
                    width: choices.width
                    leftPadding: 8
                    text: qsTr("No graphics in this collection.")
                }
                FormLabel { text: qsTr("Scenes"); leftPadding: 8; topPadding: 8; bottomPadding: 2 }
                Repeater {
                    model: EngineController.scenes
                    delegate: SelectableRow {
                        required property var modelData
                        width: choices.width
                        iconName: "scene"
                        label: modelData.name
                        onClicked: { addMenu.close(); EngineController.addKeyScene(Number(modelData.id), addMenu.group) }
                    }
                }
            }
        }
    }

    /* The scenes a group goes on with. */
    Popup {
        id: scenesMenu
        property int group: 0
        readonly property var assigned: (dock.groups.find(g => g.group === group) || {}).scenes || []
        function openFor(target, anchor) {
            group = target
            parent = anchor
            open()
        }
        x: parent ? parent.width - width : 0
        y: parent ? parent.height + 2 : 0
        width: 240
        margins: 8
        padding: 8
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: Flickable {
            implicitHeight: Math.min(assignments.implicitHeight, 360)
            contentHeight: assignments.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Column {
                id: assignments
                width: parent.width
                spacing: 4
                FormHint {
                    width: assignments.width
                    text: qsTr("The group goes on when one of these scenes goes to the program, and off when the program leaves them.")
                }
                Repeater {
                    model: EngineController.scenes
                    delegate: FormCheck {
                        required property var modelData
                        width: assignments.width
                        text: modelData.name
                        checked: scenesMenu.assigned.indexOf(Number(modelData.id)) >= 0
                        onToggled: EngineController.setKeyGroupScene(scenesMenu.group, Number(modelData.id), checked)
                    }
                }
            }
        }
    }

    FluxMenu {
        id: groupMenu
        property var group: ({})
        FluxMenuItem { iconName: "rename"; text: qsTr("Rename"); onTriggered: dock.startRename(groupMenu.group.group) }
        FluxMenuItem { iconName: groupMenu.group.expanded === false ? "arrow-down" : "arrow-up"
                       text: groupMenu.group.expanded === false ? qsTr("Expand") : qsTr("Collapse")
                       onTriggered: EngineController.setKeyGroupExpanded(groupMenu.group.group, groupMenu.group.expanded === false) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "move-up"; text: qsTr("Move up"); onTriggered: EngineController.moveKeyGroup(groupMenu.group.group, -1) }
        FluxMenuItem { iconName: "move-down"; text: qsTr("Move down"); onTriggered: EngineController.moveKeyGroup(groupMenu.group.group, 1) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove the group"); onTriggered: EngineController.removeKeyGroup(groupMenu.group.group) }
    }
    /* How a key comes and goes. */
    FluxMenu {
        id: transitionMenu
        title: qsTr("Transition"); iconName: "transition"
        property int target: -1
        readonly property var key: dock.keys.find(k => k.key === target) || ({})
        readonly property string kind: key.transition || "fade"
        readonly property string direction: key.direction || "left"
        readonly property int ms: key.transitionMs || 0
        function apply(kind, direction, ms) { EngineController.setKeyTransition(target, kind, direction, ms) }
        Repeater {
            model: [{ kind: "none", icon: "none", label: qsTr("Cut") }, { kind: "fade", icon: "transition", label: qsTr("Fade") },
                    { kind: "slide", icon: "arrows-shuffle", label: qsTr("Slide") },
                    { kind: "swipe", icon: "next", label: qsTr("Swipe") }]
            delegate: FluxMenuItem {
                required property var modelData
                iconName: modelData.icon
                text: modelData.label
                checkable: true
                checked: transitionMenu.kind === modelData.kind
                onTriggered: transitionMenu.apply(modelData.kind, transitionMenu.direction, transitionMenu.ms)
            }
        }
        FluxMenuSeparator {}
        Repeater {
            model: [{ id: "left", label: qsTr("To the left") }, { id: "right", label: qsTr("To the right") },
                    { id: "up", label: qsTr("Upwards") }, { id: "down", label: qsTr("Downwards") }]
            delegate: FluxMenuItem {
                required property var modelData
                iconName: "arrow-" + modelData.id
                text: modelData.label
                checkable: true
                checked: transitionMenu.direction === modelData.id
                enabled: transitionMenu.kind === "slide" || transitionMenu.kind === "swipe"
                onTriggered: transitionMenu.apply(transitionMenu.kind, modelData.id, transitionMenu.ms)
            }
        }
        FluxMenuSeparator {}
        NumberField {
            width: 260
            label: qsTr("Duration (0 = keyer's)")
            suffix: "ms"
            from: 0; to: 20000; step: 50
            enabledEdit: transitionMenu.kind !== "none"
            value: transitionMenu.ms
            onCommitted: (v) => transitionMenu.apply(transitionMenu.kind, transitionMenu.direction, v)
        }
    }
    FluxMenu {
        id: keyMenu
        property var key: ({})
        FluxMenuItem { iconName: "transition"; text: qsTr("Transition…")
                       onTriggered: { transitionMenu.target = keyMenu.key.key; Qt.callLater(() => transitionMenu.popup()) } }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "move-up"; text: qsTr("Move up"); onTriggered: EngineController.moveKey(keyMenu.key.key, -1) }
        FluxMenuItem { iconName: "move-down"; text: qsTr("Move down"); onTriggered: EngineController.moveKey(keyMenu.key.key, 1) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove"); onTriggered: EngineController.removeKey(keyMenu.key.key) }
    }

    Text {
        visible: dock.units === 0
        anchors.centerIn: parent
        width: parent.width - 32
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: qsTr("Add a graphic, a scene or a group with +, or drag them here. What is switched on stays over the program.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
    /* Graphics and scenes dragged from their docks: onto a group they join it;
     * anywhere else they become a layer of their own. */
    DropArea {
        id: drops
        anchors.fill: parent
        readonly property string graphicMime: "application/x-flux-graphic"
        readonly property string sceneMime: "application/x-flux-scene"
        /* The row under the pointer (-1: none) and the group it adds to (0: a new layer). */
        property int overRow: -1
        property int overGroup: 0
        function accepts(drag) { return drag.formats.indexOf(graphicMime) >= 0 || drag.formats.indexOf(sceneMime) >= 0 }
        function look(x, y) {
            const at = list.mapFromItem(drops, x, y)
            const item = list.itemAt(at.x + list.contentX, at.y + list.contentY)
            const row = item ? item.row : null
            overRow = item ? item.index : -1
            overGroup = row ? (row.header ? row.header.group : row.key ? row.key.group : 0) : 0
        }
        onEntered: (drag) => { drag.accepted = accepts(drag); if (drag.accepted) look(drag.x, drag.y) }
        onPositionChanged: (drag) => look(drag.x, drag.y)
        onExited: { overRow = -1; overGroup = 0 }
        onDropped: (drop) => {
            look(drop.x, drop.y)
            const group = overGroup
            overRow = -1
            overGroup = 0
            if (drop.formats.indexOf(graphicMime) >= 0)
                drop.getDataAsString(graphicMime).split("\n").forEach(id => { if (id !== "") EngineController.addKeyGraphic(id, group) })
            if (drop.formats.indexOf(sceneMime) >= 0)
                drop.getDataAsString(sceneMime).split("\n").forEach(id => { if (id !== "") EngineController.addKeyScene(Number(id), group) })
            drop.acceptProposedAction()
        }
        /* Where it would go: the group's header, or the whole list for a new layer. */
        Rectangle {
            visible: drops.containsDrag
            x: drops.overGroup !== 0 && list.itemAtIndex(drops.overRow) ? drops.mapFromItem(list, 0, list.itemAtIndex(drops.overRow).y - list.contentY).x : 3
            y: drops.overGroup !== 0 && list.itemAtIndex(drops.overRow) ? drops.mapFromItem(list, 0, list.itemAtIndex(drops.overRow).y - list.contentY).y : 3
            width: drops.overGroup !== 0 ? list.width : parent.width - 6
            height: drops.overGroup !== 0 ? 34 : parent.height - 6
            color: "transparent"
            border.color: Theme.accent
            border.width: 2
            radius: Theme.r(4)
            z: 5
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            /* Dragging moves rows; the wheel and the bar scroll. */
            interactive: false
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            /* Indexes: a switch does not rebuild the rows. */
            model: dock.rows.length
            /* The group header renamed in place (-1: none). */
            property int renaming: -1
            /* While a row is dragged: where it would go (a row of rows), and the line's y. */
            property int dropTo: -1
            property real dropY: -1
            function placeAt(y) {
                const item = itemAt(10, y)
                if (!item) {
                    dropTo = dock.rows.length
                    dropY = contentHeight
                    return
                }
                const below = y > item.y + item.height / 2
                dropTo = item.index + (below ? 1 : 0)
                dropY = below ? item.y + item.height : item.y
            }
            Rectangle {
                parent: list.contentItem
                visible: list.dropY >= 0
                y: list.dropY - 1
                width: list.width
                height: 2
                color: Theme.accent
                z: 10
            }
            delegate: Item {
                id: entry
                required property int index
                readonly property var row: dock.rows[index] || ({})
                width: ListView.view.width
                height: 34
                opacity: rowDrag.active ? 0.5 : 1
                Loader {
                    anchors.fill: parent
                    sourceComponent: entry.row.transitions ? transitionsRow : entry.row.header ? groupRow : keyRow
                }
                /* Drag a key, a group or the Transitions row to another place. */
                DragHandler {
                    id: rowDrag
                    target: null
                    xAxis.enabled: false
                    acceptedButtons: Qt.LeftButton
                    onCentroidChanged: if (active) list.placeAt(entry.mapToItem(list.contentItem, centroid.position).y)
                    onActiveChanged: {
                        if (active) {
                            list.placeAt(entry.mapToItem(list.contentItem, centroid.position).y)
                        } else {
                            const to = list.dropTo
                            list.dropTo = -1
                            list.dropY = -1
                            if (to >= 0)
                                dock.drop(entry.index, to)
                        }
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: {
                        if (entry.row.header) {
                            groupMenu.group = entry.row.header
                            groupMenu.popup()
                        } else if (entry.row.key) {
                            keyMenu.key = entry.row.key
                            keyMenu.popup()
                        }
                    }
                }

                Component {
                    id: transitionsRow
                    Rectangle {
                        radius: Theme.r(4)
                        color: Theme.selection
                        border.color: Theme.accent
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 6
                            spacing: 6
                            FluxIcon { name: "transition"; size: 16; color: Theme.accentText }
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("Transitions")
                                color: Theme.bright
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                font.weight: Font.DemiBold
                                HoverHandler { id: transitionsHover }
                                ToolTip.visible: transitionsHover.hovered
                                ToolTip.delay: 500
                                ToolTip.text: qsTr("The scene transitions. Graphics above stay over them; graphics below change with the scenes.")
                            }
                            FluxButton {
                                iconName: "move-up"; compact: true; tone: "transparent"; textColor: Theme.muted
                                enabled: EngineController.transitionsLayer > 0
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Move up")
                                onClicked: EngineController.moveTransitionsLayer(-1)
                            }
                            FluxButton {
                                iconName: "move-down"; compact: true; tone: "transparent"; textColor: Theme.muted
                                enabled: EngineController.transitionsLayer < dock.units
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Move down")
                                onClicked: EngineController.moveTransitionsLayer(1)
                            }
                        }
                    }
                }

                Component {
                    id: keyRow
                    Item {
                        readonly property var key: entry.row.key || ({})
                        SelectableRow {
                            anchors.fill: parent
                            anchors.leftMargin: parent.key.group ? 14 : 0
                            readonly property var key: parent.key
                            iconName: key.kind === "scene" ? "scene" : "source-title"
                            label: key.name || ""
                            live: key.on === true
                            trailing: [
                                FluxButton {
                                    iconName: "transition"; compact: true; tone: "transparent"
                                    textColor: key.transition !== "fade" || key.transitionMs > 0 ? Theme.accentText : Theme.muted
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Transition")
                                    onClicked: { transitionMenu.target = key.key; transitionMenu.popup() }
                                },
                                FluxButton {
                                    iconName: "move-up"; compact: true; tone: "transparent"; textColor: Theme.muted
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Move up")
                                    onClicked: EngineController.moveKey(key.key, -1)
                                },
                                FluxButton {
                                    iconName: "move-down"; compact: true; tone: "transparent"; textColor: Theme.muted
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Move down")
                                    onClicked: EngineController.moveKey(key.key, 1)
                                },
                                FluxButton {
                                    iconName: "remove"; compact: true; tone: "transparent"; textColor: Theme.muted
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Remove")
                                    onClicked: EngineController.removeKey(key.key)
                                },
                                Item {
                                    width: 48
                                    height: 28
                                    FluxSwitch {
                                        anchors.fill: parent
                                        checked: key.enabled === true
                                        onToggled: (on) => EngineController.setKeyOn(key.key, on)
                                    }
                                }
                            ]
                        }
                    }
                }
                Component {
                    id: groupRow
                    Rectangle {
                        id: header
                        readonly property var group: entry.row.header || ({})
                        readonly property bool renaming: list.renaming === entry.index
                        property bool cancelled: false
                        onRenamingChanged: if (renaming) {
                            cancelled = false
                            nameField.text = group.name
                            Qt.callLater(() => { if (renaming) { nameField.forceActiveFocus(); nameField.selectAll() } })
                        }
                        radius: Theme.r(4)
                        color: Theme.gutter
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 6
                            spacing: 2
                            Item {
                                Layout.preferredWidth: 22
                                Layout.preferredHeight: 28
                                Text {
                                    anchors.centerIn: parent
                                    text: header.group.expanded === false ? "▸" : "▾"
                                    color: Theme.muted
                                    font.pixelSize: Theme.fontSize + 2
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: EngineController.setKeyGroupExpanded(header.group.group, header.group.expanded === false)
                                    onDoubleClicked: {} /* two clicks: open and close, no rename */
                                }
                            }
                            Rectangle {
                                visible: header.group.on === true
                                Layout.preferredWidth: 6; Layout.preferredHeight: 6; radius: Theme.r(3)
                                color: Theme.live
                            }
                            Text {
                                visible: !header.renaming
                                Layout.fillWidth: true
                                Layout.leftMargin: 4
                                elide: Text.ElideRight
                                text: {
                                    const names = dock.sceneNames(header.group.scenes || [])
                                    return (header.group.name || "") + (names ? "  · " + names : "")
                                }
                                color: Theme.bright
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                font.weight: Font.DemiBold
                                TapHandler {
                                    onDoubleTapped: list.renaming = entry.index
                                }
                            }
                            FormField {
                                id: nameField
                                visible: header.renaming
                                Layout.fillWidth: true
                                Keys.onPressed: (event) => {
                                    if (event.key === Qt.Key_Escape) {
                                        header.cancelled = true
                                        list.renaming = -1
                                        event.accepted = true
                                    }
                                }
                                onEditingFinished: {
                                    if (!header.renaming)
                                        return
                                    list.renaming = -1
                                    if (!header.cancelled)
                                        EngineController.renameKeyGroup(header.group.group, text)
                                }
                            }
                            FluxButton {
                                id: scenesButton
                                iconName: "scene"; compact: true; tone: "transparent"
                                textColor: (header.group.scenes || []).length ? Theme.accentText : Theme.muted
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Scenes it goes on with")
                                onClicked: scenesMenu.openFor(header.group.group, scenesButton)
                            }
                            FluxButton {
                                id: groupAdd
                                iconName: "add"; compact: true; tone: "transparent"; textColor: Theme.muted
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Add to the group")
                                onClicked: addMenu.openFor(header.group.group, groupAdd)
                            }
                            FluxButton {
                                iconName: "move-up"; compact: true; tone: "transparent"; textColor: Theme.muted
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Move the group up")
                                onClicked: EngineController.moveKeyGroup(header.group.group, -1)
                            }
                            FluxButton {
                                iconName: "move-down"; compact: true; tone: "transparent"; textColor: Theme.muted
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Move the group down")
                                onClicked: EngineController.moveKeyGroup(header.group.group, 1)
                            }
                            FluxButton {
                                iconName: "remove"; compact: true; tone: "transparent"; textColor: Theme.muted
                                ToolTip.visible: hovered; ToolTip.text: qsTr("Remove the group")
                                onClicked: EngineController.removeKeyGroup(header.group.group)
                            }
                            Item {
                                Layout.preferredWidth: 48
                                Layout.preferredHeight: 28
                                FluxSwitch {
                                    anchors.fill: parent
                                    checked: header.group.on === true
                                    onToggled: (on) => EngineController.setKeyGroupOn(header.group.group, on)
                                }
                            }
                        }
                    }
                }
            }
        }
        NumberField {
            label: qsTr("Duration")
            suffix: "ms"
            value: EngineController.keyFadeMs
            onCommitted: (v) => EngineController.keyFadeMs = v
        }
    }
}
