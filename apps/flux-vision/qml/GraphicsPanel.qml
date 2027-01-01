import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Flux Motion inside the editor: its templates, the graphics made in it, and
 * the virtual sets. */
Item {
    id: root
    property int page: 0
    property string viewMode: "grid"
    property int viewSize: 200
    property bool asked: false
    onVisibleChanged: if (visible && !asked) { asked = true; Editor.loadTemplates() }

    readonly property var series: {
        const seen = []
        for (const t of Editor.templates)
            if (t.series && !seen.includes(t.series)) seen.push(t.series)
        return seen.sort()
    }
    readonly property var entries: {
        const search = searchField.text.trim().toLowerCase()
        const has = t => search === "" || (t.name + " " + (t.series || "")).toLowerCase().includes(search)
        if (page === 1)
            return Editor.motionTitles.filter(has).map(t => ({ what: "title", id: t.id, name: t.name, detail: t.cameras > 0 ? qsTr("Virtual set") : qsTr("Graphic"), picture: "" }))
        if (page === 2)
            return Editor.sets.filter(has).map(t => ({ what: "set", id: t.id, name: t.name, detail: qsTr("%n camera(s)", "", t.cameras), picture: t.picture }))
        const chosen = seriesBox.currentIndex > 0 ? root.series[seriesBox.currentIndex - 1] : ""
        return Editor.templates.filter(t => has(t) && (chosen === "" || t.series === chosen))
            .map(t => ({ what: "template", id: t.path, name: t.name, detail: t.series, picture: t.picture, tip: t.description }))
    }
    function use(entry, then) {
        if (entry.what === "template") Editor.addTemplate(entry.id, entry.name, then)
        else if (entry.what === "title") Editor.addMotionTitle(entry.id, entry.name, then)
        else {
            const media = Editor.addSet(entry.id)
            if (then === "timeline") Editor.putMedia([media], 0, Editor.position, false)
            else if (then === "source") Editor.openSource(media)
        }
    }
    FluxMenu {
        id: menu
        property var entry: ({})
        FluxMenuItem { text: qsTr("Put at the playhead"); iconName: "add"; onTriggered: root.use(menu.entry, "timeline") }
        FluxMenuItem { text: qsTr("Open in the source monitor"); iconName: "visible"; onTriggered: root.use(menu.entry, "source") }
        FluxMenuItem { text: qsTr("Add to the project"); iconName: "folder"; onTriggered: root.use(menu.entry, "") }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            FormTabs { labels: [qsTr("Templates"), qsTr("My graphics"), qsTr("Virtual sets")]; current: root.page; onPicked: (i) => root.page = i }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            Layout.fillWidth: true
            SearchField { id: searchField; Layout.fillWidth: true }
            FormChoice { id: seriesBox; visible: root.page === 0; Layout.preferredWidth: 160; iconName: "palette"; model: [qsTr("All collections")].concat(root.series) }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            GridView {
                id: view
                anchors.fill: parent
                visible: root.viewMode === "grid"
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                readonly property int columns: Math.max(1, Math.round((width - 8) / root.viewSize))
                cellWidth: Math.floor((width - 8) / columns)
                cellHeight: Math.round((cellWidth - 8) * 9 / 16) + 48
                model: root.viewMode === "grid" ? root.entries : []
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    id: cell
                    required property var modelData
                    width: view.cellWidth
                    height: view.cellHeight
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 3
                        radius: Theme.r(6)
                        color: hover.hovered ? Theme.hover : "transparent"
                        Rectangle {
                            id: picture
                            x: 4; y: 4
                            width: parent.width - 8
                            height: Math.round(width * 9 / 16)
                            color: Theme.gutter
                            radius: Theme.r(3)
                            clip: true
                            Image { anchors.fill: parent; source: cell.modelData.picture; asynchronous: true; fillMode: Image.PreserveAspectFit; sourceSize.width: 320 }
                            FluxIcon { visible: !cell.modelData.picture; anchors.centerIn: parent; name: "source-title"; size: 28; color: Theme.muted }
                            FluxButton {
                                visible: hover.hovered
                                anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 4
                                iconName: "add"; compact: true
                                tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Put at the playhead")
                                onClicked: root.use(cell.modelData, "timeline")
                            }
                        }
                        Column {
                            anchors.top: picture.bottom
                            anchors.topMargin: 4
                            x: 5
                            width: parent.width - 10
                            VisionLabel { width: parent.width; text: cell.modelData.name }
                            VisionLabel { width: parent.width; text: cell.modelData.detail || ""; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                        }
                        HoverHandler { id: hover }
                        TapHandler { onDoubleTapped: root.use(cell.modelData, "timeline") }
                        TapHandler { acceptedButtons: Qt.RightButton; onTapped: { menu.entry = cell.modelData; menu.popup() } }
                        ToolTip.visible: hover.hovered && !!cell.modelData.tip
                        ToolTip.delay: 900
                        ToolTip.text: cell.modelData.tip || ""
                    }
                }
            }
            ListView {
                id: rows
                anchors.fill: parent
                visible: root.viewMode !== "grid"
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: visible ? root.entries : []
                ScrollBar.vertical: ScrollBar {}
                readonly property bool thumbs: root.viewMode === "thumbs"
                delegate: Rectangle {
                    id: row
                    required property var modelData
                    width: rows.width - 8
                    height: rows.thumbs ? root.viewSize + 8 : 34
                    radius: Theme.r(6)
                    color: rowHover.hovered ? Theme.hover : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6; anchors.rightMargin: 4
                        spacing: 8
                        Rectangle {
                            visible: rows.thumbs
                            Layout.preferredHeight: row.height - 8
                            Layout.preferredWidth: Math.round((row.height - 8) * 16 / 9)
                            color: Theme.gutter
                            radius: Theme.r(3)
                            clip: true
                            Image { anchors.fill: parent; source: rows.thumbs ? row.modelData.picture : ""; asynchronous: true; fillMode: Image.PreserveAspectFit; sourceSize.width: 320 }
                            FluxIcon { visible: !row.modelData.picture; anchors.centerIn: parent; name: "source-title"; size: 18; color: Theme.muted }
                        }
                        FluxIcon { visible: !rows.thumbs; name: row.modelData.what === "set" ? "source-virtual-set" : "source-title"; size: 16; color: Theme.muted }
                        VisionLabel { Layout.fillWidth: true; Layout.preferredWidth: 200; text: row.modelData.name }
                        VisionLabel { Layout.fillWidth: true; Layout.preferredWidth: 120; text: row.modelData.detail || ""; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                        IconButton { opacity: rowHover.hovered ? 1 : 0; iconName: "add"; tip: qsTr("Put at the playhead"); onClicked: root.use(row.modelData, "timeline") }
                    }
                    HoverHandler { id: rowHover }
                    TapHandler { onDoubleTapped: root.use(row.modelData, "timeline") }
                    TapHandler { acceptedButtons: Qt.RightButton; onTapped: { menu.entry = row.modelData; menu.popup() } }
                }
            }
            VisionLabel {
                visible: root.entries.length === 0
                anchors.centerIn: parent
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.muted
                text: root.page === 2 ? qsTr("Nothing with that name.")
                    : Editor.templatesLoading ? qsTr("Reading Flux Motion's library…")
                    : Editor.motionProblem !== "" ? Editor.motionProblem
                    : root.page === 1 && Editor.motionTitles.length === 0 ? qsTr("Graphics made in Flux Motion appear here.") : qsTr("Nothing with that name.")
            }
        }
    }
}
