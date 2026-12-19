import QtQuick
import QtQuick.Controls.Basic

/* A dock's menu (its ⋮ button): move it to another area or along its own,
 * join another's tabs, stack it with another (under it in the bottom area,
 * beside it in the others), or hide it. */
Popup {
    id: menu
    property DockManager manager
    property string dockId
    readonly property string area: manager && dockId ? (manager.revision, manager.areaOf(dockId)) : ""
    readonly property var place: manager && dockId ? (manager.revision, manager.find(dockId)) : null
    /* Its stack's place along the area, and how many there are. */
    readonly property int position: manager && dockId ? (manager.revision, manager.stackIndexOf(dockId)) : -1
    readonly property int groupSize: place ? manager.layout.areas[place.area][place.group].docks.length : 0
    /* Docks this one can join as a tab: shown, not already with it. */
    readonly property var tabTargets: {
        if (!manager || !dockId) return []
        manager.revision
        const result = []
        for (const id of Object.keys(manager.dockNames)) {
            if (id === dockId || manager.isHidden(id)) continue
            const f = manager.find(id)
            if (place && f && f.area === place.area && f.group === place.group) continue
            result.push(id)
        }
        return result
    }
    readonly property int areaCount: manager && area ? (manager.revision, manager.stackCount(area)) : 0
    readonly property bool stacked: manager && dockId ? (manager.revision, manager.inStack(dockId)) : false
    /* Docks of the same area, in other groups: this one can stack with them. */
    readonly property var stackTargets: {
        if (!manager || !dockId || !place) return []
        manager.revision
        const result = []
        manager.layout.areas[place.area].forEach((g, index) => {
            if (index === place.group) return
            const shown = manager.groupShown(g)
            if (shown.length > 0) result.push(g.current && shown.indexOf(g.current) >= 0 ? g.current : shown[0])
        })
        return result
    }

    property Item anchorItem
    function openFor(id, anchor) {
        dockId = id
        anchorItem = anchor
        open()
        placeMenu()
    }
    /* Under the button, or above it when it does not fit; never past the
     * window (it scrolls when taller). */
    function placeMenu() {
        if (!anchorItem || !parent) return
        const below = anchorItem.mapToItem(parent, 0, anchorItem.height + 2)
        const top = anchorItem.mapToItem(parent, 0, 0)
        x = Math.min(below.x, parent.width - width - 8)
        if (below.y + height <= parent.height - 8) y = below.y
        else y = Math.max(8, Math.min(top.y - 2 - height, parent.height - 8 - height))
    }
    onHeightChanged: if (visible) placeMenu()
    height: Math.min(implicitHeight, parent ? parent.height - 16 : implicitHeight)

    padding: 4
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
    contentItem: Flickable {
        implicitWidth: 230
        implicitHeight: menuColumn.implicitHeight
        contentHeight: menuColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: menuColumn
            width: 230
            Repeater {
                model: [
                    { id: "left", icon: "move-up", label: qsTr("Move to the left") },
                    { id: "right", icon: "move-up", label: qsTr("Move to the right") },
                    { id: "bottom", icon: "move-down", label: qsTr("Move to the bottom") }
                ].filter(m => m.id !== menu.area)
                delegate: SelectableRow {
                    required property var modelData
                    width: 230
                    iconName: "layout"
                    label: modelData.label
                    onClicked: { menu.close(); menu.manager.moveDock(menu.dockId, modelData.id, 9999) }
                }
            }
            SelectableRow {
                width: 230
                visible: menu.position > 0
                iconName: menu.area === "bottom" ? "move-up" : "move-up"
                label: menu.area === "bottom" ? qsTr("Move left") : qsTr("Move up")
                onClicked: { menu.close(); menu.manager.shift(menu.dockId, -1) }
            }
            SelectableRow {
                width: 230
                visible: menu.position >= 0 && menu.position < menu.areaCount - 1
                iconName: "move-down"
                label: menu.area === "bottom" ? qsTr("Move right") : qsTr("Move down")
                onClicked: { menu.close(); menu.manager.shift(menu.dockId, 1) }
            }
            Rectangle { width: 230; height: 1; color: Theme.border }
            Repeater {
                model: menu.tabTargets
                delegate: SelectableRow {
                    required property string modelData
                    width: 230
                    iconName: menu.manager.dockIcons[modelData] || "layout"
                    label: qsTr("Tab with %1").arg(menu.manager.dockNames[modelData])
                    onClicked: { menu.close(); menu.manager.tabWith(menu.dockId, modelData) }
                }
            }
            SelectableRow {
                width: 230
                visible: menu.groupSize > 1
                iconName: "layout"
                label: qsTr("Detach from the tabs")
                onClicked: { menu.close(); menu.manager.detach(menu.dockId) }
            }
            Rectangle { width: 230; height: 1; color: Theme.border; visible: menu.stackTargets.length > 0 || menu.stacked }
            Repeater {
                model: menu.stackTargets
                delegate: SelectableRow {
                    required property string modelData
                    width: 230
                    iconName: menu.area === "bottom" ? "move-down" : "layout"
                    label: (menu.area === "bottom" ? qsTr("Under %1") : qsTr("Beside %1")).arg(menu.manager.dockNames[modelData])
                    onClicked: { menu.close(); menu.manager.stackWith(menu.dockId, modelData, true) }
                }
            }
            SelectableRow {
                width: 230
                visible: menu.stacked
                iconName: "layout"
                label: qsTr("Out of the stack")
                onClicked: { menu.close(); menu.manager.unstack(menu.dockId) }
            }
            Rectangle { width: 230; height: 1; color: Theme.border }
            SelectableRow {
                width: 230
                iconName: "visible"
                label: qsTr("Hide")
                onClicked: { menu.close(); menu.manager.setHidden(menu.dockId, true) }
            }
        }
    }
}
