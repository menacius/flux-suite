import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* What the program opens with: the projects that were open last, and the ways
 * to another. It covers the docks; `app` is Main. */
Rectangle {
    id: root
    property var app
    readonly property var all: visible ? Editor.recentProjects : []
    readonly property var entries: {
        const text = search.text.trim().toLocaleLowerCase()
        if (text === "") return all
        /* Those with it in their name come before those with it in the folder. */
        const named = (e) => e.name.toLocaleLowerCase().includes(text)
        return all.filter(named).concat(all.filter(e => !named(e) && e.folder.toLocaleLowerCase().includes(text)))
    }
    readonly property bool grid: viewButton.mode === "grid"
    readonly property var list: grid ? tiles : rows

    /* Another view of them: the keys go to it. */
    onListChanged: if (visible) list.forceActiveFocus()
    signal done()
    function take(entry) { if (entry) app.leave(() => { if (Editor.openPath(entry.path)) root.done() }) }
    function show() { visible = true; search.text = ""; list.currentIndex = 0; list.forceActiveFocus(); Editor.drawRecent() }

    color: Theme.gutter
    focus: visible
    Keys.onEscapePressed: done()
    Keys.onReturnPressed: take(entries[list.currentIndex])
    Keys.onEnterPressed: take(entries[list.currentIndex])
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }

    component Side: FluxButton {
        Layout.fillWidth: true
        implicitHeight: 36
        focusPolicy: Qt.NoFocus
    }
    component Picture: Rectangle {
        property var entry
        property int iconSize: 30
        color: Theme.input
        radius: Theme.r(3)
        clip: true
        Image { anchors.fill: parent; source: parent.entry.picture; asynchronous: true; fillMode: Image.PreserveAspectFit; sourceSize.height: 360 }
        FluxIcon { visible: !parent.entry.picture; anchors.centerIn: parent; name: "playlist"; size: parent.iconSize; color: Theme.muted }
    }

    FluxMenu {
        id: menu
        property var entry: ({})
        FluxMenuItem { text: qsTr("Open"); iconName: "folder"; onTriggered: root.take(menu.entry) }
        FluxMenuItem { text: qsTr("Show in its folder"); iconName: "search"; onTriggered: Editor.revealFile(menu.entry.path) }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Remove from the list"); iconName: "remove"; onTriggered: Editor.removeRecent(menu.entry.path) }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.preferredWidth: 260
            Layout.fillHeight: true
            color: Theme.window
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 8
                RowLayout {
                    spacing: 12
                    Layout.bottomMargin: 20
                    Image { source: "qrc:/flux-vision-icon.svg"; sourceSize: Qt.size(40, 40); Layout.preferredWidth: 40; Layout.preferredHeight: 40 }
                    Text { text: "Flux Vision"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.titleFontSize + 4; font.weight: Font.Bold }
                }
                Side {
                    iconName: "add"; text: qsTr("New project")
                    tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent
                    onClicked: root.app.leave(() => { Editor.newProject(); root.done() })
                }
                Side { iconName: "folder"; text: qsTr("Open project…"); onClicked: root.app.openProject() }
                Item { Layout.fillHeight: true }
                FluxSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Show when Flux Vision opens")
                    checked: AppSettings.values.startScreen !== false
                    onToggled: (on) => AppSettings.setValue("startScreen", on)
                }
                Side { iconName: "settings"; text: qsTr("Settings"); tone: "transparent"; onClicked: root.app.openSettings("general") }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 20
            spacing: 14
            RowLayout {
                spacing: 8
                Text { text: qsTr("Recent projects"); color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.titleFontSize; font.weight: Font.Bold; Layout.fillWidth: true }
                SearchField { id: search; visible: root.all.length > 0; Layout.preferredWidth: 260; onTextChanged: root.list.currentIndex = 0 }
                ViewButton { id: viewButton; setting: "startList"; focusPolicy: Qt.NoFocus }
                IconButton { iconName: "close"; tip: qsTr("To the project"); keys: "Esc"; onClicked: root.done() }
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                VisionLabel {
                    visible: root.entries.length === 0
                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, parent.width)
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.muted
                    text: root.all.length ? qsTr("No project has this in its name or folder.") : qsTr("The projects you save or open are listed here.")
                }
                GridView {
                    id: tiles
                    anchors.fill: parent
                    visible: root.grid
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    keyNavigationEnabled: true
                    readonly property int columns: Math.max(1, Math.round((width - 8) / (viewButton.size * 1.3)))
                    cellWidth: Math.floor((width - 8) / columns)
                    cellHeight: Math.round((cellWidth - 14) * 9 / 16) + 52
                    model: root.grid ? root.entries : []
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: tile
                        required property var modelData
                        required property int index
                        width: tiles.cellWidth
                        height: tiles.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 3
                            radius: Theme.r(6)
                            color: tileHover.hovered ? Theme.hover : tiles.activeFocus && tiles.currentIndex === tile.index ? Theme.selection : "transparent"
                            Picture { id: picture; x: 4; y: 4; width: parent.width - 8; height: Math.round(width * 9 / 16); entry: tile.modelData }
                            Column {
                                anchors.top: picture.bottom
                                anchors.topMargin: 6
                                x: 6
                                width: parent.width - 12
                                spacing: 2
                                VisionLabel { width: parent.width; text: tile.modelData.name; color: Theme.bright }
                                VisionLabel { width: parent.width; text: tile.modelData.saved; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                            }
                            HoverHandler { id: tileHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: root.take(tile.modelData) }
                            TapHandler { acceptedButtons: Qt.RightButton; onTapped: { menu.entry = tile.modelData; menu.popup() } }
                            ToolTip.visible: tileHover.hovered
                            ToolTip.delay: 700
                            ToolTip.text: tile.modelData.folder
                        }
                    }
                }
                ListView {
                    id: rows
                    anchors.fill: parent
                    visible: !root.grid
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    keyNavigationEnabled: true
                    readonly property bool thumbs: viewButton.mode === "thumbs"
                    model: root.grid ? [] : root.entries
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        required property int index
                        width: rows.width - 8
                        height: rows.thumbs ? viewButton.size + 8 : 34
                        radius: Theme.r(6)
                        color: rowHover.hovered ? Theme.hover : rows.activeFocus && rows.currentIndex === index ? Theme.selection : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8; anchors.rightMargin: 10
                            spacing: 12
                            Picture { visible: rows.thumbs; Layout.preferredHeight: row.height - 8; Layout.preferredWidth: Math.round((row.height - 8) * 16 / 9); entry: row.modelData; iconSize: 18 }
                            FluxIcon { visible: !rows.thumbs; name: "playlist"; size: 16; color: Theme.muted }
                            VisionLabel { Layout.fillWidth: true; Layout.preferredWidth: 220; text: row.modelData.name; color: Theme.bright }
                            VisionLabel { Layout.fillWidth: true; Layout.preferredWidth: 380; text: row.modelData.folder; elide: Text.ElideMiddle; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                            VisionLabel { Layout.preferredWidth: 130; horizontalAlignment: Text.AlignRight; text: row.modelData.saved; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                        }
                        HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: root.take(row.modelData) }
                        TapHandler { acceptedButtons: Qt.RightButton; onTapped: { menu.entry = row.modelData; menu.popup() } }
                    }
                }
            }
        }
    }
}
