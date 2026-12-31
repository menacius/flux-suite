import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* The files a media source plays in turn, one or more, each whole or a
 * section of it: drag to put them in order, drop files from Explorer among
 * them, double-click to play one now. Every change is made while it plays:
 * what is on air goes on. In the source's settings, and (narrow) in a card
 * of Media Controls. */
ColumnLayout {
    id: root
    property int sourceId: 0
    /* The source's settings and mediaState(). */
    property var settings: ({})
    property var media: ({})
    property bool narrow: false
    property int shownRows: 8
    /* The settings were changed here. */
    signal changed()

    /* The settings are read again often: only another list is another list. */
    readonly property string listText: settings.playlist || ""
    readonly property string onePath: settings.path || ""
    readonly property string oneFrom: settings.in || "0"
    readonly property string oneTo: settings.out || "0"
    /* {path, from, to}: seconds; to 0: to the end of the file. */
    readonly property var items: {
        const list = listText.split("\n").filter(x => x.trim() !== "").map(line => {
            const part = line.replace(/\r$/, "").split("\t")
            return { path: part[0], from: Number(part[1] || 0), to: Number(part[2] || 0) }
        })
        if (list.length > 1)
            return list
        return onePath !== "" ? [{ path: onePath, from: Number(oneFrom), to: Number(oneTo) }] : []
    }
    onItemsChanged: { selected = Math.min(selected, items.length - 1); readFiles(false) }
    property int selected: -1
    readonly property int playingItem: items.length > 1 ? (media.index === undefined ? -1 : media.index) : 0

    function setItems(list) {
        if (list.length === 0)
            return
        const line = (item) => item.from > 0 || item.to > 0 ? item.path + "\t" + item.from + "\t" + item.to : item.path
        EngineController.setSourceSettings(sourceId, {
            playlist: list.length > 1 ? list.map(line).join("\n") : "",
            path: list[0].path, "in": String(list[0].from), out: String(list[0].to) })
        changed()
    }
    readonly property var playable: /\.(mp4|m4v|mkv|mov|webm|avi|ts|m2ts|mts|mxf|flv|wmv|mpe?g|ogv|3gp|gif|webp|mp3|wav|flac|ogg|opus|m4a|aac|wma|aiff?|ac3)$/i
    function pathOf(url) { return decodeURIComponent(url.toString().replace(/^file:\/{3}/, "").replace(/^file:/, "")) }
    function add(urls, at) {
        const files = urls.map(pathOf).filter(path => playable.test(path)).map(path => ({ path: path, from: 0, to: 0 }))
        if (files.length === 0)
            return
        const list = items.slice()
        list.splice(at, 0, ...files)
        setItems(list)
        selected = at
    }
    function move(from, to) { /* to: the gap it goes into, 0 .. count */
        const target = to > from ? to - 1 : to
        if (target === from || target < 0 || target >= items.length)
            return
        const list = items.slice()
        list.splice(target, 0, list.splice(from, 1)[0])
        setItems(list)
        selected = target
    }
    function removeAt(index) {
        if (items.length < 2 || index < 0)
            return
        const list = items.slice()
        list.splice(index, 1)
        setItems(list)
    }
    function duplicate(index) {
        const list = items.slice()
        list.splice(index + 1, 0, Object.assign({}, list[index]))
        setItems(list)
        selected = index + 1
    }
    function setSection(index, from, to) {
        const list = items.slice()
        list[index] = { path: list[index].path, from: from, to: to }
        setItems(list)
    }
    function playNow(index) { EngineController.mediaControl(sourceId, items.length > 1 ? "item" : "restart", index) }
    function fileName(path) { return String(path).replace(/\\/g, "/").split("/").pop() }

    /* Choosing a section: of the item it was opened for, wherever it is in
     * the list when it is saved. */
    property var edited: null
    function editSection(index) {
        const item = items[index]
        edited = { index: index, path: item.path, from: item.from, to: item.to }
        const air = EngineController.sourceOnAir(sourceId)
        if (!sectionWindow)
            sectionWindow = sectionComponent.createObject(root)
        sectionWindow.hardware = (settings.hardware || "1") === "1"
        sectionWindow.note = air && index === playingItem
            ? qsTr("On air now: a section with the place playing in it applies at once, any other from its next pass.")
            : qsTr("Saving does not interrupt what plays.")
        sectionWindow.edit(item.path, item.from, item.to)
    }
    property var sectionWindow: null
    Component {
        id: sectionComponent
        MediaSectionWindow {
            transientParent: root.Window.window
            onSaved: (from, to) => {
                const same = (item) => item && item.path === root.edited.path && item.from === root.edited.from && item.to === root.edited.to
                const at = same(root.items[root.edited.index]) ? root.edited.index : root.items.findIndex(same)
                if (at >= 0)
                    root.setSection(at, from, to)
            }
        }
    }

    /* How long the files are, read in the background. */
    property var files: ({})
    function readFiles(again) {
        const read = {}
        items.forEach(item => { if (!read[item.path]) read[item.path] = EngineController.mediaFile(item.path, again) })
        files = read
    }
    Component.onCompleted: readFiles(true)
    Connections {
        target: EngineController
        function onMediaFileRead(path) { if (root.files[path]) root.readFiles(false) }
    }
    function lengthOf(item) {
        const file = files[item.path] || {}
        const end = item.to > 0 ? (file.duration > 0 ? Math.min(item.to, file.duration) : item.to) : (file.duration || 0)
        return Math.max(0, end - item.from)
    }
    readonly property real total: items.reduce((sum, item) => sum + lengthOf(item), 0)

    spacing: 4

    FileDialog {
        id: filesDialog
        title: qsTr("Add files to the playlist")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Media (*.mp4 *.m4v *.mkv *.mov *.webm *.avi *.ts *.m2ts *.mts *.mxf *.flv *.wmv *.mpg *.mpeg *.ogv *.3gp *.gif *.webp *.mp3 *.wav *.flac *.ogg *.opus *.m4a *.aac *.wma *.aiff *.ac3)")]
        onAccepted: root.add(selectedFiles, root.items.length)
    }

    RowLayout {
        visible: !root.narrow
        Layout.fillWidth: true
        spacing: 8
        FluxButton { iconName: "add"; text: qsTr("Add files…"); compact: true; onClicked: filesDialog.open() }
        SettingChoice {
            visible: root.items.length > 1
            Layout.preferredWidth: 270
            icons: ["repeat", "next", "arrows-shuffle", "replay", "keyboard"]
            options: [{id: "loop", label: qsTr("Play on, and start again after the last")},
                      {id: "once", label: qsTr("Play on, stop after the last")},
                      {id: "shuffle", label: qsTr("Shuffle")},
                      {id: "repeat", label: qsTr("Repeat the item")},
                      {id: "manual", label: qsTr("Change by hand (hotkeys)")}]
            value: root.settings.playlistMode || "loop"
            onChosen: (id) => { EngineController.setSourceSettings(root.sourceId, { playlistMode: id }); root.changed() }
        }
        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            text: root.items.length > 1 ? qsTr("%1 items · %2").arg(root.items.length).arg(MediaTime.clock(root.total))
                                        : qsTr("Drop more files here for a playlist")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
        }
    }

    Rectangle {
        visible: root.items.length > 0
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(1, Math.min(root.items.length, root.shownRows)) * list.rowHeight + 2
        color: Theme.input
        radius: Theme.r(4)
        border.color: drop.containsDrag || list.activeFocus ? Theme.accent : Theme.border
        clip: true

        ListView {
            id: list
            /* Without the room beside it, a section goes under its file's name. */
            readonly property bool sectionBelow: width < 330
            readonly property int rowHeight: !root.narrow ? 34 : sectionBelow && root.items.some(i => i.from > 0 || i.to > 0) ? 42 : 28
            /* The row being dragged, and the gap it would go into. */
            property int dragged: -1
            property int gap: -1
            function gapAt(y) { return Math.max(0, Math.min(root.items.length, Math.round((y + contentY) / rowHeight))) }
            anchors.fill: parent
            anchors.margins: 1
            model: root.items
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            activeFocusOnTab: true
            currentIndex: -1
            /* A change of the list keeps the place it is scrolled to. */
            property real keptY: 0
            onContentYChanged: if (!restoring) keptY = contentY
            property bool restoring: false
            onModelChanged: {
                restoring = true
                Qt.callLater(() => {
                    contentY = Math.max(0, Math.min(keptY, contentHeight - height))
                    restoring = false
                })
            }
            Keys.onPressed: (event) => {
                const at = root.selected
                event.accepted = true
                if (event.key === Qt.Key_Up && event.modifiers & Qt.AltModifier) { if (at > 0) root.move(at, at - 1) }
                else if (event.key === Qt.Key_Down && event.modifiers & Qt.AltModifier) { if (at >= 0 && at < root.items.length - 1) root.move(at, at + 2) }
                else if (event.key === Qt.Key_Up) { root.selected = Math.max(0, at - 1); positionViewAtIndex(root.selected, ListView.Contain) }
                else if (event.key === Qt.Key_Down) { root.selected = Math.min(root.items.length - 1, at + 1); positionViewAtIndex(root.selected, ListView.Contain) }
                else if (event.key === Qt.Key_Delete) root.removeAt(at)
                else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && at >= 0) root.playNow(at)
                else if (event.key === Qt.Key_D && event.modifiers & Qt.ControlModifier && at >= 0) root.duplicate(at)
                else event.accepted = false
            }

            delegate: Rectangle {
                id: row
                required property int index
                required property var modelData
                readonly property bool current: index === root.playingItem && root.media.duration !== undefined
                readonly property bool cut: modelData.from > 0 || modelData.to > 0
                readonly property var file: root.files[modelData.path] || ({})
                readonly property bool missing: file.known === true && file.opened !== true
                width: ListView.view.width
                height: list.rowHeight
                color: root.selected === index && list.activeFocus ? Theme.selection
                     : rowHover.hovered ? Theme.hover : current ? Qt.alpha(Theme.accent, 0.14) : "transparent"
                opacity: list.dragged === index ? 0.4 : 1
                HoverHandler { id: rowHover }

                /* How far the item playing is. */
                Rectangle {
                    visible: row.current && !(root.media.waiting === true)
                    anchors.bottom: parent.bottom
                    width: parent.width * Math.min(1, (root.media.position || 0) / Math.max(0.001, root.media.duration || 0))
                    height: 2
                    color: Theme.accent
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    preventStealing: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: list.dragged === row.index ? Qt.ClosedHandCursor : Qt.ArrowCursor
                    property real pressedAt: 0
                    onPressed: (event) => {
                        list.forceActiveFocus()
                        root.selected = row.index
                        pressedAt = event.y
                        if (event.button === Qt.RightButton)
                            menu.openFor(row.index)
                    }
                    onPositionChanged: (event) => {
                        if (!(event.buttons & Qt.LeftButton) || root.items.length < 2)
                            return
                        if (list.dragged < 0 && Math.abs(event.y - pressedAt) > 6)
                            list.dragged = row.index
                        if (list.dragged >= 0) {
                            scroller.y = mapToItem(list, 0, event.y).y
                            list.gap = list.gapAt(scroller.y)
                        }
                    }
                    onReleased: {
                        const from = list.dragged, to = list.gap
                        list.dragged = list.gap = -1
                        if (from >= 0)
                            root.move(from, to)
                    }
                    onCanceled: list.dragged = list.gap = -1
                    onDoubleClicked: (event) => { if (event.button === Qt.LeftButton) root.playNow(row.index) }
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 4
                    spacing: 4
                    /* Its number; what plays, and Play now under the mouse. */
                    Item {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        Text {
                            anchors.centerIn: parent
                            visible: !row.current && !rowHover.hovered
                            text: row.index + 1
                            color: Theme.muted
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        FluxIcon {
                            anchors.centerIn: parent
                            visible: row.current && !rowHover.hovered
                            name: root.media.paused || root.media.waiting ? "pause" : "play"
                            size: 14
                            color: Theme.accentText
                        }
                        IconToggle {
                            anchors.centerIn: parent
                            visible: rowHover.hovered
                            name: "play"
                            onClicked: root.playNow(row.index)
                            HoverHandler { id: playHover }
                            ToolTip.visible: playHover.hovered
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Play it now")
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Text {
                            Layout.fillWidth: true
                            text: root.fileName(row.modelData.path)
                            color: row.missing ? Theme.warning : row.current ? Theme.bright : Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: root.narrow ? Theme.smallFontSize + 1 : Theme.fontSize
                            font.weight: row.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideMiddle
                            ToolTip.visible: nameHover.hovered && list.dragged < 0
                            ToolTip.delay: 600
                            ToolTip.text: (row.missing ? qsTr("Could not be read: ") : "") + row.modelData.path
                            HoverHandler { id: nameHover }
                        }
                        Text {
                            visible: row.cut && root.narrow && list.sectionBelow
                            Layout.fillWidth: true
                            text: MediaTime.section(row.modelData.from, row.modelData.to)
                            color: Theme.accentText
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            elide: Text.ElideRight
                        }
                    }
                    /* The section, when it is not the whole file. */
                    Rectangle {
                        visible: row.cut && !(root.narrow && list.sectionBelow)
                        implicitWidth: cutText.implicitWidth + 12
                        implicitHeight: 18
                        radius: Theme.r(9)
                        color: Theme.selection
                        Text {
                            id: cutText
                            anchors.centerIn: parent
                            text: MediaTime.section(row.modelData.from, row.modelData.to)
                            color: Theme.accentText
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        TapHandler { onTapped: root.editSection(row.index) }
                    }
                    Text {
                        readonly property real length: root.lengthOf(row.modelData)
                        visible: row.width > 170
                        Layout.preferredWidth: Math.max(38, implicitWidth)
                        horizontalAlignment: Text.AlignRight
                        text: length > 0 ? MediaTime.clock(length) : row.missing ? "!" : "–"
                        color: row.missing ? Theme.warning : row.cut ? Theme.accentText : Theme.muted
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    IconToggle {
                        name: "scissors"
                        on: row.cut || rowHover.hovered
                        onClicked: root.editSection(row.index)
                        HoverHandler { id: cutHover }
                        ToolTip.visible: cutHover.hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Choose the section that plays")
                    }
                    IconToggle {
                        name: "dots"
                        visible: row.width > 210 /* else its right click */
                        on: rowHover.hovered
                        onClicked: { root.selected = row.index; menu.openFor(row.index) }
                    }
                }
            }
            /* Where the dragged row, or the dropped files, will go. */
            Rectangle {
                visible: list.gap >= 0 && !(list.dragged >= 0 && (list.gap === list.dragged || list.gap === list.dragged + 1))
                x: 4
                y: Math.max(0, Math.min(list.height - 2, list.gap * list.rowHeight - list.contentY - 1))
                z: 3
                width: list.width - 8
                height: 2
                color: Theme.accentBright
            }
            /* Dragging near an edge scrolls the list. */
            Timer {
                id: scroller
                property real y: 0
                interval: 16
                repeat: true
                running: list.dragged >= 0 || drop.containsDrag
                onTriggered: {
                    const by = y < 20 ? -4 : y > list.height - 20 ? 4 : 0
                    if (by) {
                        list.contentY = Math.max(0, Math.min(Math.max(0, list.contentHeight - list.height), list.contentY + by))
                        list.gap = list.gapAt(y)
                    }
                }
            }
        }
        DropArea {
            id: drop
            anchors.fill: parent
            function follow(y) { scroller.y = y; list.gap = list.gapAt(y) }
            onEntered: (drag) => {
                drag.accepted = drag.hasUrls && drag.urls.some(url => root.playable.test(url.toString()))
                if (drag.accepted)
                    follow(drag.y)
            }
            onPositionChanged: (drag) => follow(drag.y)
            onExited: list.gap = -1
            onDropped: (event) => {
                const at = list.gapAt(event.y)
                list.gap = -1
                root.add(event.urls.slice(), at)
                event.accept()
            }
        }
    }

    FluxMenu {
        id: menu
        property int item: -1
        readonly property var entry: root.items[item] || ({})
        function openFor(index) { item = index; popup() }
        FluxMenuItem { iconName: "play"; text: qsTr("Play it now"); onTriggered: root.playNow(menu.item) }
        FluxMenuItem { iconName: "scissors"; text: qsTr("Choose the section…"); onTriggered: root.editSection(menu.item) }
        FluxMenuItem {
            iconName: "restart"; text: qsTr("Clear the section")
            enabled: menu.entry.from > 0 || menu.entry.to > 0
            onTriggered: root.setSection(menu.item, 0, 0)
        }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "add"; text: qsTr("Add files…"); onTriggered: filesDialog.open() }
        FluxMenuItem { iconName: "copy"; text: qsTr("Duplicate"); onTriggered: root.duplicate(menu.item) }
        FluxMenuItem { iconName: "to-top"; text: qsTr("Move to top"); enabled: menu.item > 0; onTriggered: root.move(menu.item, 0) }
        FluxMenuItem { iconName: "to-bottom"; text: qsTr("Move to bottom"); enabled: menu.item < root.items.length - 1; onTriggered: root.move(menu.item, root.items.length) }
        FluxMenuSeparator {}
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove"); enabled: root.items.length > 1; onTriggered: root.removeAt(menu.item) }
    }
}
