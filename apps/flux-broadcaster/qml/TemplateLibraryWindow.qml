import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The Flux Motion template library: the built-in series and the user's own
 * templates, by series and type, with favourites and search. A template is
 * added to the titles as a new title. The first opening installs the
 * built-in templates, which takes a while. */
FluxWindow {
    id: win
    property var entries: []
    property string root: ""
    property bool loading: false
    property string section: "all"   // all, favorites, series:<name>, type:<name>
    property string search: ""
    property string chosenPath: ""
    property string message: ""
    signal added(string titleId)

    title: qsTr("Template library")
    width: 1100
    height: 720
    minimumWidth: 760
    minimumHeight: 480

    GraphicsCalls { id: calls }

    function edit() {
        message = ""
        open()
        if (entries.length === 0) load()
    }
    function load() {
        loading = true
        calls.call("templates-list", [], (ok, r) => {
            loading = false
            if (!ok) { message = r; return }
            root = r.root
            entries = r.entries || []
        })
    }
    function groups(key) {
        const counts = {}
        for (const e of entries) counts[e[key]] = (counts[e[key]] || 0) + 1
        return Object.keys(counts).sort((a, b) => a.localeCompare(b)).map(k => ({ name: k, count: counts[k] }))
    }
    readonly property var seriesList: groups("series")
    readonly property var typeList: groups("type")
    readonly property var shown: {
        const needle = search.toLowerCase()
        return entries.filter(e => {
            if (section === "favorites" && !e.favorite) return false
            if (section.startsWith("series:") && e.series !== section.slice(7)) return false
            if (section.startsWith("type:") && e.type !== section.slice(5)) return false
            if (needle === "") return true
            return (e.title + " " + e.description + " " + e.series + " " + e.type + " " + (e.fields || []).join(" "))
                       .toLowerCase().indexOf(needle) >= 0
        })
    }
    /* Pictures are files of their full size; read as large as they are shown. */
    function picture(entry) {
        return entry && entry.picture ? "file:///" + encodeURI(entry.picture.replace(/\\/g, "/")).replace(/#/g, "%23") : ""
    }
    readonly property var chosen: entries.find(e => e.path === chosenPath) || null

    function use(entry) {
        if (!entry) return
        calls.call("template-use", [entry.path], (ok, r) => {
            if (!ok) { message = r; return }
            message = qsTr("“%1” was added to the titles.").arg(entry.title)
            added(r)
            close()
        })
    }
    function toggleFavorite(entry) {
        const on = !entry.favorite
        calls.call("template-favorite", [entry.key, on], (ok) => {
            if (!ok) return
            entries = entries.map(e => e.path === entry.path ? Object.assign({}, e, { favorite: on }) : e)
        })
    }
    function remove(entry) {
        calls.call("template-delete", [entry.path], (ok, r) => {
            if (!ok) { message = r; return }
            entries = entries.filter(e => e.path !== entry.path)
            chosenPath = ""
        })
    }

    component SideRow: SelectableRow {
        property string key
        property int count: 0
        width: parent ? parent.width : 200
        height: 30
        selected: win.section === key
        detail: count > 0 ? String(count) : ""
        onClicked: win.section = key
    }
    component Kind: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }

    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 10
            FormField {
                Layout.preferredWidth: 320
                placeholderText: qsTr("Search templates")
                onTextChanged: win.search = text
            }
            Item { Layout.fillWidth: true }
            ViewButton { id: viewButton; setting: "templateView" }
            FluxButton { iconName: "folder"; text: qsTr("Open the folder"); compact: true; enabled: win.root !== ""
                         onClicked: Qt.openUrlExternally("file:///" + win.root.replace(/\\/g, "/")) }
            FluxButton { iconName: "refresh"; compact: true; onClicked: win.load() }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            /* Sections */
            ListView {
                Layout.preferredWidth: 220
                Layout.fillHeight: true
                clip: true
                ScrollBar.vertical: ScrollBar {}
                model: [{ key: "all", label: qsTr("All templates"), icon: "template", count: win.entries.length },
                        { key: "favorites", label: qsTr("Favourites"), icon: "star", count: win.entries.filter(e => e.favorite).length },
                        "-series"]
                       .concat(win.seriesList.map(s => ({ key: "series:" + s.name, label: s.name, icon: "folders", count: s.count })))
                       .concat(["-type"])
                       .concat(win.typeList.map(t => ({ key: "type:" + t.name, label: t.name, icon: "layout", count: t.count })))
                delegate: Loader {
                    required property var modelData
                    width: ListView.view.width
                    sourceComponent: typeof modelData === "string" ? heading : row
                    Component {
                        id: heading
                        FormHeading {
                            leftPadding: 12
                            topPadding: 12
                            bottomPadding: 4
                            text: Theme.capitals(modelData === "-series" ? qsTr("Series") : qsTr("Types"))
                        }
                    }
                    Component {
                        id: row
                        SideRow { key: modelData.key; label: modelData.label; iconName: modelData.icon; count: modelData.count }
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

            /* Cards */
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                GridView {
                    id: grid
                    anchors.fill: parent
                    anchors.margins: 8
                    clip: true
                    /* The list views are a grid of one column. */
                    readonly property string mode: viewButton.mode
                    readonly property int columnCount: mode === "grid" ? Math.max(1, Math.floor(width / viewButton.size)) : 1
                    cellWidth: Math.floor(width / columnCount)
                    cellHeight: mode === "grid" ? Math.round((cellWidth - 12) * 9 / 16) + 52
                              : mode === "thumbs" ? Math.max(40, viewButton.size + 12) : 34
                    model: win.shown.length
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: card
                        required property int index
                        readonly property var entry: win.shown[index]
                        readonly property bool current: win.chosenPath === entry.path
                        width: grid.cellWidth
                        height: grid.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: grid.mode === "grid" ? 4 : 1
                            radius: Theme.r(6)
                            color: card.current ? Theme.selection : cardHover.hovered ? Theme.raised : "transparent"
                            border.color: card.current ? Theme.accent : "transparent"
                        }
                        HoverHandler { id: cardHover }
                        TapHandler {
                            onTapped: win.chosenPath = card.entry.path
                            onDoubleTapped: win.use(card.entry)
                        }
                        /* Graphics over a neutral programme backdrop, so white and dark artwork stay readable. */
                        Rectangle {
                            id: shot
                            visible: grid.mode !== "list"
                            x: 8
                            y: grid.mode === "grid" ? 8 : Math.round((card.height - height) / 2)
                            width: grid.mode === "grid" ? card.width - 16 : Math.round(viewButton.size * 16 / 9)
                            height: grid.mode === "grid" ? Math.round(width * 9 / 16) : viewButton.size
                            radius: Theme.r(4)
                            gradient: Gradient {
                                GradientStop { position: 0; color: "#3a4150" }
                                GradientStop { position: 1; color: "#1c2028" }
                            }
                            Image {
                                anchors.fill: parent
                                visible: !motion.hasPicture
                                source: shot.visible ? win.picture(card.entry) : ""
                                sourceSize.width: 800
                                fillMode: Image.PreserveAspectFit
                                smooth: true
                                mipmap: true
                                asynchronous: true
                            }
                            TemplatePreviewItem {
                                id: motion
                                anchors.fill: parent
                                file: card.entry.path
                                playing: cardHover.hovered && shot.visible && win.visible
                            }
                            PreviewLoading { visible: motion.loading }
                            FluxIcon { visible: !card.entry.picture && !motion.hasPicture; anchors.centerIn: parent; name: "template"; size: 24; color: Theme.disabled }
                            FluxIcon {
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 6
                                name: card.entry.favorite ? "star-filled" : "star"
                                size: 16
                                color: card.entry.favorite ? Theme.accentBright : Theme.bright
                                visible: grid.mode === "grid" && (card.entry.favorite || cardHover.hovered)
                                TapHandler { onTapped: win.toggleFavorite(card.entry) }
                            }
                        }
                        FluxIcon {
                            visible: grid.mode === "list"
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            name: "template"
                            size: 16
                            color: card.current ? Theme.bright : Theme.muted
                        }
                        RowLayout {
                            visible: grid.mode !== "grid"
                            anchors.left: parent.left
                            anchors.leftMargin: grid.mode === "list" ? 38 : shot.x + shot.width + 12
                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 12
                            Text {
                                Layout.fillWidth: true
                                text: card.entry.title
                                color: card.current ? Theme.bright : Theme.text
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                            }
                            Kind { text: card.entry.series + " · " + card.entry.type }
                            FluxIcon {
                                name: card.entry.favorite ? "star-filled" : "star"
                                size: 16
                                color: card.entry.favorite ? Theme.accentBright : Theme.muted
                                opacity: card.entry.favorite || cardHover.hovered ? 1 : 0
                                TapHandler { onTapped: win.toggleFavorite(card.entry) }
                            }
                        }
                        Column {
                            visible: grid.mode === "grid"
                            anchors.left: shot.left
                            anchors.right: shot.right
                            anchors.top: shot.bottom
                            anchors.topMargin: 5
                            spacing: 1
                            Text {
                                width: parent.width
                                text: card.entry.title
                                color: card.current ? Theme.bright : Theme.text
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                font.weight: Font.DemiBold
                            }
                            Kind {
                                width: parent.width
                                text: card.entry.series + " · " + card.entry.type
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: win.loading || win.shown.length === 0
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: win.loading ? qsTr("Preparing the template library… The first time, the built-in templates are installed: this takes a little while.")
                        : win.section === "favorites" && win.search === "" ? qsTr("No favourites yet: star a template.")
                        : qsTr("No template matches.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

            /* Details: a column of its own width beside the cards. What does
             * not fit scrolls; the buttons stay in sight. */
            ColumnLayout {
                Layout.fillWidth: false
                Layout.preferredWidth: 320
                Layout.maximumWidth: 320
                Layout.fillHeight: true
                Layout.margins: 12
                spacing: 8
                visible: win.chosen !== null
                Flickable {
                    id: details
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: width
                    contentHeight: about.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    Connections {
                        target: win
                        function onChosenPathChanged() { details.contentY = 0 }
                    }
                    ColumnLayout {
                        id: about
                        width: details.width
                        spacing: 8
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.round(width * 9 / 16)
                            radius: Theme.r(4)
                            gradient: Gradient {
                                GradientStop { position: 0; color: "#3a4150" }
                                GradientStop { position: 1; color: "#1c2028" }
                            }
                            Image {
                                anchors.fill: parent
                                visible: !aboutMotion.hasPicture
                                source: win.picture(win.chosen)
                                sourceSize.width: 800
                                fillMode: Image.PreserveAspectFit
                                smooth: true
                                mipmap: true
                                asynchronous: true
                            }
                            HoverHandler { id: aboutHover }
                            TemplatePreviewItem {
                                id: aboutMotion
                                anchors.fill: parent
                                file: win.chosen ? win.chosen.path : ""
                                playing: aboutHover.hovered && win.visible
                            }
                            PreviewLoading { visible: aboutMotion.loading }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: win.chosen ? win.chosen.title : ""
                            color: Theme.bright
                            wrapMode: Text.WordWrap
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.titleFontSize
                            font.weight: Font.DemiBold
                        }
                        Kind {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: win.chosen ? [win.chosen.series, win.chosen.type,
                                                win.chosen.stinger ? qsTr("Stinger") : win.chosen.loops ? qsTr("Loops") : ""]
                                                   .filter(x => x).join(" · ") : ""
                        }
                        FormLabel {
                            Layout.fillWidth: true
                            visible: text !== ""
                            wrapMode: Text.WordWrap
                            elide: Text.ElideNone
                            text: win.chosen ? win.chosen.description : ""
                        }
                        Kind {
                            Layout.fillWidth: true
                            visible: win.chosen !== null && (win.chosen.fields || []).length > 0
                            wrapMode: Text.WordWrap
                            text: win.chosen ? qsTr("Live text: %1").arg((win.chosen.fields || []).join(", ")) : ""
                        }
                        Kind {
                            Layout.fillWidth: true
                            visible: win.chosen !== null && win.chosen.sceneWindows > 0
                            text: win.chosen ? qsTr("Scene windows: %1").arg(win.chosen.sceneWindows) : ""
                        }
                        Kind {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: win.chosen ? [win.chosen.creator, win.chosen.created].filter(x => x).join(" · ") : ""
                        }
                    }
                }
                FluxButton {
                    Layout.fillWidth: true
                    iconName: "add"
                    text: qsTr("Add to my titles")
                    tone: Theme.accent
                    onClicked: win.use(win.chosen)
                }
                RowLayout {
                    Layout.fillWidth: true
                    FluxButton {
                        Layout.fillWidth: true
                        iconName: win.chosen && win.chosen.favorite ? "star-filled" : "star"
                        text: win.chosen && win.chosen.favorite ? qsTr("Favourite") : qsTr("Add to favourites")
                        compact: true
                        onClicked: win.toggleFavorite(win.chosen)
                    }
                    FluxButton {
                        iconName: "remove"
                        compact: true
                        enabled: win.chosen !== null && !win.chosen.builtIn
                        ToolTip.visible: hovered
                        ToolTip.text: win.chosen && win.chosen.builtIn ? qsTr("Built-in templates stay") : qsTr("Delete the template")
                        onClicked: deletePopup.open()
                    }
                }
            }
        }
        WindowFooter {
            message: win.message !== "" ? win.message : qsTr("%1 templates").arg(win.shown.length)
            calm: win.message === ""
            onCloseClicked: win.close()
        }
    }

    Popup {
        id: deletePopup
        anchors.centerIn: parent
        width: 360
        padding: 14
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: ColumnLayout {
            spacing: 10
            FormLabel { text: qsTr("Delete “%1”?").arg(win.chosen ? win.chosen.title : ""); font.weight: Font.DemiBold }
            FormHint { Layout.fillWidth: true; text: qsTr("The template file is deleted from the library. Titles made from it stay.") }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: deletePopup.close() }
                FluxButton { text: qsTr("Delete"); compact: true; tone: Theme.live
                             onClicked: { win.remove(win.chosen); deletePopup.close() } }
            }
        }
    }
}
