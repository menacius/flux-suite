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

    function clock(seconds) {
        const s = Math.max(0, Math.floor(seconds || 0))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, r = s % 60
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : String(m)) + ":" + String(r).padStart(2, "0")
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
                        text: qsTr("%1 / %2").arg((card.media.index || 0) + 1).arg(card.media.count)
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
                        text: card.stateText
                        color: card.playing ? Theme.accent : Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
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
                        ToolTip.visible: hovered
                        ToolTip.text: card.live ? qsTr("Connect again") : qsTr("From the start")
                        onClicked: card.control("restart")
                    }
                    FluxSlider {
                        id: seek
                        visible: card.seekable
                        Layout.fillWidth: true
                        from: 0
                        to: Math.max(0.001, card.media.duration || 0)
                        value: pressed ? value : (card.media.position || 0)
                        onMoved: card.control("seek", value)
                    }
                    Item { visible: !card.seekable; Layout.fillWidth: true }
                    /* Elapsed or remaining time: click to change. */
                    Text {
                        visible: card.seekable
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
