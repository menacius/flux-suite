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

    /* Read again when the layers or the sources change. */
    readonly property var sources: {
        EngineController.layers
        return EngineController.mediaSources()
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
        spacing: 6
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: dock.sources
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
            height: body.implicitHeight + 20
            radius: 6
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
                x: 10; y: 10
                width: parent.width - 20
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    FluxIcon { name: card.modelData.icon; size: 16; color: Theme.muted }
                    Text {
                        Layout.fillWidth: true
                        text: card.modelData.name
                        elide: Text.ElideRight
                        color: Theme.bright
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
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
                        width: airText.implicitWidth + 12; height: 18; radius: 9
                        color: "#c0392b"
                        Text { id: airText; anchors.centerIn: parent; text: qsTr("ON AIR"); color: "white"
                               font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize - 1; font.weight: Font.Bold }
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
                    spacing: 6
                    FluxButton {
                        iconName: "previous"; compact: true; tone: "transparent"
                        visible: (card.media.count || 0) > 1
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Previous item")
                        onClicked: card.control("previous")
                    }
                    FluxButton {
                        visible: !card.live
                        iconName: card.playing ? "pause" : "play"
                        text: card.playing ? qsTr("Pause") : card.media.ended ? qsTr("Play again") : qsTr("Play")
                        ToolTip.visible: hovered; ToolTip.text: card.playing ? qsTr("Pause") : qsTr("Play")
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
                    Item { Layout.fillWidth: true }
                    Text {
                        visible: card.seekable
                        text: dock.clock(card.media.position) + " / " + dock.clock(card.media.duration)
                        color: Theme.text
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                    }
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
                Text {
                    visible: card.seekable
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("-%1 left").arg(dock.clock((card.media.duration || 0) - (card.media.position || 0)))
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
        }
    }

    Text {
        visible: dock.sources.length === 0
        anchors.centerIn: parent
        width: parent.width - 32
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: qsTr("No media sources yet.\nDrop video or audio files on the Sources list to add them.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
}
