import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The scenes dock: a list, a list with thumbnails, or a grid of thumbnails,
 * with a size for the thumbnails. The engine draws thumbnails only while
 * this dock shows them. The view is kept in layouts.json ("views.scenes"). */
Panel {
    id: dock
    property var manager

    readonly property var view: Object.assign({ mode: "grid", listSize: 28, gridSize: 100 },
                                              (manager && manager.views && manager.views.scenes) || {})
    readonly property string mode: view.mode
    readonly property real aspect: EngineController.canvasAspect > 0 ? EngineController.canvasAspect : 16 / 9

    function setView(change) {
        if (manager)
            manager.setView("scenes", Object.assign({}, view, change))
    }

    /* The scenes listed: hidden ones only while all are shown. Each keeps
     * its place in the engine's list as "at". */
    readonly property bool showHidden: view.showHidden === true
    readonly property var shown: EngineController.scenes
        .map((scene, at) => Object.assign({ at: at }, scene))
        .filter(scene => dock.showHidden || !scene.hidden)
    function shownPosition(at) { return shown.findIndex(scene => scene.at === at) }
    function canMove(at, delta) {
        const p = shownPosition(at)
        return p >= 0 && p + delta >= 0 && p + delta < shown.length
    }
    /* Past the next listed scene, over any hidden ones between. */
    function move(at, delta) {
        if (canMove(at, delta)) {
            const target = shown[shownPosition(at) + delta].at
            EngineController.dragScene(at, delta < 0 ? target : target + 1)
        }
    }

    /* Another window shows them too. */
    property bool thumbnailsWanted: false
    Binding {
        target: EngineController
        property: "sceneThumbnails"
        value: (dock.mode !== "list" && dock.visible) || dock.thumbnailsWanted
    }

    actions: FluxButton {
        id: viewButton
        iconName: dock.mode === "grid" ? "view-grid" : dock.mode === "thumbs" ? "view-thumbs" : "view-list"
        compact: true; tone: "transparent"
        ToolTip.visible: hovered && !viewMenu.visible; ToolTip.text: qsTr("View")
        onClicked: viewMenu.visible ? viewMenu.close() : viewMenu.open()
    }
    /* From the right: Add, Up, Down, Remove, Filters, Show all, then View. */
    toolbar: [
        FluxButton { iconName: "visible"; compact: true; tone: "transparent"; checked: dock.showHidden
                     ToolTip.visible: hovered
                     ToolTip.text: dock.showHidden ? qsTr("Leave hidden scenes out") : qsTr("Show all scenes, hidden ones too")
                     onClicked: dock.setView({ showHidden: !dock.showHidden }) },
        FluxButton { iconName: "filter"; compact: true; tone: "transparent"; enabled: EngineController.editIndex >= 0
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Scene filters")
                     onClicked: sceneSettings.edit(EngineController.editIndex) },
        FluxButton { iconName: "remove"; compact: true; tone: "transparent"; enabled: EngineController.scenes.length > 1
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Remove scene")
                     onClicked: EngineController.removeScene(EngineController.editIndex) },
        FluxButton { iconName: "move-down"; compact: true; tone: "transparent"
                     enabled: dock.canMove(EngineController.editIndex, 1)
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Move scene down")
                     onClicked: dock.move(EngineController.editIndex, 1) },
        FluxButton { iconName: "move-up"; compact: true; tone: "transparent"; enabled: dock.canMove(EngineController.editIndex, -1)
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Move scene up")
                     onClicked: dock.move(EngineController.editIndex, -1) },
        FluxButton { iconName: "add"; compact: true; tone: "transparent"
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Add scene")
                     onClicked: EngineController.addScene() }
    ]

    /* Right-click on the empty part of the list or grid. */
    FluxMenu {
        id: emptyMenu
        FluxMenuItem { iconName: "add"; text: qsTr("Add scene"); onTriggered: EngineController.addScene() }
    }

    /* View options, under the view button. */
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
                Slider {
                    id: sizeSlider
                    Layout.fillWidth: true
                    Layout.rightMargin: 6
                    enabled: dock.mode !== "list"
                    from: dock.mode === "grid" ? 100 : 28
                    to: dock.mode === "grid" ? 340 : 110
                    stepSize: 2
                    value: dock.mode === "grid" ? dock.view.gridSize : dock.view.listSize
                    onMoved: dock.setView(dock.mode === "grid" ? { gridSize: value } : { listSize: value })
                    background: Rectangle {
                        x: sizeSlider.leftPadding
                        y: sizeSlider.topPadding + sizeSlider.availableHeight / 2 - height / 2
                        width: sizeSlider.availableWidth
                        height: 3
                        radius: Theme.r(1.5)
                        color: Theme.border
                        Rectangle { width: sizeSlider.visualPosition * parent.width; height: parent.height; radius: Theme.r(1.5); color: Theme.accent }
                    }
                    handle: Rectangle {
                        x: sizeSlider.leftPadding + sizeSlider.visualPosition * (sizeSlider.availableWidth - width)
                        y: sizeSlider.topPadding + sizeSlider.availableHeight / 2 - height / 2
                        width: 12; height: 12; radius: Theme.r(6)
                        color: sizeSlider.pressed ? Theme.handlePressed : Theme.handle
                        border.color: Theme.handleBorder
                    }
                }
            }
        }
    }

    /* The newest thumbnail of a scene, or its icon until one arrives. */
    component SceneThumb: Rectangle {
        id: thumb
        property string sceneId
        readonly property string serial: EngineController.thumbnails[sceneId] || ""
        color: "#0b0b0d"
        radius: Theme.r(3)
        Image {
            anchors.fill: parent
            anchors.margins: 1
            source: thumb.serial ? "image://scenes/" + thumb.sceneId + "?" + thumb.serial : ""
            cache: false
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
        }
        FluxIcon { visible: !thumb.serial; anchors.centerIn: parent; name: "scene"; size: 18; color: Theme.disabled }
    }

    SceneSettingsWindow { id: sceneSettings }
    /* Right click on a scene. */
    FluxMenu {
        id: sceneMenu
        property int sceneIndex: -1
        property var renamer: null
        FluxMenuItem { iconName: "rename"; text: qsTr("Rename"); onTriggered: if (sceneMenu.renamer) sceneMenu.renamer() }
        FluxMenuItem { iconName: "filter"; text: qsTr("Filters…"); onTriggered: sceneSettings.edit(sceneMenu.sceneIndex) }
        FluxMenuItem { iconName: "source-display"; text: qsTr("Projector…")
                   onTriggered: dock.projectorRequested(EngineController.scenes[sceneMenu.sceneIndex].id) }
        FluxMenuItem { iconName: "copy"; text: qsTr("Duplicate"); onTriggered: EngineController.duplicateScene(sceneMenu.sceneIndex) }
        FluxMenuItem { iconName: "move-up"; text: qsTr("Move up"); enabled: dock.canMove(sceneMenu.sceneIndex, -1)
                   onTriggered: dock.move(sceneMenu.sceneIndex, -1) }
        FluxMenuItem { iconName: "move-down"; text: qsTr("Move down"); enabled: dock.canMove(sceneMenu.sceneIndex, 1)
                   onTriggered: dock.move(sceneMenu.sceneIndex, 1) }
        FluxMenuItem {
            readonly property var scene: EngineController.scenes[sceneMenu.sceneIndex]
            readonly property bool isHidden: scene !== undefined && scene.hidden === true
            iconName: "visible"
            text: isHidden ? qsTr("Show in the list") : qsTr("Hide")
            onTriggered: EngineController.setSceneHidden(sceneMenu.sceneIndex, !isHidden)
        }
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove"); enabled: EngineController.scenes.length > 1
                   onTriggered: EngineController.removeScene(sceneMenu.sceneIndex) }
        ColourMenu { onPicked: (color) => EngineController.setSceneColor(sceneMenu.sceneIndex, color) }
        FluxMenuSeparator {}
        /* The transition this scene comes to the program with. */
        FluxMenu {
            id: overrideMenu
            title: qsTr("Transition override"); iconName: "transition"
                        property var now: ({ transition: 0, ms: 300 })
            function read() { now = EngineController.sceneTransition(sceneMenu.sceneIndex) }
            function apply(transition, ms) {
                EngineController.setSceneTransition(sceneMenu.sceneIndex, transition, ms)
                read()
            }
            onAboutToShow: read()
            FluxMenuItem {
                iconName: "none"; text: qsTr("None"); checkable: true
                checked: overrideMenu.now.transition === 0
                onTriggered: overrideMenu.apply(0, overrideMenu.now.ms)
            }
            Repeater {
                model: EngineController.transitions
                delegate: FluxMenuItem {
                    required property var modelData
                    iconName: "transition"
                    text: modelData.name
                    checkable: true
                    checked: overrideMenu.now.transition === modelData.id
                    onTriggered: overrideMenu.apply(modelData.id, overrideMenu.now.ms)
                }
            }
            FluxMenuSeparator {}
            NumberField {
                width: 200
                label: qsTr("Duration")
                suffix: "ms"
                enabledEdit: overrideMenu.now.transition !== 0
                value: overrideMenu.now.ms
                onCommitted: (v) => overrideMenu.apply(overrideMenu.now.transition, v)
            }
        }
    }
    signal projectorRequested(int sceneId)
    function openMenu(index, renamer) {
        sceneMenu.sceneIndex = index
        sceneMenu.renamer = renamer
        sceneMenu.popup()
    }

    /* A scene dragged within the dock goes to another place in the list (it
     * is still dragged to the Sources and the Downstream Keyer as before). */
    component SceneReorder: DropArea {
        id: reorder
        required property var view
        /* grid: before or after the cell under the pointer; list: the row. */
        property bool grid: false
        readonly property string sceneMime: "application/x-flux-scene"
        property int to: -1
        property rect marker: Qt.rect(0, 0, 0, 0)
        function look(x, y) {
            const p = view.mapFromItem(reorder, x, y)
            const cx = p.x + view.contentX, cy = p.y + view.contentY
            const item = view.itemAt(cx, cy)
            if (!item) {
                to = EngineController.scenes.length
                const last = view.itemAtIndex(dock.shown.length - 1)
                marker = last ? (grid ? Qt.rect(last.x + last.width - 1, last.y, 3, last.height)
                                      : Qt.rect(0, last.y + last.height, view.width, 3))
                              : Qt.rect(0, 0, view.width, 3)
                return
            }
            const after = grid ? cx > item.x + item.width / 2 : cy > item.y + item.height / 2
            to = item.at + (after ? 1 : 0)
            marker = grid ? Qt.rect(after ? item.x + item.width - 1 : item.x - 1, item.y, 3, item.height)
                          : Qt.rect(0, (after ? item.y + item.height : item.y) - 1, view.width, 3)
        }
        anchors.fill: view
        onEntered: (drag) => {
            drag.accepted = drag.formats.indexOf(sceneMime) >= 0
            if (drag.accepted)
                look(drag.x, drag.y)
        }
        onPositionChanged: (drag) => look(drag.x, drag.y)
        onExited: to = -1
        onDropped: (drop) => {
            look(drop.x, drop.y)
            const at = to
            to = -1
            const index = EngineController.scenes.findIndex(s => String(s.id) === drop.getDataAsString(sceneMime).split("\n")[0])
            if (index >= 0 && at >= 0) {
                EngineController.dragScene(index, at)
                drop.acceptProposedAction()
            }
        }
        Rectangle {
            parent: reorder.view.contentItem
            visible: reorder.containsDrag && reorder.to >= 0
            x: reorder.marker.x
            y: reorder.marker.y
            width: reorder.marker.width
            height: reorder.marker.height
            color: Theme.accent
            z: 10
        }
    }

    /* Double-click on a scene: rename it in place. */
    component RenameField: TextField {
        property int sceneIndex: -1
        visible: false
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: Theme.accent }
        function start(name) { text = name; visible = true; forceActiveFocus(); selectAll() }
        onEditingFinished: { if (visible) EngineController.renameScene(sceneIndex, text); visible = false }
        Keys.onEscapePressed: visible = false
    }

    ListView {
        id: list
        visible: dock.mode !== "grid"
        anchors.fill: parent
        anchors.margins: 4
        model: dock.shown
        spacing: 2
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        onContentHeightChanged: Qt.callLater(() => list.positionViewAtIndex(Math.max(0, dock.shownPosition(EngineController.editIndex)), ListView.Contain))
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: (point) => {
                if (!list.itemAt(point.position.x + list.contentX, point.position.y + list.contentY))
                    emptyMenu.popup()
            }
        }
        delegate: SelectableRow {
            id: sceneRow
            required property var modelData
            readonly property int at: modelData.at
            opacity: modelData.hidden ? 0.45 : 1
            readonly property bool thumbs: dock.mode === "thumbs"
            width: ListView.view.width
            height: thumbs ? dock.view.listSize + 8 : 34
            iconName: thumbs ? "" : "scene"
            label: modelData.name
            detail: modelData.layerCount
            selected: at === EngineController.editIndex
            Rectangle {
                visible: sceneRow.modelData.color !== ""
                width: 3
                height: parent.height - 6
                anchors.verticalCenter: parent.verticalCenter
                radius: Theme.r(1.5)
                color: sceneRow.modelData.color || "transparent"
            }
            live: at === EngineController.programIndex
            leading: thumbs ? thumbComponent : null
            onClicked: EngineController.activateScene(at)

            Component {
                id: thumbComponent
                SceneThumb {
                    sceneId: sceneRow.modelData.id
                    implicitHeight: dock.view.listSize
                    implicitWidth: dock.view.listSize * dock.aspect
                    border.width: sceneRow.live ? 2 : 0
                    border.color: Theme.live
                }
            }
            TapHandler {
                acceptedButtons: Qt.LeftButton
                onDoubleTapped: rowRename.start(sceneRow.modelData.name)
            }
            /* To the Downstream Keyer. */
            DragHandler {
                id: rowDrag
                target: null
                acceptedButtons: Qt.LeftButton
            }
            Drag.active: rowDrag.active
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction
            Drag.mimeData: ({ "application/x-flux-scene": String(sceneRow.modelData.id) })
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: dock.openMenu(sceneRow.at, () => rowRename.start(sceneRow.modelData.name))
            }
            RenameField {
                id: rowRename
                sceneIndex: sceneRow.at
                anchors.fill: parent
                anchors.leftMargin: sceneRow.thumbs ? dock.view.listSize * dock.aspect + 30 : 30
            }
        }
    }

    SceneReorder { view: list; visible: list.visible; enabled: list.visible }
    SceneReorder { view: grid; grid: true; visible: grid.visible; enabled: grid.visible }

    GridView {
        id: grid
        visible: dock.mode === "grid"
        anchors.fill: parent
        anchors.margins: 4
        readonly property int columns: Math.max(1, Math.floor(width / dock.view.gridSize))
        cellWidth: Math.floor(width / columns)
        cellHeight: Math.round((cellWidth - 8) / dock.aspect) + 30
        /* A new cell size leaves the old scroll position: keep the edited scene in view. */
        onCellHeightChanged: Qt.callLater(() => grid.positionViewAtIndex(Math.max(0, dock.shownPosition(EngineController.editIndex)), GridView.Contain))
        model: dock.shown
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: (point) => {
                if (!grid.itemAt(point.position.x + grid.contentX, point.position.y + grid.contentY))
                    emptyMenu.popup()
            }
        }
        delegate: Item {
            id: tile
            required property var modelData
            readonly property int at: modelData.at
            opacity: modelData.hidden ? 0.45 : 1
            readonly property bool selected: at === EngineController.editIndex
            readonly property bool live: at === EngineController.programIndex
            width: grid.cellWidth
            height: grid.cellHeight

            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                radius: Theme.r(5)
                color: tile.selected ? Theme.selection : tileMouse.containsMouse ? Theme.raised : "transparent"
            }
            Rectangle {
                visible: tile.modelData.color !== ""
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                anchors.bottomMargin: 2
                height: 3
                radius: Theme.r(1.5)
                color: tile.modelData.color || "transparent"
            }
            SceneThumb {
                id: tileThumb
                sceneId: tile.modelData.id
                x: 4
                y: 4
                width: tile.width - 8
                height: Math.round(width / dock.aspect)
                border.width: tile.live ? 2 : tile.selected ? 1 : 0
                border.color: tile.live ? Theme.live : Theme.accent
            }
            RowLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: tileThumb.bottom
                anchors.bottom: parent.bottom
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 6
                Rectangle { visible: tile.live; width: 6; height: 6; radius: Theme.r(3); color: Theme.live }
                Text {
                    Layout.fillWidth: true
                    text: tile.modelData.name
                    color: tile.selected ? Theme.bright : Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    elide: Text.ElideRight
                }
                Text {
                    text: tile.modelData.layerCount
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
            /* To the Downstream Keyer. */
            DragHandler {
                id: tileDrag
                target: null
                acceptedButtons: Qt.LeftButton
            }
            Drag.active: tileDrag.active
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction
            Drag.mimeData: ({ "application/x-flux-scene": String(tile.modelData.id) })
            MouseArea {
                id: tileMouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (mouse) => mouse.button === Qt.RightButton
                                      ? dock.openMenu(tile.at, () => tileRename.start(tile.modelData.name))
                                      : EngineController.activateScene(tile.at)
                onDoubleClicked: tileRename.start(tile.modelData.name)
            }
            RenameField {
                id: tileRename
                sceneIndex: tile.at
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 2
                height: 26
            }
        }
    }
}
