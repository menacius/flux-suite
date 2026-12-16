import QtQuick
import QtQuick.Controls.Basic

/* A dock's menu (its ⋮ button): move it to another area or along its own,
 * or hide it. */
Popup {
    id: menu
    property DockManager manager
    property string dockId
    readonly property string area: manager && dockId ? (manager.revision, manager.areaOf(dockId)) : ""
    readonly property var place: manager && dockId ? (manager.revision, manager.find(dockId)) : null
    readonly property int position: place ? place.group : -1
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
    readonly property int areaCount: manager && area ? (manager.revision, manager.layout.areas[area].length) : 0

    function openFor(id, anchor) {
        dockId = id
        const p = anchor.mapToItem(parent, 0, anchor.height + 2)
        x = Math.min(p.x, parent.width - width - 8)
        y = p.y
        open()
    }

    padding: 4
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
    contentItem: Column {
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
        Rectangle { width: 230; height: 1; color: Theme.border }
        SelectableRow {
            width: 230
            iconName: "visible"
            label: qsTr("Hide")
            onClicked: { menu.close(); menu.manager.setHidden(menu.dockId, true) }
        }
    }
}
