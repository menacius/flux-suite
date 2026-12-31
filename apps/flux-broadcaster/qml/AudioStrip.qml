import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQml.Models

/* One mixer channel, the sound of a source: stereo peak meter, fader in dB,
 * mute, monitoring, its settings, name. The meter has a dB scale, the held
 * peak in dB above it and a clip lamp. The scale, the meter and the fader
 * share one range, +12 to -60 dB, at the same heights. A source only in the
 * preview scene is dimmed: it is not in the outputs. The master strip has
 * filters of its own and shows the loudness. */
Item {
    id: strip
    property string channelId
    property string name
    property string kind
    property string icon
    property bool active: true
    property bool global: false
    property int filterCount: 0
    /* The master's loudness, LUFS: {momentary, shortTerm, integrated} */
    property var loudness: ({})
    signal settingsRequested()
    signal loudnessResetRequested()
    property string status
    property real volumeDb: 0
    property bool muted: false
    property var level: [-90, -90]   /* dBFS, left and right */
    property bool master: false
    /* Audio monitoring: off, only (monitor only), both (monitor and output). */
    property string monitor: "off"
    property bool monitorFeedback: false
    /* The monitoring devices [{id, name}] and the ids this one plays on. */
    property var monitors: []
    property var monitorOn: []
    signal monitorDeviceToggled(string monitor, bool on)
    /* Both sides the same; and -100 (left) to 100 (right). */
    property bool mono: false
    /* The sound itself has one channel; either way the meter has one bar. */
    property bool monoSound: false
    readonly property bool oneBar: mono || monoSound
    property real pan: 0
    signal monoClicked()
    signal panMoved(real pan)
    signal volumeMoved(real db)
    signal monitorChosen(string mode)
    /* The master strip: monitoring the master mix and the preview. */
    property bool masterMonitor: false
    property bool previewMonitor: false
    signal masterMonitorClicked()
    signal previewMonitorClicked()
    signal muteClicked()
    signal removeRequested()
    /* Kept out of the filtered mixer; marked when everything is shown. */
    property bool mixerHidden: false
    signal hiddenToggled()
    /* Peaked since the last click on the readout; the mixer keeps it. */
    property bool clipped: false
    /* The highest it went since then, dBFS. */
    property real clippedDb: 0
    signal clipDetected(real db)
    signal clipReset()

    implicitWidth: 66

    readonly property real floorDb: -60
    readonly property real topDb: 12
    function fraction(db) { return Math.max(0, Math.min(1, (db - floorDb) / (topDb - floorDb))) }
    /* Where a level's colour starts in the meter's gradient, from the top. */
    function stop(db) { return 1 - fraction(db) }
    /* The scale and the meter end where the middle of the fader's handle
     * does, so a level and the fader at the same dB are side by side. */
    readonly property real travelInset: fader.handleHeight / 2
    /* At or above this the signal counts as peaking. */
    readonly property real clipDb: -0.5
    readonly property int holdMs: 1500
    /* The highest level of each side in the last holdMs. */
    property var held: [-90, -90]
    property var heldAt: [0, 0]
    readonly property real heldDb: Math.max(held[0], held[1])
    function dbText(db) {
        const tenths = Math.round(db * 10) / 10
        return db <= floorDb ? "-∞" : tenths === 0 ? "0.0" : (tenths > 0 ? "+" : "") + tenths.toFixed(1)
    }
    function zoneColor(db) { return db >= -3 ? "#e5484d" : db >= -12 ? Theme.warning : Theme.success }
    onLevelChanged: {
        const now = Date.now()
        const next = held.slice(), at = heldAt.slice()
        for (let i = 0; i < 2; ++i) {
            const db = oneBar ? Math.max(level[0], level[1]) : level[i] !== undefined ? level[i] : -90
            if (db >= next[i] || now - at[i] > holdMs) {
                next[i] = db
                at[i] = now
            }
        }
        heldAt = at
        if (next[0] !== held[0] || next[1] !== held[1])
            held = next
        const top = Math.max(level[0], level[1])
        if (top >= clipDb)
            clipDetected(top)
    }
    function lufs(value) { return value === undefined || value < -69 ? "–" : Number(value).toFixed(1) }
    function iconFor(kind) {
        if (strip.icon !== "" && kind !== "master")
            return strip.icon
        return kind === "desktop" ? "audio-desktop" : kind === "tone" ? "audio-tone" : kind === "titles" ? "source-title" : kind === "master" ? "output" : "audio-input"
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4
        opacity: (strip.active || strip.master) && !strip.mixerHidden ? 1 : 0.55

        /* The held peak, dBFS; once it has peaked, red and the highest it
         * went, until cleared. */
        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: 44
            implicitHeight: peakText.implicitHeight + 2
            radius: Theme.r(2)
            color: strip.clipped ? "#e5484d" : Theme.input
            border.color: strip.clipped ? "#e5484d" : Theme.border
            Text {
                id: peakText
                anchors.centerIn: parent
                text: strip.dbText(strip.clipped ? strip.clippedDb : strip.heldDb)
                color: strip.clipped ? "white" : strip.heldDb <= strip.floorDb ? Theme.muted : strip.zoneColor(strip.heldDb)
                font.family: Theme.monoFamily
                font.pixelSize: Theme.tinyFontSize
                font.bold: strip.clipped
            }
            TapHandler { onTapped: strip.clipReset() }
            HoverHandler { id: peakHover }
            ToolTip.visible: peakHover.hovered
            ToolTip.delay: 500
            ToolTip.text: strip.clipped ? qsTr("Peaked (at or above %1 dBFS): click to clear").arg(strip.clipDb) : qsTr("Peak level, dBFS")
        }

        RowLayout {
            Layout.fillHeight: true
            Layout.alignment: Qt.AlignHCenter
            spacing: 4

            /* dB scale; a label too close to the one above is left out. */
            Item {
                id: dbScale
                Layout.fillHeight: true
                implicitWidth: 15
                Layout.rightMargin: -2
                readonly property real travel: height - 2 * strip.travelInset
                Repeater {
                    model: [12, 6, 0, -6, -12, -18, -24, -36, -48, -60]
                    delegate: Text {
                        required property int modelData
                        required property int index
                        anchors.right: parent.right
                        y: Math.max(0, Math.min(dbScale.height - height, strip.travelInset + strip.stop(modelData) * dbScale.travel - height / 2))
                        /* Every label from 6 dB apart, else every other. */
                        visible: dbScale.travel * 6 / (strip.topDb - strip.floorDb) >= height - 1 || index % 2 === 0
                        text: modelData > 0 ? "+" + modelData : modelData
                        color: modelData === 0 ? Theme.text : Theme.muted
                        font.family: Theme.monoFamily
                        font.pixelSize: Math.max(7, Theme.tinyFontSize - 2)
                    }
                }
            }

            /* Meter */
            Row {
                Layout.fillHeight: true
                Layout.topMargin: strip.travelInset
                Layout.bottomMargin: strip.travelInset
                spacing: 2
                /* A mono channel has one bar, as wide as the two. */
                Repeater {
                    model: strip.oneBar ? 1 : 2
                    delegate: Rectangle {
                        required property int index
                        width: strip.oneBar ? 14 : 6
                        height: parent.height
                        radius: Theme.r(2)
                        color: Theme.input
                        border.color: strip.clipped ? "#e5484d" : Theme.border
                        readonly property real heldHere: strip.oneBar ? strip.heldDb : strip.held[index]
                        /* The held peak, a line that stays a moment. */
                        Rectangle {
                            visible: parent.heldHere > strip.floorDb
                            width: parent.width
                            height: 2
                            z: 1
                            y: Math.min(parent.height - height, (1 - strip.fraction(parent.heldHere)) * parent.height)
                            color: strip.zoneColor(parent.heldHere)
                        }
                        /* The bar is a window onto a full-height gradient, so
                         * colours sit at fixed levels: green to -12 dB, yellow
                         * to -3 dB, red above. */
                        Item {
                            id: bar
                            anchors.bottom: parent.bottom
                            width: parent.width
                            /* A clipped item of zero height gives the GPU an
                             * empty scissor rectangle: hide it instead. */
                            visible: height >= 1
                            clip: true
                            property real target: strip.fraction(strip.oneBar ? Math.max(strip.level[0], strip.level[1])
                                                          : strip.level[index] !== undefined ? strip.level[index] : -90)
                            height: parent.height * target
                            Behavior on height { NumberAnimation { duration: 90 } }
                            opacity: strip.muted ? 0.35 : 1
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: bar.parent.height
                                radius: Theme.r(2)
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: "#e5484d" }
                                    GradientStop { position: strip.stop(-3) - 0.001; color: "#e5484d" }
                                    GradientStop { position: strip.stop(-3); color: Theme.warning }
                                    GradientStop { position: strip.stop(-12) - 0.001; color: Theme.warning }
                                    GradientStop { position: strip.stop(-12); color: Theme.success }
                                    GradientStop { position: 1.0; color: Theme.success }
                                }
                            }
                        }
                    }
                }
            }

            Slider {
                id: fader
                Layout.fillHeight: true
                implicitWidth: 18
                topPadding: 0
                bottomPadding: 0
                readonly property real handleHeight: 9
                orientation: Qt.Vertical
                from: strip.floorDb
                to: strip.topDb
                stepSize: 0.5
                value: strip.volumeDb
                onMoved: strip.volumeMoved(value)
                /* The strip is not rebuilt while the volume changes (see
                 * OutputController::setChannelVolume): the fader and the
                 * number under it show the fader's own value, and a reset
                 * moves it too. */
                function reset() {
                    value = 0
                    strip.volumeMoved(0)
                }
                background: Rectangle {
                    x: (fader.width - width) / 2
                    width: 3
                    height: fader.availableHeight
                    y: fader.topPadding
                    radius: Theme.r(1.5)
                    color: Theme.border
                    /* 0 dB mark */
                    Rectangle {
                        width: 9; height: 1
                        x: -3
                        y: strip.travelInset + strip.stop(0) * (parent.height - 2 * strip.travelInset)
                        color: Theme.muted
                    }
                }
                handle: Rectangle {
                    x: (fader.width - width) / 2
                    y: fader.topPadding + fader.visualPosition * (fader.availableHeight - height)
                    width: 16; height: fader.handleHeight; radius: Theme.r(2)
                    color: fader.pressed ? Theme.handlePressed : Theme.handle; Relief {}
                    border.color: Theme.handleBorder
                }
                /* Double-click: back to 0 dB. */
                TapHandler { acceptedButtons: Qt.LeftButton; onDoubleTapped: fader.reset() }
            }
        }

        Text {
            Layout.alignment: Qt.AlignHCenter
            text: strip.muted ? qsTr("Muted") : (fader.value > 0 ? "+" : "") + Number(fader.value).toFixed(1) + " dB"
            color: strip.muted ? Theme.live : Theme.muted
            font.family: Theme.monoFamily
            font.pixelSize: Theme.tinyFontSize
        }
        /* Pan: drag; double-click for the centre. */
        Slider {
            id: panSlider
            visible: !strip.master
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: 48
            implicitHeight: 12
            padding: 0
            from: -100
            to: 100
            stepSize: 1
            value: strip.pan
            /* The centre holds a little, as on a desk. */
            readonly property real shown: Math.abs(value) < 6 ? 0 : Math.round(value)
            onMoved: strip.panMoved(shown)
            /* The strip is not rebuilt while the pan changes (see
             * OutputController::setChannelPan): the control shows its own
             * value, and a reset moves it too. */
            function centre() {
                value = 0
                strip.panMoved(0)
            }
            background: Rectangle {
                y: (panSlider.height - height) / 2
                width: panSlider.width
                height: 3
                radius: Theme.r(1.5)
                color: Theme.border
                Rectangle { x: parent.width / 2; y: -2; width: 1; height: 7; color: Theme.muted }
            }
            handle: Rectangle {
                x: panSlider.visualPosition * (panSlider.width - width)
                y: (panSlider.height - height) / 2
                width: 6; height: 10; radius: Theme.r(2)
                color: panSlider.shown !== 0 ? Theme.accentText : Theme.handle
                border.color: Theme.handleBorder
            }
            TapHandler { acceptedButtons: Qt.LeftButton; onDoubleTapped: panSlider.centre() }
            ToolTip.visible: panSlider.hovered || panSlider.pressed
            ToolTip.delay: panSlider.pressed ? 0 : 500
            ToolTip.text: (panSlider.shown === 0 ? qsTr("Pan: centre")
                          : panSlider.shown < 0 ? qsTr("Pan: %1% left").arg(-panSlider.shown) : qsTr("Pan: %1% right").arg(panSlider.shown))
                          + (strip.oneBar ? " · " + qsTr("mono") : "")
        }
        Row {
            Layout.alignment: Qt.AlignHCenter
            visible: !strip.master
            spacing: 0
            IconToggle {
                name: strip.muted ? "volume-muted" : "volume"
                on: !strip.muted
                size: 14
                onClicked: strip.muteClicked()
            }
            /* Monitoring: lit when on; click for the modes. */
            IconToggle {
                name: "settings"
                on: strip.filterCount > 0
                size: 14
                onClicked: strip.settingsRequested()
                ToolTip.visible: settingsHover.hovered
                ToolTip.text: strip.filterCount > 0 ? qsTr("Audio settings and filters (%1)").arg(strip.filterCount) : qsTr("Audio settings and filters")
                ToolTip.delay: 500
                HoverHandler { id: settingsHover }
            }
            IconToggle {
                id: monitorToggle
                name: "headphones"
                on: strip.monitor !== "off" && !strip.monitorFeedback
                size: 14
                onClicked: monitorMenu.popup(monitorToggle, 0, monitorToggle.height)
                ToolTip.visible: monitorHover.hovered
                ToolTip.text: strip.monitor === "only" ? qsTr("Monitor only (not in the outputs)")
                            : strip.monitor === "both" ? qsTr("Monitor and output") : qsTr("Not monitored")
                ToolTip.delay: 500
                HoverHandler { id: monitorHover }
            }
        }
        /* Loudness (EBU R 128): short-term and integrated; click resets. */
        Column {
            Layout.alignment: Qt.AlignHCenter
            visible: strip.master
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "S " + strip.lufs(strip.loudness.shortTerm)
                color: Theme.text
                font.family: Theme.monoFamily
                font.pixelSize: Theme.tinyFontSize
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "I " + strip.lufs(strip.loudness.integrated)
                color: Theme.accentText
                font.family: Theme.monoFamily
                font.pixelSize: Theme.tinyFontSize
            }
            TapHandler { onTapped: strip.loudnessResetRequested() }
            HoverHandler { id: loudnessHover }
            ToolTip.visible: loudnessHover.hovered
            ToolTip.delay: 500
            ToolTip.text: qsTr("Loudness, LUFS\nMomentary %1 · short-term %2 · integrated %3\nClick to measure the integrated loudness again.")
                          .arg(strip.lufs(strip.loudness.momentary)).arg(strip.lufs(strip.loudness.shortTerm)).arg(strip.lufs(strip.loudness.integrated))
        }
        Row {
            Layout.alignment: Qt.AlignHCenter
            visible: strip.master
            spacing: 0
            IconToggle {
                name: "settings"
                on: strip.filterCount > 0
                size: 14
                onClicked: strip.settingsRequested()
                ToolTip.visible: masterFiltersHover.hovered
                ToolTip.text: strip.filterCount > 0 ? qsTr("Master filters (%1)").arg(strip.filterCount) : qsTr("Master filters")
                ToolTip.delay: 500
                HoverHandler { id: masterFiltersHover }
            }
            IconToggle {
                name: "headphones"
                on: strip.masterMonitor
                size: 14
                onClicked: strip.masterMonitorClicked()
                ToolTip.visible: masterHover.hovered
                ToolTip.text: strip.masterMonitor ? qsTr("Monitoring the master: click to stop")
                                                  : qsTr("Monitor the master (every channel, as the outputs hear them)")
                ToolTip.delay: 500
                HoverHandler { id: masterHover }
            }
            IconToggle {
                name: "studio-mode"
                on: strip.previewMonitor
                size: 14
                onClicked: strip.previewMonitorClicked()
                ToolTip.visible: previewHover.hovered
                ToolTip.text: strip.previewMonitor ? qsTr("Monitoring the preview: click to stop")
                                                   : qsTr("Monitor the preview (the sound of the preview scene, studio mode)")
                ToolTip.delay: 500
                HoverHandler { id: previewHover }
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: strip.width
            spacing: 3
            FluxIcon { name: strip.iconFor(strip.master ? "master" : strip.kind); size: 12; color: Theme.muted }
            Text {
                text: strip.name
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.tinyFontSize + 1
                elide: Text.ElideRight
                Layout.maximumWidth: strip.width - 15
            }
        }
    }

    /* Status, settings and (global sound) remove on right click. */
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        hoverEnabled: true
        onClicked: strip.master ? masterMenu.popup() : menu.popup()
        ToolTip.visible: !strip.master && containsMouse && (strip.mixerHidden || !strip.active || (strip.status !== "" && strip.status !== "Capturing" && strip.status !== "Test tone"))
        ToolTip.text: strip.mixerHidden ? qsTr("Hidden in the mixer (still heard)") : !strip.active ? qsTr("In the preview only: not in the outputs") + (strip.status !== "" ? "\n" + strip.status : "") : strip.status
    }
    FluxMenu {
        id: menu
        FluxMenuItem { iconName: "settings"; text: qsTr("Audio settings and filters…"); onTriggered: strip.settingsRequested() }
        FluxMenuItem { iconName: "audio-input"; text: qsTr("Mono"); checkable: true; checked: strip.mono; onTriggered: strip.monoClicked() }
        FluxMenuItem { iconName: "center-h"; text: qsTr("Pan to the centre"); enabled: panSlider.shown !== 0; onTriggered: panSlider.centre() }
        FluxMenuItem { iconName: "visible"; text: qsTr("Hide in the mixer"); checkable: true; checked: strip.mixerHidden; onTriggered: strip.hiddenToggled() }
        FluxMenuItem { visible: strip.global; height: visible ? implicitHeight : 0; iconName: "remove"; text: qsTr("Remove %1").arg(strip.name); onTriggered: strip.removeRequested() }
    }
    FluxMenu {
        id: masterMenu
        FluxMenuItem { iconName: "settings"; text: qsTr("Master filters…"); onTriggered: strip.settingsRequested() }
    }
    FluxMenu {
        id: monitorMenu
        FluxMenuItem { iconName: "volume-muted"; text: qsTr("Monitor off"); checkable: true; checked: strip.monitor === "off"; onTriggered: strip.monitorChosen("off") }
        FluxMenuItem { iconName: "headphones"; text: qsTr("Monitor only (mute output)"); checkable: true; checked: strip.monitor === "only"; onTriggered: strip.monitorChosen("only") }
        FluxMenuItem { iconName: "volume"; text: qsTr("Monitor and output"); checkable: true; checked: strip.monitor === "both"; onTriggered: strip.monitorChosen("both") }
        /* Which devices, when there are several. */
        FluxMenuSeparator { visible: strip.monitors.length > 1; height: visible ? implicitHeight : 0 }
        Instantiator {
            model: strip.monitors.length > 1 ? strip.monitors : []
            delegate: FluxMenuItem {
                required property var modelData
                iconName: "audio-desktop"; text: qsTr("On %1").arg(modelData.name)
                checkable: true
                checked: strip.monitorOn.indexOf(modelData.id) >= 0
                enabled: strip.monitor !== "off"
                onTriggered: strip.monitorDeviceToggled(modelData.id, checked)
            }
            onObjectAdded: (index, object) => monitorMenu.addItem(object)
            onObjectRemoved: (index, object) => monitorMenu.removeItem(object)
        }
    }
}
