import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Media Controls: one card for each media source of the project, the ones on
 * air first. Each has a big Play/Pause button, From the start, Previous and
 * Next for a playlist, the time and a bar to seek on: click or drag it. */
Panel {
    id: dock
    title: qsTr("Media Controls")
    property var manager
    property var settingsWindow

    /* The view is kept in layouts.json ("views.media"). */
    readonly property var view: Object.assign({ visibleOnly: false, remaining: false }, (manager && manager.views && manager.views.media) || {})
    function setView(change) {
        if (manager)
            manager.setView("media", Object.assign({}, view, change))
    }
    actions: FluxButton {
        iconName: "visible"; compact: true; tone: "transparent"
        checked: dock.view.visibleOnly === true
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Show only media controls of currently visible or active sources and scenes")
        onClicked: dock.setView({ visibleOnly: !dock.view.visibleOnly })
    }

    /* Read again whenever the collection, the scenes or the layers change. */
    property var sources: []
    function refresh() { sources = EngineController.mediaSources() }
    readonly property var shownSources: view.visibleOnly ? sources.filter(m => m.shown) : sources
    Component.onCompleted: refresh()
    Connections {
        target: EngineController
        function onLayersChanged() { dock.refresh() }
        function onScenesChanged() { dock.refresh() }
        function onSelectionChanged() { dock.refresh() }
    }

    function clock(seconds) { return MediaTime.clock(seconds) }
    /* The cards with their files shown, by source. */
    property var opened: ({})
    function toggleFiles(source) {
        const next = Object.assign({}, opened)
        next[source] = !next[source]
        opened = next
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: 6
        spacing: 4
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: dock.shownSources
        ScrollBar.vertical: ScrollBar {}

        delegate: Rectangle {
            id: card
            required property var modelData
            property var media: ({})
            readonly property bool live: !!media.live
            /* A narrow dock: the buttons, and what is left. */
            readonly property bool slim: width < 240
            /* There a playlist's buttons fill their line. */
            readonly property bool gearBelow: slim && (media.count || 0) > 1
            readonly property bool filesShown: dock.opened[modelData.source] === true && !live
            property var settings: ({})
            function readSettings() { settings = EngineController.sourceInfo(modelData.source).settings || ({}) }
            Component.onCompleted: readSettings()
            Connections {
                target: EngineController
                function onSelectionChanged() { card.readSettings() }
            }
            /* The section of the file, or of the playlist's item that plays,
             * as text; empty: the whole file. */
            readonly property string sectionText: {
                const lines = String(settings.playlist || "").split("\n").filter(x => x.trim() !== "")
                const part = lines.length > 1 ? (lines[media.index === undefined ? 0 : media.index] || "").split("\t")
                                              : ["", settings.in, settings.out]
                const from = Number(part[1] || 0), to = Number(part[2] || 0)
                return !live && (from > 0 || to > 0) ? MediaTime.section(from, to) : ""
            }
            function editSource() { dock.settingsWindow.edit(modelData.source) }
            readonly property bool playing: !media.paused && !media.ended && !media.waiting
            readonly property bool seekable: !live && (media.duration || 0) > 0
            readonly property string stateText: !media.hasOwnProperty("position") ? qsTr("Not loaded")
                : live ? (media.waiting ? qsTr("Connecting…") : qsTr("Live"))
                : media.waiting ? qsTr("Loading…") : media.ended ? qsTr("Ended") : media.paused ? qsTr("Paused") : qsTr("Playing")

            width: ListView.view.width - (list.ScrollBar.vertical.visible ? 10 : 0)
            height: body.implicitHeight + 12
            radius: Theme.r(6)
            color: Theme.gutter
            border.width: modelData.onAir ? 1 : 0
            border.color: "#c0392b"

            Timer {
                interval: 100
                repeat: true
                running: card.visible
                triggeredOnStart: true
                onTriggered: card.media = EngineController.mediaState(card.modelData.source)
            }
            function control(action, value) { EngineController.mediaControl(modelData.source, action, value || 0) }

            ColumnLayout {
                id: body
                x: 8; y: 6
                width: parent.width - 16
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    TapHandler { onDoubleTapped: card.editSource() }
                    FluxIcon { name: card.modelData.icon; size: 14; color: Theme.muted }
                    Text {
                        Layout.fillWidth: true
                        text: card.modelData.name
                        elide: Text.ElideRight
                        color: Theme.bright
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize + 1
                        font.weight: Font.DemiBold
                    }
                    Text {
                        visible: (card.media.count || 0) > 1
                        text: qsTr("%1 / %2").arg(card.media.index >= 0 ? card.media.index + 1 : "–").arg(card.media.count)
                        color: Theme.muted
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    Rectangle {
                        visible: card.modelData.onAir
                        width: airText.implicitWidth + 10; height: 15; radius: Theme.r(7.5)
                        color: "#c0392b"
                        Text { id: airText; anchors.centerIn: parent; text: qsTr("ON AIR"); color: "white"
                               font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize - 2; font.weight: Font.Bold }
                    }
                    Text {
                        visible: !card.slim
                        text: card.stateText
                        color: card.playing ? Theme.accent : Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    IconToggle {
                        visible: !card.slim
                        name: "settings"
                        onClicked: card.editSource()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Source properties")
                    }
                }
                /* What plays of the file; its list, when shown, has it too. */
                RowLayout {
                    readonly property bool section: card.sectionText !== "" && !card.filesShown
                    visible: section || card.gearBelow
                    Layout.fillWidth: true
                    spacing: 6
                    Rectangle {
                        visible: parent.section
                        implicitWidth: sectionRow.implicitWidth + 12
                        implicitHeight: 18
                        radius: Theme.r(9)
                        color: Theme.selection
                        Row {
                            id: sectionRow
                            anchors.centerIn: parent
                            spacing: 4
                            FluxIcon { anchors.verticalCenter: parent.verticalCenter; name: "scissors"; size: 11; color: Theme.accentText }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: card.sectionText
                                color: Theme.accentText
                                font.family: Theme.monoFamily
                                font.pixelSize: Theme.smallFontSize
                            }
                        }
                        HoverHandler { id: sectionHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: dock.toggleFiles(card.modelData.source) }
                        ToolTip.visible: sectionHover.hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("The section that plays: click to change it")
                    }
                    Item { Layout.fillWidth: true }
                    IconToggle {
                        name: "settings"
                        visible: card.gearBelow
                        onClicked: card.editSource()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Source properties")
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    FluxButton {
                        iconName: "previous"; compact: true; tone: "transparent"
                        visible: (card.media.count || 0) > 1
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Previous item")
                        onClicked: card.control("previous")
                    }
                    FluxButton {
                        visible: !card.live
                        compact: true
                        iconName: card.playing ? "pause" : "play"
                        ToolTip.visible: hovered; ToolTip.text: card.playing ? qsTr("Pause") : card.media.ended ? qsTr("Play again") : qsTr("Play")
                        onClicked: card.control(card.playing ? "pause" : "play")
                    }
                    FluxButton {
                        iconName: "next"; compact: true; tone: "transparent"
                        visible: (card.media.count || 0) > 1
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Next item")
                        onClicked: card.control("next")
                    }
                    FluxButton {
                        iconName: "restart"; compact: true; tone: "transparent"
                        visible: !card.slim || !((card.media.count || 0) > 1)
                        ToolTip.visible: hovered
                        ToolTip.text: card.live ? qsTr("Connect again") : qsTr("From the start")
                        onClicked: card.control("restart")
                    }
                    FluxSlider {
                        id: seek
                        visible: card.seekable && card.width > 190
                        Layout.fillWidth: true
                        Layout.minimumWidth: 24
                        from: 0
                        to: Math.max(0.001, card.media.duration || 0)
                        value: pressed ? value : (card.media.position || 0)
                        onMoved: card.control("seek", value)
                    }
                    Item { visible: !seek.visible; Layout.fillWidth: true }
                    /* Elapsed or remaining time: click to change. */
                    Text {
                        visible: card.seekable && !card.slim
                        text: (dock.view.remaining ? "-" + dock.clock((card.media.duration || 0) - (card.media.position || 0))
                                                   : dock.clock(card.media.position)) + " / " + dock.clock(card.media.duration)
                        color: Theme.text
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: dock.setView({ remaining: !dock.view.remaining }) }
                        ToolTip.visible: timeHover.hovered
                        ToolTip.text: dock.view.remaining ? qsTr("Remaining time: click for elapsed time") : qsTr("Elapsed time: click for remaining time")
                        HoverHandler { id: timeHover }
                    }
                    FluxButton {
                        iconName: "playlist"; compact: true; tone: "transparent"
                        visible: !card.live && card.media.position !== undefined
                        checked: card.filesShown
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Its files: order, sections, and what plays now")
                        onClicked: dock.toggleFiles(card.modelData.source)
                    }
                    FluxButton { /* wider, it is beside the name */
                        iconName: "settings"; compact: true; tone: "transparent"
                        visible: card.slim && !card.gearBelow
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Source properties")
                        onClicked: card.editSource()
                    }
                }
                Loader {
                    Layout.fillWidth: true
                    visible: active
                    active: card.filesShown
                    sourceComponent: MediaPlaylist {
                        narrow: true
                        shownRows: 6
                        sourceId: card.modelData.source
                        settings: card.settings
                        media: card.media
                        onChanged: card.readSettings()
                    }
                }
            }
        }
    }

    Text {
        visible: dock.shownSources.length === 0
        anchors.centerIn: parent
        width: parent.width - 32
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: dock.sources.length > 0 ? qsTr("No visible or active media sources.")
            : qsTr("No media sources yet.\nDrop video or audio files on the Sources list to add them.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
}
