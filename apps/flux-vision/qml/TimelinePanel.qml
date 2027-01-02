import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The sequences as tabs, the tools, the tracks' heads, the timeline and the
 * levels. */
Rectangle {
    id: root
    property var levels: ({})
    signal clipMenuRequested()
    signal markerRequested(var marker)
    signal sequenceSettingsRequested()
    signal nameRequested(string title, string value, var done)
    signal newSequenceRequested()
    signal captionRequested(var id)
    readonly property alias view: timeline
    color: "transparent"
    clip: true
    onLevelsChanged: meter.push(levels["0"])


    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            Layout.maximumHeight: 34
            Layout.leftMargin: 4
            Layout.rightMargin: 6
            spacing: 0
            ListView {
                id: tabs
                Layout.fillWidth: true
                Layout.fillHeight: true
                orientation: ListView.Horizontal
                clip: true
                /* The timeline of a multicam clip is a tab only while it is open. */
                model: Editor.sequences.filter(s => !s.multicam || s.open)
                delegate: Item {
                    id: tab
                    required property var modelData
                    width: tabRow.implicitWidth + 24
                    height: tabs.height
                    Row {
                        id: tabRow
                        anchors.centerIn: parent
                        spacing: 6
                        FluxIcon { visible: tab.modelData.multicam; anchors.verticalCenter: parent.verticalCenter; name: "multiview"; size: 14; color: Theme.muted }
                        VisionLabel { id: tabName; anchors.verticalCenter: parent.verticalCenter; text: tab.modelData.name; color: tab.modelData.open || tabHover.hovered ? Theme.text : Theme.muted; font.weight: Font.DemiBold }
                        IconToggle { visible: tab.modelData.multicam; anchors.verticalCenter: parent.verticalCenter; name: "close"; size: 12; onClicked: Editor.closeMulticam()
                            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Back to the sequence") }
                    }
                    Rectangle { visible: tab.modelData.open; anchors.bottom: parent.bottom; x: 10; width: parent.width - 20; height: 2; color: Theme.accent }
                    HoverHandler { id: tabHover }
                    TapHandler { onTapped: Editor.openSequence(tab.modelData.id); onDoubleTapped: root.sequenceSettingsRequested() }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            /* Tools */
            Rectangle {
                Layout.preferredWidth: 36
                Layout.fillHeight: true
                color: Theme.window
                Column {
                    x: 3; y: 4
                    spacing: 1
                    Repeater {
                        model: Commands.tools
                        delegate: IconButton {
                            required property var modelData
                            width: 30; height: 28
                            iconName: modelData.icon
                            tip: modelData.text
                            keys: Commands.shown[modelData.id]
                            checked: "tool-" + Editor.tool === modelData.id
                            onClicked: modelData.run()
                        }
                    }
                }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            /* The tracks' heads */
            Rectangle {
                Layout.preferredWidth: 152
                Layout.fillHeight: true
                color: Theme.gutter
                clip: true
                Item {
                    y: timeline.rulerHeight
                    width: parent.width
                    height: parent.height - y
                    clip: true
                    Repeater {
                        model: timeline.rows.length
                        delegate: TrackHeader {
                            required property int index
                            readonly property var row: timeline.rows[index] || ({ id: 0, y: 0, height: 20 })
                            track: Editor.tracks.find(t => t.id === row.id) || ({})
                            y: row.y - timeline.scrollY
                            width: parent.width
                            height: row.height
                            onMenuRequested: { trackMenu.at = -1; trackMenu.track = track; trackMenu.popup() }
                        }
                    }
                }
                Rectangle {
                    width: parent.width; height: timeline.rulerHeight
                    color: Theme.raised
                    TimecodeField {
                        x: 2; height: parent.height
                        text: Editor.positionText
                        frameNow: () => Editor.position
                        onDragStarted: if (Editor.playing) Editor.stop()
                        onScrubbed: (frame) => Editor.seek(frame, true)
                        onTyped: (text) => Editor.goTo(text)
                    }
                }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    TimelineView {
                        id: timeline
                        anchors.fill: parent
                        onMenuRequested: (what, id, x, y) => {
                            if (what === "clip") root.clipMenuRequested()
                            else if (what === "transition") transitionMenu.popup()
                            else if (what === "marker") { markerMenu.marker = id; markerMenu.popup() }
                            else if (what === "ruler") rulerMenu.popup()
                            else if (what === "caption") { captionMenu.caption = id; captionMenu.popup() }
                            else { trackMenu.at = Math.max(0, Math.floor(timeline.origin + x / timeline.zoom)); trackMenu.track = Editor.tracks.find(t => t.id === id) || ({}); trackMenu.popup() }
                        }
                        onClipOpened: (media, kind) => {
                            if (kind === "multicam") Editor.openMulticam(media)
                            else if (kind === "title") Editor.editTitle(media)
                            else Editor.openSource(media)
                        }
                        onCaptionOpened: (id) => root.captionRequested(id)
                        onMarkerOpened: (id) => root.markerRequested(Editor.markers().find(m => m.id === id))
                    }
                    /* Where the razor would cut */
                    Item {
                        y: timeline.rulerHeight
                        width: parent.width; height: parent.height - y
                        clip: true
                        Repeater {
                            model: timeline.razorCuts
                            delegate: Rectangle {
                                required property var modelData
                                x: Math.round(timeline.razorX) - 1
                                y: modelData.y - timeline.scrollY
                                width: 3; height: modelData.height
                                color: "#a0000000"
                                Rectangle { x: 1; width: 1; height: parent.height; color: Theme.bright }
                            }
                        }
                    }
                    /* The playhead */
                    Item {
                        visible: x >= -8 && x <= parent.width
                        x: Math.round(timeline.playheadX)
                        height: parent.height
                        Rectangle { width: 1; height: parent.height; color: Theme.accentBright }
                        Rectangle { x: -5; y: 0; width: 11; height: 12; radius: Theme.r(2); color: Theme.accentBright }
                    }
                    Rectangle {
                        visible: timeline.hint !== ""
                        x: Math.min(parent.width - width - 4, timeline.hintAt.x + 14)
                        y: Math.max(2, timeline.hintAt.y - 30)
                        width: hintText.implicitWidth + 14; height: 22; radius: Theme.r(4)
                        color: Theme.raised; border.color: Theme.borderStrong
                        Text { id: hintText; anchors.centerIn: parent; text: timeline.hint; color: Theme.bright; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                    }
                    ScrollBar {
                        orientation: Qt.Vertical
                        anchors.right: parent.right
                        y: timeline.rulerHeight
                        height: parent.height - y
                        visible: size < 1
                        size: height / Math.max(1, timeline.contentHeight)
                        position: timeline.scrollY / Math.max(1, timeline.contentHeight)
                        onPositionChanged: if (pressed) timeline.scrollY = position * timeline.contentHeight
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 22
                    Layout.leftMargin: 6
                    Layout.rightMargin: 6
                    spacing: 6
                    IconToggle { name: "fit"; size: 13; onClicked: timeline.fit(); ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("See all of it (\\)") }
                    FluxSlider {
                        Layout.preferredWidth: 110
                        from: Math.log(0.01); to: Math.log(40)
                        value: Math.log(timeline.zoom)
                        onMoved: timeline.zoomBy(Math.exp(value) / timeline.zoom)
                    }
                    ScrollBar {
                        id: across
                        orientation: Qt.Horizontal
                        policy: ScrollBar.AlwaysOn
                        Layout.fillWidth: true
                        size: Math.min(1, timeline.width / timeline.zoom / Math.max(1, timeline.span))
                        position: timeline.origin / Math.max(1, timeline.span)
                        onPositionChanged: if (pressed) timeline.origin = position * timeline.span
                    }
                }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            LevelMeter { id: meter; Layout.preferredWidth: 15; Layout.fillHeight: true; Layout.margins: 5 }
        }
    }
    FluxMenu {
        id: trackMenu
        property var track: ({})
        property int at: -1 // the frame under the mouse; below 0 from a track's head
        FluxMenuItem { text: qsTr("Close the gap"); enabled: trackMenu.at >= 0 && !!trackMenu.track.id; onTriggered: Editor.closeGap(trackMenu.track.id, trackMenu.at) }
        FluxMenuItem { text: qsTr("Close all gaps"); onTriggered: Editor.closeGaps() }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Paste"); iconName: "clipboard"; enabled: Editor.canPaste; onTriggered: Editor.paste(false) }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Add a video track"); iconName: "add"; onTriggered: Editor.addTrack(true) }
        FluxMenuItem { text: qsTr("Add an audio track"); iconName: "add"; onTriggered: Editor.addTrack(false) }
        FluxMenuItem { text: qsTr("Rename the track…"); iconName: "rename"; enabled: !!trackMenu.track.id; onTriggered: { const id = trackMenu.track.id; root.nameRequested(qsTr("Rename the track"), trackMenu.track.name, n => Editor.setTrack(id, "name", n)) } }
        FluxMenuItem { text: qsTr("Remove the track"); iconName: "remove"; enabled: !!trackMenu.track.id; onTriggered: Editor.removeTrack(trackMenu.track.id) }
    }
    FluxMenu {
        id: rulerMenu
        FluxMenuItem { text: qsTr("Mark in"); iconName: "mark-in"; onTriggered: Editor.mark("in") }
        FluxMenuItem { text: qsTr("Mark out"); iconName: "mark-out"; onTriggered: Editor.mark("out") }
        FluxMenuItem { text: qsTr("Mark the clip"); onTriggered: Editor.mark("clip") }
        FluxMenuItem { text: qsTr("Clear in and out"); onTriggered: Editor.mark("clear") }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Add a marker"); iconName: "star"; onTriggered: Editor.addMarker() }
        FluxMenuItem { text: qsTr("Remove all markers"); iconName: "remove"; onTriggered: Editor.removeMarker(0) }
    }
    FluxMenu {
        id: captionMenu
        property var caption
        FluxMenuItem { text: qsTr("Edit the caption"); iconName: "edit"; onTriggered: root.captionRequested(captionMenu.caption) }
        Cmd { command: "splitCaption" }
        FluxMenuItem { text: qsTr("Join with the next caption"); iconName: "link"; onTriggered: Editor.joinCaption(captionMenu.caption) }
        FluxMenuItem { text: qsTr("Remove the caption"); iconName: "remove"; onTriggered: Editor.removeCaption(captionMenu.caption) }
    }
    TransitionMenu { id: transitionMenu }
    FluxMenu {
        id: markerMenu
        property var marker
        FluxMenuItem { text: qsTr("Edit the marker…"); iconName: "edit"; onTriggered: root.markerRequested(Editor.markers().find(m => m.id === markerMenu.marker)) }
        FluxMenuItem { text: qsTr("Remove the marker"); iconName: "remove"; onTriggered: Editor.removeMarker(markerMenu.marker) }
    }
}
