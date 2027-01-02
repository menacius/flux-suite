import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The effects and transitions there are; dragged onto clips and cuts, or
 * double-clicked for the chosen clips. */
Item {
    id: root
    property var opened: ({})
    readonly property var kinds: [
        { what: "video effect", title: qsTr("Video effects"), icon: "filter", list: Editor.videoEffects },
        { what: "video transition", title: qsTr("Video transitions"), icon: "transition", list: Editor.transitions.filter(t => !t.audio) },
        { what: "audio effect", title: qsTr("Audio effects"), icon: "volume", list: Editor.audioEffects },
        { what: "audio transition", title: qsTr("Audio transitions"), icon: "transition", list: Editor.transitions.filter(t => t.audio) }
    ]
    readonly property var rows: {
        const search = searchField.text.trim().toLowerCase()
        const out = []
        for (const kind of kinds) {
            const list = kind.list.filter(e => search === "" || (e.label + " " + e.group).toLowerCase().includes(search))
            if (search !== "" && list.length === 0) continue
            const open = search !== "" || !!opened[kind.what]
            out.push({ depth: 0, title: kind.title, icon: kind.icon, key: kind.what, open: open, folder: true, count: list.length })
            if (!open) continue
            const groups = []
            for (const e of list)
                if (!groups.includes(e.group)) groups.push(e.group)
            for (const g of groups) {
                const key = kind.what + "/" + g
                const inner = search !== "" || groups.length === 1 || !!opened[key]
                if (groups.length > 1)
                    out.push({ depth: 1, title: g, icon: "folder", key: key, open: inner, folder: true, count: list.filter(e => e.group === g).length })
                if (inner)
                    for (const e of list.filter(e => e.group === g))
                        out.push({ depth: 2, title: e.label, icon: e.plugin ? "plugin" : kind.icon, key: kind.what + " " + e.id, folder: false, what: kind.what, id: e.id })
            }
        }
        return out
    }
    function apply(row) {
        if (row.what.endsWith("transition"))
            Editor.addTransition(row.id, row.what.startsWith("audio"))
        else
            Editor.addEffect(row.id, row.what.startsWith("audio"))
    }
    function toggle(key) { const next = Object.assign({}, opened); next[key] = !next[key]; opened = next }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        SearchField { id: searchField; Layout.fillWidth: true; placeholderText: qsTr("Search effects and transitions") }
        ListView {
            id: view
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            interactive: false
            model: root.rows
            property real kept: 0
            onContentYChanged: if (count > 0) kept = contentY
            onModelChanged: Qt.callLater(() => contentY = Math.min(kept, Math.max(0, contentHeight - height)))
            ScrollBar.vertical: ScrollBar {}
            WheelHandler { onWheel: (event) => view.contentY = Math.max(0, Math.min(Math.max(0, view.contentHeight - view.height), view.contentY - event.angleDelta.y / 2)) }
            delegate: Rectangle {
                id: row
                required property var modelData
                width: view.width - 8
                height: 26
                radius: Theme.r(4)
                color: mouse.containsMouse ? Theme.hover : "transparent"
                Row {
                    x: 6 + row.modelData.depth * 14
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6
                    Text { visible: row.modelData.folder; width: 10; text: row.modelData.open ? "▾" : "▸"; color: Theme.muted; font.pixelSize: Theme.fontSize }
                    FluxIcon { name: row.modelData.icon; size: 15; color: Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                    VisionLabel { text: row.modelData.title; font.weight: row.modelData.depth === 0 ? Font.DemiBold : Font.Normal }
                    VisionLabel { visible: row.modelData.folder; text: row.modelData.count || ""; color: Theme.disabled }
                }
                Item { id: ghost }
                Drag.active: mouse.drag.active
                Drag.dragType: Drag.Automatic
                Drag.supportedActions: Qt.CopyAction
                Drag.mimeData: ({ "application/x-flux-effect": row.modelData.what + " " + row.modelData.id })
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    drag.target: row.modelData.folder ? null : ghost
                    onClicked: if (row.modelData.folder) root.toggle(row.modelData.key)
                    onDoubleClicked: if (!row.modelData.folder) root.apply(row.modelData)
                }
            }
        }
    }
}
