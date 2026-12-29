import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Shapes
import Flux.Broadcaster

/* Adding a source, laid out as the template library: the kinds of source on
 * the left, the sources the collection already has as cards with their live
 * picture, and on the right either what a new source needs or the details of
 * the chosen one. A source already there is added as itself, not as a copy.
 * added(source) says a source was created that wants its properties. */
FluxWindow {
    id: win
    property string section: "recent"   // recent, or a kind's id
    property string search: ""
    property var existing: []
    property var choices: []
    property var chosenKeys: []
    property bool creating: false
    /* The name follows what is chosen until one is typed. */
    property bool named: false
    signal added(int source)

    title: qsTr("Add source")
    width: 1100
    height: 720
    minimumWidth: 820
    minimumHeight: 480

    /* Alphabetical by the name shown, as OBS lists them. */
    readonly property var kinds: kindList.concat(pluginKinds).sort((a, b) => a.label.localeCompare(b.label))
    readonly property var kindList: [
        { k: "audio_app", icon: "audio-app", label: qsTr("Application Audio Capture"), name: qsTr("Application Audio") },
        { k: "audio_input", icon: "audio-input", label: qsTr("Audio Input Capture"), name: qsTr("Audio Input Capture") },
        { k: "audio_output", icon: "audio-desktop", label: qsTr("Audio Output Capture"), name: qsTr("Audio Output Capture") },
        { k: "browser", icon: "source-browser", label: qsTr("Browser"), name: qsTr("Browser") },
        { k: "color", icon: "source-color", label: qsTr("Color Source"), name: qsTr("Color Source") },
        { k: "display", icon: "source-display", label: qsTr("Display Capture"), name: qsTr("Display Capture") },
        { k: "game_capture", icon: "source-game", label: qsTr("Game Capture"), name: qsTr("Game Capture") },
        { k: "title", icon: "source-title", label: qsTr("Graphic"), name: qsTr("Graphic") },
        { k: "image", icon: "source-image", label: qsTr("Image"), name: qsTr("Image") },
        { k: "media", icon: "source-media", label: qsTr("Media Source"), name: qsTr("Media Source") },
        { k: "ndi", icon: "source-ndi", label: qsTr("NDI Source"), name: qsTr("NDI Source") },
        { k: "scene", icon: "scene", label: qsTr("Scene"), name: qsTr("Scene") },
        { k: "slideshow", icon: "source-slideshow", label: qsTr("Image Slideshow"), name: qsTr("Image Slideshow") },
        { k: "test_pattern", icon: "source-test-pattern", label: qsTr("Test Pattern"), name: qsTr("Test Pattern") },
        { k: "camera", icon: "source-camera", label: qsTr("Video Capture Device"), name: qsTr("Video Capture Device") },
        { k: "virtual_set", icon: "source-virtual-set", label: qsTr("Virtual Set"), name: qsTr("Virtual Set") },
        { k: "whip", icon: "source-whip", label: qsTr("WHIP Input"), name: qsTr("WHIP Input") },
        { k: "window", icon: "source-window", label: qsTr("Window Capture"), name: qsTr("Window Capture") }
    ]
    /* Each plugin with sources of its own is a kind: "plugin:<its name>". */
    readonly property var pluginKinds: EngineController.pluginSourceKinds.map(
        p => ({ k: "plugin:" + p.plugin, icon: p.icon, label: p.title, name: p.title }))
    readonly property string kind: section === "recent" ? "" : section
    readonly property var current: kinds.find(k => k.k === kind) || ({})
    /* A kind that is given a file or an address here. */
    readonly property bool pathKind: kind === "image" || kind === "media" || kind === "browser"
    /* A kind that is given one of a list. */
    readonly property bool pluginKind: kind.startsWith("plugin:")
    readonly property bool listKind: pluginKind
                                     || ["audio_app", "audio_input", "audio_output", "display", "title", "ndi",
                                         "camera", "virtual_set", "window", "game_capture"].indexOf(kind) >= 0
    /* Graphics that are virtual sets are chosen with the virtual sets; their
     * ids are told apart from the built-in sets' by "title:". */
    function isSet(title) { return !!title.meta && title.meta.typeIcon === "title-type-virtual-set" }
    readonly property var options: kind === "title" ? EngineController.motionTitles.filter(t => !isSet(t))
        : kind === "virtual_set" ? choices.concat(EngineController.motionTitles.filter(t => isSet(t))
              .map(t => ({ id: "title:" + t.id, label: t.label })))
        : choices
    readonly property var choice: picked()
    /* As it is now: a binding may not have caught up when the list's row changes. */
    function picked() {
        return listKind && listChoice.currentIndex >= 0 ? options[listChoice.currentIndex] || null : null
    }
    /* The graphic chosen for a new source, if it is one. */
    readonly property string chosenTitle: !choice ? "" : kind === "title" ? choice.id
        : kind === "virtual_set" && choice.id.startsWith("title:") ? choice.id.substring(6) : ""

    /* Every scene is a source already, whether or not another one shows it. */
    readonly property var entries: {
        const list = section === "scene"
            ? choices.map(s => {
                  const source = existing.find(e => e.kind === "scene" && e.name === s.label)
                  return { key: "scene:" + s.id, scene: s.id, name: s.label, kind: "scene", icon: "scene", video: true,
                           scenes: source ? source.scenes : [], here: source ? source.here : false }
              })
            : existing.filter(e => section === "recent" || kindOf(e) === section)
                      .map(e => Object.assign({ key: "source:" + e.source }, e))
        const needle = search.trim().toLowerCase()
        return needle === "" ? list : list.filter(e => e.name.toLowerCase().indexOf(needle) >= 0)
    }
    readonly property var chosen: entries.filter(e => chosenKeys.indexOf(e.key) >= 0)
    /* The one the details are about. */
    readonly property var shown: chosen.length === 1 ? chosen[0] : null

    function start(k) {
        search = ""
        searchField.text = ""
        visibleCheck.checked = true
        existing = EngineController.existingSources()
        show_(k || "recent")
        open()
    }
    function show_(k) {
        section = k
        chosenKeys = []
        choices = []
        creating = k !== "recent" && k !== "scene"
        named = false
        pathField.text = ""
        nameField.text = ""
        grid.contentY = 0
        if (k === "title" || k === "virtual_set")
            EngineController.refreshMotionTitles()
        refreshChoices()
        listChoice.currentIndex = options.length > 0 ? 0 : -1
        suggest()
        if (creating) {
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
    }
    function refreshChoices() {
        if (kind !== "title" && (listKind || kind === "scene"))
            choices = EngineController.targets(kind)
    }
    function kindOf(e) {
        return e.virtualSet ? "virtual_set" : e.kind === "plugin" && e.plugin ? "plugin:" + e.plugin : e.kind
    }
    function countOf(k) { return existing.filter(e => kindOf(e) === k).length }
    function labelOf(k) { return (kinds.find(entry => entry.k === k) || {}).label || (k === "plugin" ? qsTr("Plugin Source") : "") }
    function localPath(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/{3}/, "").replace(/^file:/, ""))
    }
    function thumbnailOf(title) {
        const found = title ? EngineController.motionTitles.find(t => t.id === title) : null
        return found && found.thumbnail ? found.thumbnail : ""
    }

    /* What the new source is of. */
    function target() {
        if (kind === "color")
            return "#202a44"
        if (kind === "browser") {
            const page = pathField.text.trim()
            return page === "" ? "about:blank" : /^[a-z][a-z0-9+.-]*:/i.test(page) ? page : "https://" + page
        }
        if (pathKind)
            return pathField.text.trim()
        const choice = picked()
        if (!choice)
            return ""
        return kind === "virtual_set" && choice.id.startsWith("title:") ? choice.id.substring(6) : choice.id
    }
    /* The name it gets by itself: its file's, page's or device's. */
    function ownName() {
        if (kind === "browser") {
            const host = /^[a-z][a-z0-9+.-]*:\/\/([^\/:?#]+)/i.exec(target())
            return host ? host[1] : pathField.text.trim() !== "" ? pathField.text.trim().split(/[\\\/]/).pop() : current.name
        }
        if (pathKind) {
            const path = pathField.text.trim()
            return path === "" ? current.name : /^[a-z][a-z0-9+.-]+:\/\//i.test(path) ? path : path.split(/[\\\/]/).pop()
        }
        const choice = picked()
        if (!choice)
            return current.name || ""
        if (choice.id === "" && kind === "audio_input")
            return qsTr("Mic/Aux")
        if (choice.id === "" && kind === "audio_output")
            return qsTr("Desktop audio")
        return choice.label || current.name
    }
    function suggest() {
        if (creating && !named)
            nameField.text = EngineController.freeSourceName(ownName())
    }
    readonly property bool nameTaken: creating && nameField.text.trim() !== ""
                                      && EngineController.freeSourceName(nameField.text.trim()) !== nameField.text.trim()
    /* An image needs its file; the rest can be set in their properties. */
    readonly property bool ready: creating && !nameTaken && (kind !== "image" || pathField.text.trim() !== "")
                                  && (!listKind || listChoice.currentIndex >= 0)

    function create() {
        if (!ready)
            return
        const what = target()
        const name = nameField.text.trim() !== "" ? nameField.text.trim() : ownName()
        const made = chosenTitle !== "" ? "title" : pluginKind ? "plugin" : kind
        const source = EngineController.addSource(made, what, name, name, visibleCheck.checked)
        if (source <= 0)
            return
        const done = kind === "image" || made === "title" || (kind === "media" && what !== "")
        close()
        if (!done)
            added(source)
    }
    function add(list) {
        if (list.length === 0)
            return
        /* The first one chosen ends up on top. */
        for (const entry of list.slice().reverse()) {
            if (entry.scene !== undefined)
                EngineController.addSource("scene", entry.scene, "", "", visibleCheck.checked)
            else
                EngineController.addExistingSource(entry.source, visibleCheck.checked)
        }
        close()
    }
    function choose(entry, more) {
        creating = false
        if (!more)
            chosenKeys = [entry.key]
        else if (chosenKeys.indexOf(entry.key) >= 0)
            chosenKeys = chosenKeys.filter(k => k !== entry.key)
        else
            chosenKeys = chosenKeys.concat([entry.key])
    }

    Connections {
        target: EngineController
        enabled: win.visible
        function onLayersChanged() { win.existing = EngineController.existingSources() }
        function onMotionTitlesChanged() {
            win.existing = EngineController.existingSources()
            if (win.kind !== "title" && win.kind !== "virtual_set")
                return
            if (listChoice.currentIndex < 0 && win.options.length > 0)
                listChoice.currentIndex = 0
            win.suggest()
        }
    }

    FileDialog {
        id: fileDialog
        title: win.kind === "image" ? qsTr("Choose an image") : win.kind === "browser" ? qsTr("Choose a page") : qsTr("Choose a media file")
        nameFilters: win.kind === "image" ? [qsTr("Images (*.png *.jpg *.jpeg *.jfif *.bmp *.tif *.tiff *.ico *.heic *.avif *.gif *.webp *.exr)")]
                   : win.kind === "browser" ? [qsTr("Web pages (*.html *.htm)"), qsTr("All files (*)")]
                   : [qsTr("Media (*.mp4 *.m4v *.mkv *.mov *.webm *.avi *.ts *.m2ts *.mts *.mxf *.flv *.wmv *.mpg *.mpeg *.ogv *.3gp *.gif *.webp *.mp3 *.wav *.flac *.ogg *.opus *.m4a *.aac *.wma *.aiff *.ac3)"),
                      qsTr("All files (*)")]
        onAccepted: pathField.text = win.localPath(selectedFile)
    }

    /* A source's picture, else the graphic's own, else its icon. It stands
     * still; while `playing` (the mouse is over it) it moves: the source as
     * it is now, a graphic from its beginning. */
    component Shot: Rectangle {
        id: shot
        property var entry: null
        property int iconSize: 28
        property bool playing: false
        readonly property int playingSource: playing && entry && entry.video && entry.source ? entry.source : 0
        property int lookedAt: 0
        onPlayingSourceChanged: {
            if (lookedAt > 0)
                EngineController.lookAtSource(lookedAt, false)
            lookedAt = playingSource
            if (lookedAt > 0)
                EngineController.lookAtSource(lookedAt, true)
        }
        Component.onDestruction: if (lookedAt > 0) EngineController.lookAtSource(lookedAt, false)
        readonly property bool scene: entry !== null && entry.scene !== undefined
        readonly property string serial: scene ? EngineController.thumbnails[entry.scene] || "" : ""
        readonly property string still: entry && entry.kind === "title" ? win.thumbnailOf(entry.title) : ""
        radius: Theme.r(4)
        clip: true
        gradient: Gradient {
            GradientStop { position: 0; color: "#3a4150" }
            GradientStop { position: 1; color: "#1c2028" }
        }
        FluxIcon {
            visible: !live.hasPicture && !motion.hasPicture && picture.status !== Image.Ready
            anchors.centerIn: parent
            name: shot.entry ? shot.entry.icon : "add"
            size: shot.iconSize
            color: Theme.bright
        }
        Image {
            id: picture
            anchors.fill: parent
            visible: !live.hasPicture && !motion.hasPicture
            source: shot.serial !== "" ? "image://scenes/" + shot.entry.scene + "?" + shot.serial : shot.still
            cache: false
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
        }
        SourcePreviewItem {
            id: live
            anchors.fill: parent
            visible: win.visible
            live: shot.playing
            source: shot.entry && !shot.scene && shot.entry.kind !== "title" && shot.entry.video ? shot.entry.source : 0
        }
        TemplatePreviewItem {
            id: motion
            anchors.fill: parent
            title: shot.entry && shot.entry.kind === "title" && shot.entry.title ? shot.entry.title : ""
            revision: shot.still
            playing: shot.playing && win.visible
        }
        PreviewLoading { visible: motion.loading }
    }
    component Note: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        elide: Text.ElideRight
    }
    component Heading: Text {
        color: Theme.bright
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
    }

    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 10
            FormField {
                id: searchField
                Layout.preferredWidth: 320
                placeholderText: qsTr("Search sources")
                onTextChanged: win.search = text
            }
            Item { Layout.fillWidth: true }
            ViewButton { id: viewButton; setting: "addSourceView" }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            /* The kinds */
            ListView {
                id: kindView
                /* From its header, which the list alone does not keep to when
                 * it is a little taller than the window. */
                Connections {
                    target: win
                    function onVisibleChanged() { if (win.visible) Qt.callLater(kindView.positionViewAtBeginning) }
                }
                Layout.preferredWidth: 240
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                header: Column {
                    width: ListView.view ? ListView.view.width : 240
                    SelectableRow {
                        width: parent.width
                        height: 30
                        iconName: "clock"
                        label: qsTr("Recently created")
                        detail: win.existing.length > 0 ? String(win.existing.length) : ""
                        selected: win.section === "recent"
                        onClicked: win.show_("recent")
                    }
                    FormHeading {
                        leftPadding: 12
                        topPadding: 12
                        bottomPadding: 4
                        text: Theme.capitals(qsTr("Kinds of source"))
                    }
                }
                model: win.kinds
                delegate: SelectableRow {
                    required property var modelData
                    readonly property int count: win.countOf(modelData.k)
                    width: ListView.view.width
                    height: 30
                    iconName: modelData.icon
                    label: modelData.label
                    detail: count > 0 ? String(count) : ""
                    selected: win.section === modelData.k
                    onClicked: win.show_(modelData.k)
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

            /* A new one, and those there are */
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                Rectangle {
                    id: newStrip
                    visible: win.kind !== "" && win.kind !== "scene"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 60
                    Layout.margins: 12
                    Layout.bottomMargin: 0
                    radius: Theme.r(6)
                    color: win.creating ? Theme.selection : newHover.hovered ? Theme.raised : "transparent"
                    HoverHandler { id: newHover }
                    TapHandler {
                        onTapped: {
                            win.chosenKeys = []
                            win.creating = true
                            win.suggest()
                            nameField.forceActiveFocus()
                            nameField.selectAll()
                        }
                    }
                    Shape {
                        anchors.fill: parent
                        ShapePath {
                            strokeWidth: 1.5
                            strokeColor: win.creating ? Theme.accent : Theme.borderStrong
                            strokeStyle: ShapePath.DashLine
                            dashPattern: [5, 4]
                            fillColor: "transparent"
                            PathRectangle {
                                x: 1; y: 1
                                width: newStrip.width - 2
                                height: newStrip.height - 2
                                radius: newStrip.radius
                            }
                        }
                    }
                    Row {
                        anchors.centerIn: parent
                        spacing: 8
                        FluxIcon { anchors.verticalCenter: parent.verticalCenter; name: "add"; size: 18; color: Theme.bright }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Add a new source: %1").arg(win.current.label || "")
                            color: Theme.bright
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.DemiBold
                        }
                    }
                }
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
                        cellHeight: mode === "grid" ? Math.round((cellWidth - 16) * 9 / 16) + 56
                                  : mode === "thumbs" ? Math.max(40, viewButton.size + 12) : 34
                        model: win.entries.length
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Item {
                            id: card
                            required property int index
                            readonly property var entry: win.entries[index] || ({ key: "", name: "", icon: "add", kind: "", scenes: [] })
                            readonly property bool current: win.chosenKeys.indexOf(entry.key) >= 0
                            readonly property string note: entry.here ? qsTr("Already in this scene") : win.labelOf(win.kindOf(entry))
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
                                acceptedModifiers: Qt.NoModifier
                                onTapped: win.choose(card.entry, false)
                                onDoubleTapped: win.add([card.entry])
                            }
                            TapHandler {
                                acceptedModifiers: Qt.ControlModifier
                                onTapped: win.choose(card.entry, true)
                            }
                            Shot {
                                id: shot
                                visible: grid.mode !== "list"
                                x: 8
                                y: grid.mode === "grid" ? 8 : Math.round((card.height - height) / 2)
                                width: grid.mode === "grid" ? card.width - 16 : Math.round(viewButton.size * 16 / 9)
                                height: grid.mode === "grid" ? Math.round(width * 9 / 16) : viewButton.size
                                iconSize: Math.min(28, Math.round(height * 0.6))
                                /* Nothing is drawn for the plain list. */
                                entry: grid.mode === "list" ? null : card.entry
                                playing: cardHover.hovered && win.visible
                            }
                            FluxIcon {
                                id: rowIcon
                                visible: grid.mode === "list"
                                x: 12
                                anchors.verticalCenter: parent.verticalCenter
                                name: card.entry.icon
                                size: 16
                                color: card.current ? Theme.bright : Theme.muted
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
                                    text: card.entry.name
                                    color: card.current ? Theme.bright : Theme.text
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    font.weight: Font.DemiBold
                                }
                                Note {
                                    width: parent.width
                                    text: card.note
                                }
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
                                    text: card.entry.name
                                    color: card.current ? Theme.bright : Theme.text
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                }
                                Note { text: card.note }
                            }
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: win.entries.length === 0
                        width: parent.width - 40
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: win.search.trim() !== "" ? qsTr("No source matches.")
                            : win.section === "recent" ? qsTr("No sources yet: choose a kind on the left.")
                            : win.section === "scene" ? qsTr("No other scene can be shown in this one.")
                            : qsTr("None of this kind yet.")
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

            /* What the new one needs, or about the chosen ones */
            Item {
                Layout.fillWidth: false
                Layout.preferredWidth: 320
                Layout.maximumWidth: 320
                Layout.fillHeight: true
                Layout.margins: 12

                ColumnLayout {
                    anchors.fill: parent
                    visible: win.creating
                    spacing: 8
                    Heading { Layout.fillWidth: true; text: win.current.label || "" }
                    Shot {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(width * 9 / 16)
                        iconSize: 40
                        HoverHandler { id: newShotHover }
                        playing: newShotHover.hovered && win.visible
                        entry: win.creating ? { icon: win.current.icon, video: false, title: win.chosenTitle,
                                                kind: win.chosenTitle !== "" ? "title" : win.kind } : null
                    }
                    FormLabel { text: qsTr("Name") }
                    FormField {
                        id: nameField
                        Layout.fillWidth: true
                        placeholderText: win.current.name || ""
                        onTextEdited: win.named = text.trim() !== ""
                        onAccepted: win.create()
                    }
                    FormHint {
                        Layout.fillWidth: true
                        visible: win.nameTaken
                        color: Theme.warning
                        text: qsTr("Another scene or source has this name.")
                    }
                    FormLabel {
                        visible: win.pathKind
                        text: win.kind === "browser" ? qsTr("Page") : qsTr("File")
                    }
                    RowLayout {
                        visible: win.pathKind
                        Layout.fillWidth: true
                        spacing: 6
                        FormField {
                            id: pathField
                            Layout.fillWidth: true
                            placeholderText: win.kind === "browser" ? "https://" : win.kind === "media" ? qsTr("File, or srt://host:9000, rist://@:5000") : qsTr("Image file")
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            onTextChanged: win.suggest()
                            onAccepted: win.create()
                        }
                        FluxButton {
                            text: qsTr("Browse…")
                            compact: true
                            onClicked: fileDialog.open()
                        }
                    }
                    FormLabel {
                        visible: win.listKind && win.options.length > 0
                        text: win.kind === "title" ? qsTr("Graphic") : win.kind === "virtual_set" ? qsTr("Set")
                            : win.pluginKind ? qsTr("Source") : qsTr("Capture")
                    }
                    RowLayout {
                        visible: win.listKind
                        Layout.fillWidth: true
                        spacing: 6
                        FormChoice {
                            id: listChoice
                            visible: win.options.length > 0
                            Layout.fillWidth: true
                            model: win.options
                            textRole: "label"
                            iconName: win.current.icon || "dots"
                            onCurrentIndexChanged: win.suggest()
                        }
                        FormHint {
                            visible: win.options.length === 0
                            Layout.fillWidth: true
                            color: Theme.warning
                            text: win.kind === "title" ? (EngineController.motionState === "loading" ? qsTr("Starting Graphics…")
                                                          : EngineController.motionState !== "" ? EngineController.motionState : qsTr("No graphics yet"))
                                : win.kind === "camera" ? qsTr("No cameras found")
                                : win.kind === "ndi" ? qsTr("No NDI sources found yet. They appear as they answer.")
                                : qsTr("Nothing to capture")
                        }
                        FluxButton {
                            iconName: "refresh"
                            compact: true
                            onClicked: {
                                const kept = listChoice.currentIndex >= 0 && win.options[listChoice.currentIndex]
                                             ? win.options[listChoice.currentIndex].id : ""
                                if (win.kind === "title")
                                    EngineController.refreshMotionTitles()
                                win.refreshChoices()
                                const at = win.options.findIndex(o => o.id === kept)
                                listChoice.currentIndex = at >= 0 ? at : win.options.length > 0 ? 0 : -1
                                win.suggest()
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    FluxButton {
                        Layout.fillWidth: true
                        iconName: "add"
                        text: qsTr("Create and add")
                        tone: Theme.accent
                        enabled: win.ready
                        onClicked: win.create()
                    }
                }

                ColumnLayout {
                    anchors.fill: parent
                    visible: !win.creating
                    spacing: 8
                    Shot {
                        visible: win.shown !== null
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(width * 9 / 16)
                        iconSize: 40
                        HoverHandler { id: aboutShotHover }
                        playing: aboutShotHover.hovered && win.visible
                        entry: win.creating ? null : win.shown
                    }
                    Heading {
                        Layout.fillWidth: true
                        visible: win.chosen.length > 0
                        text: win.shown ? win.shown.name : qsTr("%1 sources").arg(win.chosen.length)
                    }
                    Note {
                        Layout.fillWidth: true
                        visible: win.shown !== null
                        text: win.shown ? win.labelOf(win.kindOf(win.shown)) : ""
                    }
                    FormLabel {
                        Layout.fillWidth: true
                        visible: win.chosen.length > 0
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
                        text: !win.shown ? win.chosen.map(e => e.name).join(", ")
                            : win.shown.scenes.length > 0 ? qsTr("In the scenes: %1").arg(win.shown.scenes.join(", "))
                            : qsTr("In no scene")
                    }
                    FormHint {
                        Layout.fillWidth: true
                        text: win.chosen.length === 0
                              ? qsTr("Choose a source to add it to the scene, or a kind on the left to make a new one. Ctrl chooses more than one.")
                              : qsTr("The same source is shown in every scene that has it: its settings, filters and sound change everywhere.")
                    }
                    Item { Layout.fillHeight: true }
                    FluxButton {
                        Layout.fillWidth: true
                        iconName: "add"
                        text: qsTr("Add to the scene")
                        tone: Theme.accent
                        enabled: win.chosen.length > 0
                        onClicked: win.add(win.chosen)
                    }
                }
            }
        }
        WindowFooter {
            onCloseClicked: win.close()
            FormCheck {
                id: visibleCheck
                text: qsTr("Make source visible")
                checked: true
            }
        }
    }
}
