import QtQuick
import QtQuick.Controls.Basic

/* One place in a dock area: a dock, or several docks as tabs. The tabs sit
 * on any side and show text, an icon or both; right-click them to change
 * that. A tab drags along the tabs to change their order, or out like a
 * dock's title bar. DockManager creates these. */
Item {
    id: slot
    property var manager // DockManager (var: the types refer to each other)
    property string area
    property int groupIndex
    property int headIndex: groupIndex // the first group of its stack
    property var group: ({ docks: [] })
    property bool fill
    property real size: -1
    /* In a DockStack: laid out across the area. */
    property bool inStack: false

    /* Along its split: the area's direction, or across it in a stack. */
    readonly property bool horizontal: (manager ? manager.isRow(area) : area === "bottom") !== inStack
    SplitView.fillWidth: horizontal && fill
    SplitView.fillHeight: !horizontal && fill
    SplitView.preferredWidth: horizontal ? (size > 0 ? size : 300) : -1
    SplitView.preferredHeight: !horizontal ? (size > 0 ? size : 240) : -1
    SplitView.minimumWidth: horizontal ? (inStack ? 120 : 180) : 0
    SplitView.minimumHeight: horizontal ? 0 : 110

    readonly property var shown: (group.docks || []).filter(id => !manager.isHidden(id))
    property string current: shown.indexOf(group.current) >= 0 ? group.current : (shown[0] || "")
    readonly property bool tabbed: shown.length > 1
    readonly property string tabPosition: group.tabPosition || "top"
    readonly property string tabStyle: group.tabs || "both"
    readonly property bool sideTabs: tabPosition === "left" || tabPosition === "right"
    readonly property int stripSize: sideTabs ? (tabStyle === "icon" ? 36 : 124) : 30

    /* Where a drop on the tabs puts the dock: before which tab. */
    function tabDropAt(p) {
        if (!tabbed) return null
        const s = manager.rectOf(strip)
        if (!manager.inside(s, p)) return null
        let before = "", edge = 0
        for (let i = 0; i < tabRepeater.count; ++i) {
            const tab = tabRepeater.itemAt(i)
            const r = manager.rectOf(tab)
            if (sideTabs ? p.y < r.y + r.height / 2 : p.x < r.x + r.width / 2) {
                before = tab.modelData
                edge = sideTabs ? r.y - 2 : r.x - 2
                break
            }
            edge = sideTabs ? r.y + r.height : r.x + r.width
        }
        const line = sideTabs ? Qt.rect(s.x + 2, edge, s.width - 4, 3) : Qt.rect(edge, s.y + 2, 3, s.height - 4)
        return { strip: group.docks.find(d => d !== manager.dragging), before: before, line: line, area: area }
    }
    function select(id) {
        current = id
        manager.setCurrent(area, groupIndex, id)
    }
    /* The current dock in the content, the others back in the holder. */
    function place() {
        for (const id of (group.docks || [])) {
            const dock = manager.docks[id]
            if (!dock) continue
            if (id === current) {
                dock.parent = content
                dock.anchors.fill = content
            } else if (dock.parent === content) {
                manager.releaseDock(id)
            }
        }
    }
    onCurrentChanged: place()
    Component.onCompleted: place()
    Component.onDestruction: {
        for (const id of (group.docks || []))
            if (manager.docks[id] && manager.docks[id].parent === content)
                manager.releaseDock(id)
    }

    Rectangle {
        id: strip
        visible: slot.tabbed
        color: Theme.gutter
        radius: Theme.radius
        x: slot.tabPosition === "right" ? slot.width - width : 0
        y: slot.tabPosition === "bottom" ? slot.height - height : 0
        width: slot.sideTabs ? slot.stripSize : slot.width
        height: slot.sideTabs ? slot.height : slot.stripSize

        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: (point) => tabMenu.openAt(strip, point.position)
        }

        Flickable {
            anchors.fill: parent
            anchors.margins: 2
            contentWidth: tabs.width
            contentHeight: tabs.height
            clip: true
            /* Only when they do not fit, so that a drag moves the tab. */
            interactive: contentWidth > width || contentHeight > height
            flickableDirection: slot.sideTabs ? Flickable.VerticalFlick : Flickable.HorizontalFlick
            Grid {
                id: tabs
                rows: slot.sideTabs ? -1 : 1
                columns: slot.sideTabs ? 1 : -1
                spacing: 2
                Repeater {
                    id: tabRepeater
                    model: slot.shown
                    delegate: Rectangle {
                        id: tab
                        required property string modelData
                        readonly property bool active: modelData === slot.current
                        readonly property string name: slot.manager.dockNames[modelData] || modelData
                        readonly property var badge: slot.manager.dockBadges[modelData] || null
                        readonly property bool badged: badge !== null && (Themes.badgeMode === "always" || !active)
                        width: slot.sideTabs ? strip.width - 4 : tabRow.implicitWidth + 20
                        height: 26
                        radius: Theme.r(4)
                        color: active ? Theme.window : tabHover.hovered ? Theme.hover : "transparent"
                        Relief { visible: Theme.relief > 0 && tab.active }
                        /* The active tab's mark, on the side facing the dock. */
                        Rectangle {
                            visible: tab.active
                            color: Theme.accent
                            radius: Theme.r(1)
                            width: slot.sideTabs ? 2 : parent.width - 8
                            height: slot.sideTabs ? parent.height - 8 : 2
                            x: slot.tabPosition === "left" ? parent.width - 2
                             : slot.tabPosition === "right" ? 0 : 4
                            y: slot.tabPosition === "top" ? parent.height - 2
                             : slot.tabPosition === "bottom" ? 0 : 4
                        }
                        Row {
                            id: tabRow
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.horizontalCenter: slot.sideTabs && slot.tabStyle !== "icon" ? undefined : parent.horizontalCenter
                            x: 8
                            spacing: 6
                            FluxIcon {
                                id: tabIcon
                                visible: slot.tabStyle !== "text"
                                name: slot.manager.dockIcons[tab.modelData] || "layout"
                                size: 15
                                color: tab.active ? Theme.accentBright : Theme.muted
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                visible: slot.tabStyle !== "icon"
                                text: tab.name
                                width: slot.sideTabs ? Math.min(implicitWidth, strip.width - 40) : implicitWidth
                                elide: Text.ElideRight
                                color: tab.active ? Theme.bright : Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.smallFontSize
                                font.weight: tab.active ? Font.DemiBold : Font.Normal
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        /* A dot in a corner of the icon; of the tab, when it
                         * shows only its name. */
                        DockBadge {
                            id: dot
                            visible: tab.badged
                            badge: tab.badged ? tab.badge[0] : 0
                            alternate: tab.badged ? tab.badge[1] : 0
                            readonly property bool onIcon: slot.tabStyle !== "text"
                            readonly property real boxX: onIcon ? tabRow.x + tabIcon.x : width / 2 + 1
                            readonly property real boxY: onIcon ? tabRow.y + tabIcon.y : height / 2 + 1
                            readonly property real boxWidth: onIcon ? tabIcon.width : tab.width - width - 2
                            readonly property real boxHeight: onIcon ? tabIcon.height : tab.height - height - 2
                            x: boxX + (Themes.badgeCorner.endsWith("Right") ? boxWidth : 0) - width / 2
                            y: boxY + (Themes.badgeCorner.startsWith("bottom") ? boxHeight : 0) - height / 2
                            ring: tab.active ? Theme.window : Theme.gutter
                        }
                        HoverHandler { id: tabHover }
                        ToolTip.visible: tabHover.hovered && slot.tabStyle === "icon"
                        ToolTip.text: tab.name
                        ToolTip.delay: 400
                        TapHandler { onTapped: slot.select(tab.modelData) }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: (point) => tabMenu.openAt(tab, point.position)
                        }
                        DragHandler {
                            enabled: !slot.manager.locked
                            target: null
                            onCentroidChanged: if (active) slot.manager.dragMoved(tab.modelData, centroid.scenePosition, slot.Window.window)
                            onActiveChanged: if (!active) slot.manager.dragFinished(tab.modelData, centroid.scenePosition, slot.Window.window)
                        }
                    }
                }
            }
        }
    }

    Item {
        id: content
        anchors.fill: parent
        anchors.topMargin: slot.tabbed && slot.tabPosition === "top" ? slot.stripSize + 3 : 0
        anchors.bottomMargin: slot.tabbed && slot.tabPosition === "bottom" ? slot.stripSize + 3 : 0
        anchors.leftMargin: slot.tabbed && slot.tabPosition === "left" ? slot.stripSize + 3 : 0
        anchors.rightMargin: slot.tabbed && slot.tabPosition === "right" ? slot.stripSize + 3 : 0
    }

    /* Right-click on the tabs. */
    Popup {
        id: tabMenu
        function openAt(item, position) {
            const p = item.mapToItem(slot, position.x, position.y)
            x = Math.max(0, Math.min(p.x, slot.width - width))
            y = p.y + 4
            open()
        }
        padding: 4
        /* Stays inside the window: a tab strip can sit at its bottom edge. */
        margins: 4
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        component Heading: Text {
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.Bold
            font.capitalization: Font.AllUppercase
            leftPadding: 8
            topPadding: 6
            bottomPadding: 4
        }
        contentItem: Column {
            width: 210
            Heading { text: Theme.capitals(qsTr("Tab position")) }
            Repeater {
                model: [["top", qsTr("Top"), "arrow-up"], ["bottom", qsTr("Bottom"), "arrow-down"],
                        ["left", qsTr("Left"), "arrow-left"], ["right", qsTr("Right"), "arrow-right"]]
                delegate: SelectableRow {
                    required property var modelData
                    width: 210
                    iconName: modelData[2]
                    selected: slot.tabPosition === modelData[0]
                    label: modelData[1]
                    onClicked: { tabMenu.close(); slot.manager.setGroupOption(slot.area, slot.groupIndex, "tabPosition", modelData[0]) }
                }
            }
            Heading { text: Theme.capitals(qsTr("Tabs show")) }
            Repeater {
                model: [["text", qsTr("Text"), "text"], ["icon", qsTr("Icon"), "photo"], ["both", qsTr("Text and icon"), "view-thumbs"]]
                delegate: SelectableRow {
                    required property var modelData
                    width: 210
                    iconName: modelData[2]
                    selected: slot.tabStyle === modelData[0]
                    label: modelData[1]
                    onClicked: { tabMenu.close(); slot.manager.setGroupOption(slot.area, slot.groupIndex, "tabs", modelData[0]) }
                }
            }
            Rectangle { width: 210; height: 1; color: Theme.border; visible: !slot.manager.locked }
            SelectableRow {
                width: 210
                visible: !slot.manager.locked
                iconName: "layout"
                label: qsTr("Detach %1").arg(slot.manager.dockNames[slot.current] || "")
                onClicked: { tabMenu.close(); slot.manager.detach(slot.current) }
            }
            SelectableRow {
                width: 210
                visible: !slot.manager.locked
                iconName: "app-window"
                readonly property bool away: (slot.manager.revision, slot.manager.inWindow(slot.current))
                label: away ? qsTr("Back to the main window") : qsTr("Move to a new window")
                onClicked: {
                    tabMenu.close()
                    if (away) slot.manager.dockBack(slot.current)
                    else slot.manager.popOut(slot.current)
                }
            }
            SelectableRow {
                width: 210
                visible: slot.inStack && !slot.manager.locked
                iconName: "layout"
                label: qsTr("Out of the stack")
                onClicked: { tabMenu.close(); slot.manager.unstack(slot.current) }
            }
        }
    }
}
