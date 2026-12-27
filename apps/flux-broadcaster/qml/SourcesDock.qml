import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The Sources list, as OBS's: add new or existing, remove, order, groups,
 * Ctrl and Shift selection, dragging, copy and paste, and the right-click
 * menu (Transform, colour, show and hide transitions, filters, settings).
 * Del removes, F2 renames, Ctrl+C / Ctrl+V copy and paste a reference. */
Panel {
    id: dock
    title: qsTr("Sources")
    property var settingsWindow

    readonly property var layers: EngineController.layers
    readonly property var groups: EngineController.layerGroups
    readonly property var selection: EngineController.selection
    readonly property int current: EngineController.selectedLayer
    readonly property bool editable: EngineController.layout !== "follows"
    /* The list as shown: group headers over their layers. */
    readonly property var rows: {
        const list = []
        let open = 0
        for (let i = 0; i < layers.length; ++i) {
            const layer = layers[i]
            const group = groups.find(g => g.group === layer.group)
            if (group && open !== group.group)
                list.push({ header: group })
            open = group ? group.group : 0
            if (!group || group.expanded)
                list.push({ layer: layer, index: i })
        }
        return list
    }

    function openAdd(kind) { addSource.start(kind) }
    /* The chosen source's menu, at the mouse (the preview opens it too). */
    function openItemMenu() { itemMenu.popup() }
    /* The Add source window shows the scenes' pictures. */
    readonly property bool showsScenes: addSource.visible && addSource.section === "scene"
    /* Rename in the list (as OBS), or in a dialog when the row is hidden in
     * a closed group. */
    function renameLayer(index) {
        const at = rows.findIndex(r => r.layer && r.index === index)
        if (at >= 0)
            list.rename(at)
        else
            renamer.start(layers[index].source, layers[index].name, 0)
    }
    function renameGroup(group) {
        const at = rows.findIndex(r => r.header && r.header.group === group)
        if (at >= 0)
            list.rename(at)
    }
    function editSettings(page) {
        if (current >= 0 && current < layers.length)
            settingsWindow.edit(layers[current].source, page)
    }
    function confirmRemove() {
        if (selection.length === 0)
            return
        confirm.group = 0
        confirm.text = selection.length === 1 ? qsTr("Remove “%1” from the scene?").arg(layers[current].name)
                                              : qsTr("Remove %1 sources from the scene?").arg(selection.length)
        confirm.open()
    }
    /* The keys of the list and of the preview. */
    function handleKey(event) {
        const ctrl = event.modifiers & Qt.ControlModifier
        if (event.key === Qt.Key_Delete)
            confirmRemove()
        else if (ctrl && event.key === Qt.Key_C)
            EngineController.copySelected()
        else if (ctrl && event.key === Qt.Key_V)
            EngineController.pasteLayers(true)
        else if (event.key === Qt.Key_F2 && current >= 0)
            renameLayer(current)
        else
            return false
        return true
    }

    /* From the right: Add, Up, Down, Remove, Settings. */
    toolbar: [
        FluxButton { iconName: "settings"; compact: true; tone: "transparent"; enabled: dock.current >= 0
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Source properties")
                     onClicked: dock.editSettings() },
        FluxButton { iconName: "remove"; compact: true; tone: "transparent"; enabled: dock.selection.length > 0
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Remove source")
                     onClicked: dock.confirmRemove() },
        FluxButton { iconName: "move-down"; compact: true; tone: "transparent"; enabled: dock.selection.length > 0
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Move down")
                     onClicked: EngineController.orderSelected("down") },
        FluxButton { iconName: "move-up"; compact: true; tone: "transparent"; enabled: dock.selection.length > 0
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Move up")
                     onClicked: EngineController.orderSelected("up") },
        FluxButton { iconName: "add"; compact: true; tone: "transparent"
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Add source")
                     onClicked: addSource.start() }
    ]

    AddSourceWindow {
        id: addSource
        onAdded: (source) => dock.settingsWindow.edit(source)
    }

    FluxDialog {
        id: confirm
        property string text
        property int group: 0
        title: qsTr("Remove")
        acceptText: qsTr("Remove")
        destructive: true
        onAccepted: group ? EngineController.removeGroup(group) : EngineController.removeSelected()
        Text { width: confirm.availableWidth; wrapMode: Text.WordWrap; text: confirm.text; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
    }

    GroupSettingsWindow { id: groupSettings }

    /* A new name for a source or a group. */
    FluxDialog {
        id: renamer
        property int source: 0
        property int group: 0
        function start(sourceId, name, groupId) {
            source = sourceId
            group = groupId
            field.text = name
            open()
            field.forceActiveFocus()
            field.selectAll()
        }
        title: qsTr("Rename")
        acceptText: qsTr("Rename")
        onAccepted: group ? EngineController.renameGroup(group, field.text) : EngineController.renameSource(source, field.text)
        FormField { id: field; width: renamer.availableWidth; onAccepted: renamer.accept() }
    }

    component TransitionMenu: FluxMenu {
        id: menu
        property bool show: true
        readonly property var now: (dock.layers[dock.current] || {})[show ? "show" : "hide"] || ({ kind: "none", direction: "left", ms: 300 })
        function apply(kind, direction, ms) { EngineController.setItemTransition(menu.show, kind, direction, ms) }
        Repeater {
            model: [{ kind: "none", icon: "none", label: qsTr("None") }, { kind: "fade", icon: "transition", label: qsTr("Fade") },
                    { kind: "slide", icon: "arrows-shuffle", label: qsTr("Slide") },
                    { kind: "swipe", icon: "next", label: qsTr("Swipe") }]
            delegate: FluxMenuItem {
                required property var modelData
                iconName: modelData.icon
                text: modelData.label
                checkable: true
                checked: menu.now.kind === modelData.kind
                onTriggered: menu.apply(modelData.kind, menu.now.direction, menu.now.ms)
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
                checked: menu.now.direction === modelData.id
                enabled: menu.now.kind === "slide" || menu.now.kind === "swipe"
                onTriggered: menu.apply(menu.now.kind, modelData.id, menu.now.ms)
            }
        }
        FluxMenuSeparator {}
        NumberField {
            width: 200
            label: qsTr("Duration")
            suffix: "ms"
            value: menu.now.ms
            enabledEdit: menu.now.kind !== "none"
            onCommitted: (v) => menu.apply(menu.now.kind, menu.now.direction, v)
        }
    }

    FluxMenu {
        id: itemMenu
        FluxMenuItem { iconName: "add"; text: qsTr("Add source…"); onTriggered: addSource.start() }
        FluxMenuItem { iconName: "folders"; text: qsTr("Group selected"); onTriggered: EngineController.groupSelected() }
        FluxMenuItem { iconName: "rename"; text: qsTr("Rename"); onTriggered: dock.renameLayer(dock.current) }
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove"); onTriggered: dock.confirmRemove() }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "copy"; text: qsTr("Copy"); onTriggered: EngineController.copySelected() }
        FluxMenuItem { iconName: "link"; text: qsTr("Paste reference"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(true) }
        FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste duplicate"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(false) }
        FluxMenuItem { iconName: "filter"; text: qsTr("Copy filters"); onTriggered: EngineController.copyFilters() }
        FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste filters"); enabled: EngineController.canPasteFilters; onTriggered: EngineController.pasteFilters() }
        FluxMenuSeparator {}
        FluxMenu {
            title: qsTr("Order"); iconName: "stack-2"
            FluxMenuItem { iconName: "move-up"; text: qsTr("Move up"); onTriggered: EngineController.orderSelected("up") }
            FluxMenuItem { iconName: "move-down"; text: qsTr("Move down"); onTriggered: EngineController.orderSelected("down") }
            FluxMenuItem { iconName: "to-top"; text: qsTr("Move to top"); onTriggered: EngineController.orderSelected("top") }
            FluxMenuItem { iconName: "to-bottom"; text: qsTr("Move to bottom"); onTriggered: EngineController.orderSelected("bottom") }
        }
        FluxMenu {
            title: qsTr("Transform"); iconName: "stretch"
            FluxMenuItem { iconName: "restart"; text: qsTr("Reset transform"); onTriggered: EngineController.transformSelected("reset") }
            FluxMenuItem { iconName: "copy"; text: qsTr("Copy transform"); onTriggered: EngineController.copyTransform() }
            FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste transform"); enabled: EngineController.canPasteTransform; onTriggered: EngineController.pasteTransform() }
            FluxMenuSeparator {}
            FluxMenuItem { iconName: "rotate-cw"; text: qsTr("Rotate 90° clockwise"); onTriggered: EngineController.transformSelected("rotate_cw") }
            FluxMenuItem { iconName: "rotate-ccw"; text: qsTr("Rotate 90° counter-clockwise"); onTriggered: EngineController.transformSelected("rotate_ccw") }
            FluxMenuItem { iconName: "rotate-180"; text: qsTr("Rotate 180°"); onTriggered: EngineController.transformSelected("rotate_180") }
            FluxMenuItem { iconName: "flip-h"; text: qsTr("Flip horizontal"); onTriggered: EngineController.transformSelected("flip_h") }
            FluxMenuItem { iconName: "flip-v"; text: qsTr("Flip vertical"); onTriggered: EngineController.transformSelected("flip_v") }
            FluxMenuSeparator {}
            FluxMenuItem { iconName: "fit"; text: qsTr("Fit to screen"); onTriggered: EngineController.transformSelected("fit") }
            FluxMenuItem { iconName: "stretch"; text: qsTr("Stretch to screen"); onTriggered: EngineController.transformSelected("stretch") }
            FluxMenuItem { iconName: "center"; text: qsTr("Center to screen"); onTriggered: EngineController.transformSelected("center") }
            FluxMenuItem { iconName: "center-h"; text: qsTr("Center horizontally"); onTriggered: EngineController.transformSelected("center_h") }
            FluxMenuItem { iconName: "center-v"; text: qsTr("Center vertically"); onTriggered: EngineController.transformSelected("center_v") }
        }
        FluxMenu {
            title: qsTr("Bounding box"); iconName: "fit"
            Repeater {
                model: BoundsTypes.list
                delegate: FluxMenuItem {
                    required property var modelData
                    iconName: modelData.icon
                    text: modelData.label
                    checkable: true
                    checked: (EngineController.layer.bounds || "none") === modelData.id
                    enabled: EngineController.layer.locked !== true
                    onTriggered: EngineController.setSelectedBounds(modelData.id)
                }
            }
        }
        ColourMenu { onPicked: (color) => EngineController.setSelectedColor(color) }
        FluxMenu {
            title: qsTr("Blending mode"); iconName: "stack-2"
            Repeater {
                model: BlendModes.list
                delegate: FluxMenuItem {
                    required property var modelData
                    text: modelData.label
                    checkable: true
                    checked: (EngineController.layer.blend || "normal") === modelData.id
                    enabled: EngineController.layer.locked !== true
                    onTriggered: EngineController.setSelectedBlend(modelData.id)
                }
            }
        }
        FluxMenu {
            id: cameraMenu
            title: qsTr("Camera in this scene"); iconName: "source-camera"
            readonly property var cameras: EngineController.cameras.filter(c => c.source === EngineController.layer.source)
            enabled: cameras.length > 1
            Repeater {
                model: [{ camera: "", name: qsTr("The source's camera") }].concat(cameraMenu.cameras)
                delegate: FluxMenuItem {
                    required property var modelData
                    text: modelData.name
                    checkable: true
                    checked: (EngineController.layer.camera || "") === modelData.camera
                    onTriggered: EngineController.setLayerCamera(dock.current, modelData.camera)
                }
            }
        }
        TransitionMenu { title: qsTr("Show transition"); iconName: "visible"; show: true }
        TransitionMenu { title: qsTr("Hide transition"); iconName: "fxm-layer-hidden"; show: false }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "filter"; text: qsTr("Filters…"); onTriggered: dock.editSettings("filters") }
        FluxMenuItem { iconName: "settings"; text: qsTr("Settings…"); onTriggered: dock.editSettings() }
    }

    /* Right-click on the empty part of the list. */
    FluxMenu {
        id: emptyMenu
        FluxMenuItem { iconName: "add"; text: qsTr("Add source…"); onTriggered: addSource.start() }
        FluxMenuItem { iconName: "link"; text: qsTr("Paste reference"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(true) }
        FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste duplicate"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(false) }
        FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste filters"); enabled: EngineController.canPasteFilters && dock.current >= 0; onTriggered: EngineController.pasteFilters() }
    }

    FluxMenu {
        id: groupMenu
        property var group: ({})
        FluxMenuItem { iconName: "rename"; text: qsTr("Rename"); onTriggered: dock.renameGroup(groupMenu.group.group) }
        FluxMenuItem { iconName: groupMenu.group.expanded ? "arrow-up" : "arrow-down"
                       text: groupMenu.group.expanded ? qsTr("Collapse") : qsTr("Expand")
                       onTriggered: EngineController.setGroupFlag(groupMenu.group.group, "expanded", !groupMenu.group.expanded) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "copy"; text: qsTr("Copy group"); onTriggered: { EngineController.selectGroup(groupMenu.group.group); EngineController.copySelected() } }
        FluxMenuItem { iconName: "link"; text: qsTr("Paste reference"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(true) }
        FluxMenuItem { iconName: "clipboard"; text: qsTr("Paste duplicate"); enabled: EngineController.canPaste; onTriggered: EngineController.pasteLayers(false) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "filter"; text: qsTr("Filters…"); onTriggered: groupSettings.edit(groupMenu.group.group, groupMenu.group.name) }
        FluxMenuItem { iconName: "folder"; text: qsTr("Ungroup"); onTriggered: EngineController.ungroup(groupMenu.group.group) }
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove group and its sources")
                   onTriggered: { confirm.group = groupMenu.group.group
                                  confirm.text = qsTr("Remove the group “%1” and its sources?").arg(groupMenu.group.name)
                                  confirm.open() } }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "move-up"; text: qsTr("Move up"); onTriggered: { EngineController.selectGroup(groupMenu.group.group); EngineController.orderSelected("up") } }
        FluxMenuItem { iconName: "move-down"; text: qsTr("Move down"); onTriggered: { EngineController.selectGroup(groupMenu.group.group); EngineController.orderSelected("down") } }
    }

    /* On a further canvas: whether this scene has a layout of its own there. */
    Rectangle {
        id: layoutBanner
        visible: EngineController.layout !== "main"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 4
        height: visible ? layoutColumn.implicitHeight + 16 : 0
        radius: Theme.r(6)
        color: Theme.selection
        Column {
            id: layoutColumn
            x: 8; y: 8
            width: parent.width - 16
            spacing: 6
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: EngineController.layout === "follows"
                      ? qsTr("This canvas shows the main layout, scaled to fill it. New sources go to the main layout.")
                      : qsTr("This scene has its own layout on this canvas.")
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton {
                text: EngineController.layout === "follows" ? qsTr("Customise for this canvas") : qsTr("Follow the main layout")
                compact: true
                onClicked: EngineController.layout === "follows" ? EngineController.customizeLayout() : EngineController.followMainLayout()
            }
        }
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: 4
        anchors.topMargin: layoutBanner.visible ? layoutBanner.height + 8 : 4
        enabled: dock.editable
        opacity: enabled ? 1 : 0.55
        model: dock.rows.length
        spacing: 2
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Keys.onPressed: (event) => event.accepted = dock.handleKey(event)
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: (point) => {
                if (!list.itemAt(point.position.x + list.contentX, point.position.y + list.contentY))
                    emptyMenu.popup()
            }
        }

        /* Where a dragged row would go: the y of the line, -1 while none. */
        property real dropY: -1

        /* The row being renamed in place (-1: none). */
        property int renaming: -1
        function rename(row) {
            renaming = row
            positionViewAtIndex(row, ListView.Contain)
        }

        /* The place under `y` of the content: {to, group, y}. A whole group
         * (`whole`) goes before or after other groups, never into one. */
        function dropAt(y, whole) {
            const item = itemAt(10, y)
            if (!item)
                return { to: dock.layers.length, group: 0, y: contentHeight }
            const row = item.row
            const below = y > item.y + item.height / 2
            if (whole) {
                const g = row.header ? row.header.group : row.layer.group
                if (!g)
                    return { to: row.index + (below ? 1 : 0), group: 0, y: below ? item.y + item.height : item.y }
                /* Before the group, or after its last layer. */
                const first = dock.layers.findIndex(l => l.group === g)
                let last = first
                while (last + 1 < dock.layers.length && dock.layers[last + 1].group === g)
                    ++last
                const rowsOf = dock.rows.map((r, i) => i).filter(i => (dock.rows[i].header && dock.rows[i].header.group === g)
                                                               || (dock.rows[i].layer && dock.rows[i].layer.group === g))
                const lastRow = itemAtIndex(rowsOf[rowsOf.length - 1])
                const firstRow = itemAtIndex(rowsOf[0])
                const after = row.header ? below && !row.header.expanded : below && row.index === last
                return after ? { to: last + 1, group: 0, y: lastRow ? lastRow.y + lastRow.height : item.y + item.height }
                             : { to: first, group: 0, y: firstRow ? firstRow.y : item.y }
            }
            if (row.header) {
                const first = dock.layers.findIndex(l => l.group === row.header.group)
                /* On the lower half: into the group; above it: before it. */
                return below ? { to: first, group: row.header.group, y: item.y + item.height }
                             : { to: first, group: 0, y: item.y }
            }
            return { to: row.index + (below ? 1 : 0), group: row.layer.group, y: below ? item.y + item.height : item.y }
        }

        Rectangle {
            parent: list.contentItem
            visible: list.dropY >= 0
            y: list.dropY - 1
            width: list.width
            height: 2
            color: Theme.accent
            z: 2
        }

        delegate: Rectangle {
            id: entry
            required property int index
            readonly property var row: dock.rows[index] || ({})
            readonly property var item: row.layer || null
            readonly property var header: row.header || null
            /* A group: all of its layers chosen. */
            readonly property bool selected: item ? dock.selection.indexOf(row.index) >= 0
                                           : header ? dock.layers.length > 0 && dock.layers.every((l, i) => l.group !== header.group || dock.selection.indexOf(i) >= 0)
                                                      && dock.layers.some(l => l.group === header.group)
                                           : false
            width: ListView.view.width
            height: header ? 30 : 40
            radius: Theme.r(4)
            color: selected ? Theme.selection : mouse.containsMouse ? Theme.hover : header ? Theme.gutter : "transparent"

            Rectangle {
                visible: entry.item !== null && entry.item.color !== ""
                width: 3
                height: parent.height - 6
                anchors.verticalCenter: parent.verticalCenter
                radius: Theme.r(1.5)
                color: entry.item && entry.item.color !== "" ? entry.item.color : "transparent"
            }
            MouseArea {
                id: mouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                preventStealing: true
                property real pressedAt: 0
                property bool dragging: false
                onPressed: (event) => {
                    list.forceActiveFocus()
                    pressedAt = event.y
                    dragging = false
                    if (!entry.item)
                        return
                    if (event.button === Qt.RightButton) {
                        if (!entry.selected)
                            EngineController.selectedLayer = entry.row.index
                    } else if (event.modifiers & Qt.ControlModifier) {
                        EngineController.toggleSelected(entry.row.index)
                    } else if (event.modifiers & Qt.ShiftModifier) {
                        EngineController.selectTo(entry.row.index)
                    } else if (!entry.selected) {
                        EngineController.selectedLayer = entry.row.index
                    }
                }
                onPositionChanged: (event) => {
                    if (!(entry.item || entry.header) || !(pressedButtons & Qt.LeftButton))
                        return
                    if (Math.abs(event.y - pressedAt) > 6)
                        dragging = true
                    if (dragging)
                        list.dropY = list.dropAt(mapToItem(list.contentItem, event.x, event.y).y, entry.header !== null).y
                }
                onCanceled: { dragging = false; list.dropY = -1 }
                onReleased: (event) => {
                    list.dropY = -1
                    if (dragging) {
                        dragging = false
                        const at = list.dropAt(mapToItem(list.contentItem, event.x, event.y).y, entry.header !== null)
                        if (entry.header)
                            EngineController.dragGroup(entry.header.group, at.to)
                        else
                            EngineController.dragLayer(entry.row.index, at.to, at.group)
                    } else if (event.button === Qt.RightButton) {
                        if (entry.header) {
                            groupMenu.group = entry.header
                            groupMenu.popup()
                        } else {
                            itemMenu.popup()
                        }
                    } else if (entry.header) {
                        EngineController.selectGroup(entry.header.group)
                    } else if (!(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) {
                        EngineController.selectedLayer = entry.row.index
                    }
                }
                /* As OBS: a group is renamed, a source's properties open. */
                onDoubleClicked: entry.header ? list.rename(entry.index) : dock.editSettings()
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: entry.item && entry.item.group ? 24 : 8
                anchors.rightMargin: 6
                spacing: 8
                /* Open or close the group: its own clicks, not the row's. */
                Item {
                    visible: entry.header !== null
                    Layout.preferredWidth: 20
                    Layout.preferredHeight: parent.height
                    Text {
                        anchors.centerIn: parent
                        text: entry.header && entry.header.expanded ? "▾" : "▸"
                        color: arrowMouse.containsMouse ? Theme.bright : Theme.muted
                        font.pixelSize: Theme.fontSize + 2
                    }
                    MouseArea {
                        id: arrowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: EngineController.setGroupFlag(entry.header.group, "expanded", !entry.header.expanded)
                        onDoubleClicked: {} /* two clicks: open and close, no rename */
                    }
                }
                FluxIcon { name: entry.header ? "folders" : entry.item ? entry.item.icon : "scene"; size: 16; color: entry.selected ? Theme.bright : Theme.muted }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    opacity: (entry.header ? entry.header.visible : entry.item && entry.item.visible) ? 1 : 0.5
                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: entry.header ? entry.header.name : entry.item ? entry.item.name : ""
                        color: entry.selected ? Theme.bright : Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: entry.header ? Font.DemiBold : Font.Normal
                    }
                    Text {
                        id: stateText
                        visible: text !== ""
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        /* A problem that does not fit is read by pointing at it. */
                        HoverHandler { id: stateHover }
                        ToolTip.visible: stateHover.hovered && stateText.truncated && entry.item !== null
                                         && (entry.item.health === "warn" || entry.item.health === "bad")
                        ToolTip.delay: 400
                        ToolTip.text: text
                        text: entry.item ? entry.item.status || "" : ""
                        color: entry.item && entry.item.health === "bad" ? Theme.live
                             : entry.item && entry.item.health === "warn" ? Theme.warning : Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
                IconToggle {
                    name: "visible"
                    on: entry.header ? entry.header.visible : entry.item !== null && entry.item.visible
                    onClicked: entry.header ? EngineController.setGroupFlag(entry.header.group, "visible", !entry.header.visible)
                                            : EngineController.setLayerVisible(entry.row.index, !entry.item.visible)
                }
                IconToggle {
                    name: "lock"
                    on: entry.header ? entry.header.locked : entry.item !== null && entry.item.locked
                    onClicked: entry.header ? EngineController.setGroupFlag(entry.header.group, "locked", !entry.header.locked)
                                            : EngineController.setLayerLocked(entry.row.index, !entry.item.locked)
                }
            }
            /* Renamed in place: Enter or leaving it keeps the name, Escape does not. */
            TextField {
                id: nameField
                readonly property bool active: list.renaming === entry.index
                visible: active
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: (entry.item && entry.item.group ? 24 : 8) + (entry.header ? 28 : 0) + 24
                anchors.rightMargin: 60
                height: 26
                z: 3
                color: Theme.bright
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: Theme.accent }
                property bool cancelled: false
                onActiveChanged: if (active) {
                    cancelled = false
                    text = entry.header ? entry.header.name : entry.item ? entry.item.name : ""
                    /* After a menu closes, or it takes the focus back. */
                    Qt.callLater(() => { if (active) { forceActiveFocus(); selectAll() } })
                }
                function finish() {
                    if (!active)
                        return
                    list.renaming = -1
                    if (cancelled || text.trim() === "")
                        return
                    if (entry.header)
                        EngineController.renameGroup(entry.header.group, text)
                    else if (entry.item)
                        EngineController.renameSource(entry.item.source, text)
                    list.forceActiveFocus()
                }
                onEditingFinished: finish()
                Keys.onEscapePressed: { cancelled = true; finish(); list.forceActiveFocus() }
            }
        }
    }
    /* Pictures, video and sound dropped on the list become sources. */
    DropArea {
        anchors.fill: parent
        enabled: dock.editable
        readonly property string graphicMime: "application/x-flux-graphic"
        /* A scene dragged from the Scenes dock becomes a scene source. */
        readonly property string sceneMime: "application/x-flux-scene"
        function otherScenes() { return EngineController.targets("scene").map(t => t.id) }
        onEntered: (drag) => drag.accepted = drag.formats.indexOf(graphicMime) >= 0
                                             || drag.formats.indexOf(sceneMime) >= 0
                                             || (drag.hasUrls && EngineController.acceptsFiles(drag.urls, "sources"))
        onDropped: (drop) => {
            if (drop.formats.indexOf(sceneMime) >= 0) {
                const allowed = otherScenes()
                drop.getDataAsString(sceneMime).split("\n").forEach(id => {
                    if (id !== "" && allowed.indexOf(id) >= 0)
                        EngineController.addSource("scene", id, "", "", true)
                })
                drop.acceptProposedAction()
            } else if (drop.formats.indexOf(graphicMime) >= 0) {
                drop.getDataAsString(graphicMime).split("\n").forEach(id => { if (id !== "") EngineController.addGraphicToScene(id) })
                drop.acceptProposedAction()
            } else
                EngineController.dropFiles(drop.urls, "sources")
        }
    }
    Text {
        visible: dock.layers.length === 0
        anchors.centerIn: parent
        text: qsTr("No sources. Add one with + or drop files here")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
}
