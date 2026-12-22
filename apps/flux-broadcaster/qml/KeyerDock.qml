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
    /* The keys without a group, then each group and its keys. */
    readonly property var rows: {
        const list = keys.filter(k => k.group === 0).map(k => ({ key: k }))
        for (const group of groups) {
            list.push({ header: group })
            if (group.expanded !== false)
                for (const k of keys.filter(k => k.group === group.group))
                    list.push({ key: k })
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
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            /* Indexes: a switch does not rebuild the rows. */
            model: dock.rows.length
            delegate: Loader {
                id: entry
                required property int index
                readonly property var row: dock.rows[index] || ({})
                width: ListView.view.width
                height: 34
                sourceComponent: row.transitions ? transitionsRow : row.header ? groupRow : keyRow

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
                        property bool renaming: false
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
                                TapHandler {
                                    gesturePolicy: TapHandler.ReleaseWithinBounds
                                    onTapped: EngineController.setKeyGroupExpanded(header.group.group, header.group.expanded === false)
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
                                    onDoubleTapped: {
                                        header.renaming = true
                                        nameField.text = header.group.name
                                        nameField.forceActiveFocus()
                                        nameField.selectAll()
                                    }
                                }
                            }
                            FormField {
                                id: nameField
                                visible: header.renaming
                                Layout.fillWidth: true
                                onEditingFinished: {
                                    if (!header.renaming) return
                                    header.renaming = false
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
            label: qsTr("Fade")
            suffix: "ms"
            value: EngineController.keyFadeMs
            onCommitted: (v) => EngineController.keyFadeMs = v
        }
    }
}
