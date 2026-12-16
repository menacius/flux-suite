import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The main window: scenes and sources (EngineController), monitors, the
 * audio mixer and the outputs (OutputController). */
ApplicationWindow {
    id: window
    width: 1600
    height: 900
    minimumWidth: 1100
    minimumHeight: 640
    visible: false   /* main.cpp hands Qt the engine's device, then shows it */
    color: Theme.gutter
    title: "Flux Broadcaster " + fluxVersion + " — Development Version " + fluxDevelopmentVersion

    readonly property var stats: EngineController.stats
    readonly property bool anyLive: OutputController.streaming || OutputController.recording

    /* Redraw the monitors every display frame; the engine runs at its own
     * rate and the monitors show its newest frame. */
    FrameAnimation {
        running: true
        onTriggered: {
            programMonitor.refresh()
            if (EngineController.studioMode)
                previewMonitor.refresh()
        }
    }

    Shortcut { sequence: "Space"; enabled: EngineController.studioMode; onActivated: EngineController.fade() }
    Shortcut { sequence: "Return"; enabled: EngineController.studioMode; onActivated: EngineController.cut() }

    property string toastMessage
    Connections {
        target: EngineController
        function onLastErrorChanged() { window.toastMessage = EngineController.lastError; toast.show() }
        /* A title's sound needs the mixer's "Flux Motion titles" channel. */
        function onTitleSourceAdded() { OutputController.ensureTitlesChannel() }
    }
    Component.onCompleted: if (EngineController.hasTitleSources()) OutputController.ensureTitlesChannel()
    Connections {
        target: OutputController
        function onLastErrorChanged() { window.toastMessage = OutputController.lastError; toast.show() }
    }

    OutputSettingsPopup { id: outputSettings }
    AddAudioPopup { id: addAudio; x: 300; y: 560 }

    function apiName(api) {
        switch (api) {
        case GraphicsInfo.Direct3D12: return "Direct3D 12"
        case GraphicsInfo.Direct3D11: return "Direct3D 11"
        case GraphicsInfo.Vulkan: return "Vulkan"
        case GraphicsInfo.OpenGL: return "OpenGL"
        case GraphicsInfo.Software: return "Software"
        default: return "Unknown"
        }
    }
    function ms(value) { return value !== undefined ? Number(value).toFixed(2) + " ms" : "—" }
    function encodesSummary() {
        const list = OutputController.encodes
        if (list.length === 0)
            return ""
        let worst = 0
        for (let i = 0; i < list.length; ++i)
            worst = Math.max(worst, list[i].encodeMs || 0)
        return qsTr("%n encode(s)", "", list.length) + " · " + window.ms(worst)
    }

    /* Top bar */
    header: Rectangle {
        height: 52
        color: Theme.window
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 10

            Rectangle {
                width: 28; height: 28; radius: 7
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Theme.accent }
                    GradientStop { position: 1; color: "#7838f5" }
                }
                FluxIcon { anchors.centerIn: parent; name: "stream"; size: 18; color: Theme.bright }
            }
            Column {
                Text { text: "Flux Broadcaster"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.Bold }
                Text { text: qsTr("Scene collection saved automatically"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            }
            Item { Layout.fillWidth: true }

            FluxButton {
                text: qsTr("Studio mode")
                iconName: "studio-mode"
                checkable: true
                checked: EngineController.studioMode
                onToggled: EngineController.studioMode = checked
            }
            Rectangle { width: 1; height: 24; color: Theme.border }
            FluxButton {
                text: OutputController.recording ? qsTr("Stop recording") : qsTr("Record")
                iconName: "record"
                tone: OutputController.recording ? Theme.liveDim : Theme.button
                textColor: OutputController.recording ? Theme.bright : Theme.text
                ToolTip.visible: hovered; ToolTip.text: qsTr("Starts or stops every recording output")
                onClicked: OutputController.toggleKind("record")
            }
            FluxButton {
                text: OutputController.live ? qsTr("End") + "  " + OutputController.liveTime : qsTr("Go Live")
                iconName: "stream"
                tone: OutputController.live ? Theme.live : Theme.accent
                toneHover: OutputController.live ? Theme.liveHover : Theme.accentHover
                textColor: Theme.bright
                ToolTip.visible: hovered; ToolTip.text: qsTr("Starts or stops every output marked for Go Live")
                onClicked: OutputController.toggleLive()
            }
        }
    }

    /* Workspace */
    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        /* Left: scenes and sources */
        ColumnLayout {
            Layout.preferredWidth: 270
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: 8

            Panel {
                title: qsTr("Scenes")
                Layout.fillWidth: true
                Layout.preferredHeight: 260
                actions: [
                    FluxButton { iconName: "remove"; compact: true; tone: "transparent"; enabled: EngineController.scenes.length > 1
                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Remove scene")
                                 onClicked: EngineController.removeScene(EngineController.editIndex) },
                    FluxButton { iconName: "add"; compact: true; tone: "transparent"
                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Add scene")
                                 onClicked: EngineController.addScene() }
                ]
                ListView {
                    anchors.fill: parent
                    anchors.margins: 4
                    model: EngineController.scenes
                    spacing: 2
                    clip: true
                    delegate: SelectableRow {
                        id: sceneRow
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        iconName: "scene"
                        label: modelData.name
                        detail: modelData.layerCount
                        selected: index === EngineController.editIndex
                        live: index === EngineController.programIndex
                        onClicked: EngineController.activateScene(index)

                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onDoubleTapped: { rename.text = sceneRow.modelData.name; rename.visible = true; rename.forceActiveFocus(); rename.selectAll() }
                        }
                        TextField {
                            id: rename
                            visible: false
                            anchors.fill: parent
                            anchors.leftMargin: 30
                            color: Theme.bright
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            background: Rectangle { color: Theme.input; radius: 4; border.color: Theme.accent }
                            onEditingFinished: { EngineController.renameScene(sceneRow.index, text); visible = false }
                            Keys.onEscapePressed: visible = false
                        }
                    }
                }
            }
            Panel {
                title: qsTr("Sources")
                Layout.fillWidth: true
                Layout.fillHeight: true
                actions: [
                    FluxButton { iconName: "move-up"; compact: true; tone: "transparent"; enabled: EngineController.selectedLayer > 0
                                 onClicked: EngineController.moveLayer(EngineController.selectedLayer, -1) },
                    FluxButton { iconName: "move-down"; compact: true; tone: "transparent"
                                 enabled: EngineController.selectedLayer >= 0 && EngineController.selectedLayer < EngineController.layers.length - 1
                                 onClicked: EngineController.moveLayer(EngineController.selectedLayer, 1) },
                    FluxButton { iconName: "remove"; compact: true; tone: "transparent"; enabled: EngineController.selectedLayer >= 0
                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Remove source")
                                 onClicked: EngineController.removeLayer(EngineController.selectedLayer) },
                    FluxButton { iconName: "add"; compact: true; tone: "transparent"
                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Add source")
                                 onClicked: addSource.open() }
                ]
                AddSourcePopup {
                    id: addSource
                    x: parent.width - width - 4
                    y: 4
                }
                /* On a further canvas: whether this scene has a layout of its own there. */
                Rectangle {
                    id: layoutBanner
                    visible: EngineController.layout !== "main"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 4
                    height: visible ? layoutColumn.implicitHeight + 16 : 0
                    radius: 6
                    color: Theme.selection
                    Column {
                        id: layoutColumn
                        x: 8; y: 8
                        width: parent.width - 16
                        spacing: 6
                        Text {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: EngineController.layout === "follows"
                                  ? qsTr("This canvas shows the main layout, scaled to fill it. New sources go to the main layout.")
                                  : qsTr("This scene has its own layout on this canvas.")
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        FluxButton {
                            text: EngineController.layout === "follows" ? qsTr("Customise for this canvas") : qsTr("Follow the main layout")
                            compact: true
                            onClicked: EngineController.layout === "follows" ? EngineController.customizeLayout() : EngineController.followMainLayout()
                        }
                    }
                }
                ListView {
                    anchors.fill: parent
                    anchors.margins: 4
                    anchors.topMargin: layoutBanner.visible ? layoutBanner.height + 8 : 4
                    enabled: EngineController.layout !== "follows"
                    opacity: enabled ? 1 : 0.55
                    model: EngineController.layers
                    spacing: 2
                    clip: true
                    delegate: SelectableRow {
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        height: 42
                        iconName: modelData.icon
                        label: modelData.name
                        selected: index === EngineController.selectedLayer
                        opacity: modelData.visible ? 1 : 0.5
                        onClicked: EngineController.selectedLayer = index
                        trailing: [
                            IconToggle { name: "visible"; on: modelData.visible; onClicked: EngineController.setLayerVisible(index, !modelData.visible) },
                            IconToggle { name: "lock"; on: modelData.locked; onClicked: EngineController.setLayerLocked(index, !modelData.locked) }
                        ]
                        Text {
                            x: 34
                            y: 25
                            text: modelData.status
                            color: Theme.muted
                            font.family: Theme.fontFamily
                            font.pixelSize: 10
                        }
                    }
                }
                Text {
                    visible: EngineController.layers.length === 0
                    anchors.centerIn: parent
                    text: qsTr("No sources. Add one with +")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
        }

        /* Centre: monitors above, audio and outputs below */
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.window
                radius: Theme.radius
                border.color: Theme.border

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                /* Canvases: the monitors show and the Sources list edits the chosen one. */
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: EngineController.canvases
                        delegate: Rectangle {
                            id: canvasTab
                            required property int index
                            required property var modelData
                            readonly property bool current: index === EngineController.viewCanvasIndex
                            height: 26
                            width: tabRow.implicitWidth + 20
                            radius: 13
                            color: current ? Theme.selection : tabMouse.containsMouse ? Theme.hover : "transparent"
                            border.color: current ? Theme.accent : Theme.border
                            Row {
                                id: tabRow
                                anchors.centerIn: parent
                                spacing: 6
                                FluxIcon { name: canvasTab.modelData.width >= canvasTab.modelData.height ? "canvas-main" : "canvas-vertical"; size: 14; color: canvasTab.current ? Theme.accentText : Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: canvasTab.modelData.name; color: canvasTab.current ? Theme.bright : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.DemiBold; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: canvasTab.modelData.label; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                            }
                            MouseArea {
                                id: tabMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: (mouse) => {
                                    if (mouse.button === Qt.RightButton && canvasTab.index > 0)
                                        canvasMenu.popupFor(canvasTab.index)
                                    else
                                        EngineController.viewCanvas(canvasTab.index)
                                }
                            }
                        }
                    }
                    FluxButton {
                        visible: EngineController.canvases.length < 2
                        text: qsTr("Vertical canvas")
                        iconName: "add"
                        compact: true
                        tone: "transparent"
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Adds a 1080×1920 canvas for Shorts, Reels and TikTok, from the same scenes")
                        onClicked: EngineController.addCanvas("vertical")
                    }
                    Item { Layout.fillWidth: true }
                    Popup {
                        id: canvasMenu
                        property int canvasIndex: -1
                        function popupFor(i) { canvasIndex = i; x = 0; y = 30; open() }
                        padding: 4
                        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
                        contentItem: SelectableRow {
                            width: 200
                            iconName: "remove"
                            label: qsTr("Remove canvas")
                            onClicked: { EngineController.removeCanvas(canvasMenu.canvasIndex); canvasMenu.close() }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    Monitor {
                        id: previewMonitor
                        visible: EngineController.studioMode
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        label: qsTr("Preview")
                        output: VideoMonitorItem.Preview
                    }
                    ColumnLayout {
                        visible: EngineController.studioMode
                        Layout.fillWidth: false
                        Layout.preferredWidth: 104
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 8
                        FluxButton { text: qsTr("Cut"); Layout.fillWidth: true; onClicked: EngineController.cut()
                                     ToolTip.visible: hovered; ToolTip.text: qsTr("Cut to preview (Enter)") }
                        FluxButton { text: qsTr("Fade"); iconName: "transition"; Layout.fillWidth: true
                                     tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright
                                     enabled: !EngineController.transitioning
                                     onClicked: EngineController.fade()
                                     ToolTip.visible: hovered; ToolTip.text: qsTr("Fade to preview (Space)") }
                        NumberField {
                            Layout.fillWidth: true
                            label: ""
                            suffix: "ms"
                            value: EngineController.transitionMs
                            onCommitted: (v) => EngineController.transitionMs = v
                        }
                    }
                    Monitor {
                        id: programMonitor
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        label: qsTr("Program")
                        onAir: window.anyLive
                        output: VideoMonitorItem.Program
                    }
                }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false
                Layout.preferredHeight: 262
                Layout.maximumHeight: 262
                spacing: 8

                Panel {
                    title: qsTr("Audio mixer")
                    Layout.preferredWidth: Math.max(220, (OutputController.channels.length + 1) * 66 + 30)
                    Layout.maximumWidth: 560
                    Layout.fillHeight: true
                    actions: FluxButton {
                        iconName: "add"; compact: true; tone: "transparent"
                        onClicked: addAudio.open()
                    }
                    Flickable {
                        anchors.fill: parent
                        anchors.margins: 10
                        contentWidth: mixerRow.implicitWidth
                        clip: true
                        Row {
                            id: mixerRow
                            height: parent.height
                            spacing: 4
                            Repeater {
                                model: OutputController.channels
                                delegate: AudioStrip {
                                    required property var modelData
                                    height: mixerRow.height
                                    channelId: modelData.id
                                    name: modelData.name
                                    kind: modelData.kind
                                    volumeDb: modelData.volumeDb
                                    muted: modelData.muted
                                    status: OutputController.channelStatus[modelData.id] || ""
                                    level: OutputController.levels[modelData.id] || [-90, -90]
                                    onVolumeMoved: (db) => OutputController.setChannelVolume(channelId, db)
                                    onMuteClicked: OutputController.setChannelMuted(channelId, !muted)
                                    onRemoveRequested: OutputController.removeAudioChannel(channelId)
                                }
                            }
                            Rectangle { width: 1; height: parent.height; color: Theme.border }
                            AudioStrip {
                                height: mixerRow.height
                                master: true
                                name: qsTr("Master")
                                level: OutputController.levels["master"] || [-90, -90]
                            }
                        }
                    }
                }
                /* Flux Motion titles: take a cue to program, play it out. */
                Panel {
                    title: qsTr("Titles")
                    visible: EngineController.titleCues.length > 0
                    Layout.preferredWidth: 270
                    Layout.fillHeight: true
                    ListView {
                        anchors.fill: parent
                        anchors.margins: 6
                        model: EngineController.titleCues
                        spacing: 4
                        clip: true
                        delegate: Rectangle {
                            id: cueRow
                            required property var modelData
                            readonly property var rows: modelData.rows || []
                            width: ListView.view.width
                            height: 50 + (rows.length > 0 ? Math.min(rows.length, 6) * 28 + 6 : 0)
                            radius: 4
                            color: modelData.active ? Qt.rgba(0.85, 0.2, 0.25, 0.18) : Theme.raised
                            border.color: modelData.active ? Theme.live : Theme.border
                            RowLayout {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                height: 50
                                anchors.leftMargin: 10
                                anchors.rightMargin: 6
                                spacing: 6
                                Rectangle {
                                    width: 8; height: 8; radius: 4
                                    color: cueRow.modelData.active ? Theme.live : cueRow.modelData.pending ? Theme.accent : Theme.border
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: cueRow.modelData.name
                                        color: Theme.bright
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSize
                                    }
                                    Text {
                                        text: cueRow.modelData.inProgram ? cueRow.modelData.status
                                                                         : qsTr("Not in the program scene")
                                        color: Theme.muted
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.smallFontSize
                                    }
                                }
                                FluxButton {
                                    iconName: "cue"; compact: true
                                    tone: cueRow.modelData.active ? Theme.button : Theme.accent
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Cue to program")
                                    onClicked: EngineController.cueTitle(cueRow.modelData.source)
                                }
                                FluxButton {
                                    iconName: "uncue"; compact: true; tone: "transparent"
                                    enabled: cueRow.modelData.active
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Uncue")
                                    onClicked: EngineController.uncueTitle(cueRow.modelData.source)
                                }
                            }
                            /* The title's cue rows: take any one to program. */
                            ListView {
                                visible: cueRow.rows.length > 0
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.margins: 4
                                anchors.leftMargin: 6
                                height: Math.min(cueRow.rows.length, 6) * 28
                                clip: true
                                model: cueRow.rows
                                ScrollBar.vertical: ScrollBar { policy: cueRow.rows.length > 6 ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }
                                delegate: Rectangle {
                                    id: rowItem
                                    required property string modelData
                                    required property int index
                                    readonly property bool onAir: cueRow.modelData.active && cueRow.modelData.row === index
                                    width: ListView.view.width - (cueRow.rows.length > 6 ? 10 : 0)
                                    height: 26
                                    radius: 3
                                    color: onAir ? Qt.rgba(0.85, 0.2, 0.25, 0.28) : rowHover.hovered ? Theme.hover : "transparent"
                                    HoverHandler { id: rowHover }
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 6
                                        anchors.rightMargin: 2
                                        spacing: 6
                                        Text {
                                            text: rowItem.index + 1
                                            color: rowItem.onAir ? Theme.live : Theme.muted
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.smallFontSize
                                            horizontalAlignment: Text.AlignRight
                                            Layout.preferredWidth: 18
                                        }
                                        Text {
                                            text: rowItem.modelData.length ? rowItem.modelData : qsTr("(empty)")
                                            color: rowItem.onAir ? Theme.bright : Theme.text
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.smallFontSize
                                        }
                                        FluxButton {
                                            iconName: "cue"; compact: true
                                            tone: rowItem.onAir ? Theme.button : "transparent"
                                            ToolTip.visible: hovered; ToolTip.text: qsTr("Cue this row to program")
                                            onClicked: EngineController.cueTitleRow(cueRow.modelData.source, rowItem.index)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                Panel {
                    id: outputsPanel
                    title: qsTr("Outputs")
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    actions: FluxButton {
                        iconName: "add"; compact: true; tone: "transparent"
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Add output")
                        onClicked: addOutputMenu.open()
                    }
                    Popup {
                        id: addOutputMenu
                        x: outputsPanel.width - width - 8
                        y: 4
                        padding: 4
                        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 6 }
                        contentItem: Column {
                            width: 220
                            Repeater {
                                model: [
                                    { kind: "stream", icon: "stream", label: qsTr("Stream") },
                                    { kind: "record", icon: "record", label: qsTr("Recording") },
                                    { kind: "replay", icon: "replay", label: qsTr("Replay buffer") }
                                ]
                                delegate: SelectableRow {
                                    required property var modelData
                                    width: 220
                                    iconName: modelData.icon
                                    label: modelData.label
                                    onClicked: {
                                        addOutputMenu.close()
                                        outputSettings.edit(OutputController.addOutput(modelData.kind))
                                    }
                                }
                            }
                        }
                    }
                    Flickable {
                        anchors.fill: parent
                        anchors.margins: 10
                        contentHeight: outputFlow.implicitHeight
                        clip: true
                        Flow {
                            id: outputFlow
                            width: parent.width
                            spacing: 8
                            Repeater {
                                model: OutputController.outputs
                                delegate: OutputCard {
                                    required property var modelData
                                    output: modelData
                                    info: OutputController.status[modelData.id] || ({})
                                    onToggled: OutputController.toggleOutput(modelData.id)
                                    onSettingsRequested: outputSettings.edit(modelData.id)
                                    onSaveRequested: OutputController.saveReplay(modelData.id)
                                }
                            }
                        }
                    }
                }
            }
        }

        /* Right: properties and performance */
        ColumnLayout {
            Layout.preferredWidth: 310
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: 8

            Panel {
                id: propertiesPanel
                title: qsTr("Properties")
                Layout.fillWidth: true
                Layout.fillHeight: true
                readonly property var current: EngineController.layer
                readonly property bool hasLayer: current.name !== undefined
                readonly property bool editable: hasLayer && !current.locked

                Text {
                    visible: !propertiesPanel.hasLayer
                    anchors.centerIn: parent
                    text: qsTr("Select a source to edit it")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                Flickable {
                    visible: propertiesPanel.hasLayer
                    anchors.fill: parent
                    contentHeight: props.implicitHeight + 28
                    clip: true
                    Column {
                        id: props
                        readonly property var current: propertiesPanel.current
                        readonly property bool editable: propertiesPanel.editable
                        x: 14
                        y: 14
                        width: parent.width - 28
                        spacing: 8

                        Text { text: props.current.name || ""; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.DemiBold; width: parent.width; elide: Text.ElideRight }
                        Text { text: (props.current.kind || "") + " · " + (props.current.status || ""); color: Theme.accentText; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; width: parent.width; elide: Text.ElideRight }
                        Text { visible: props.current.locked === true; text: qsTr("Locked: unlock it in Sources to edit"); color: Theme.warning; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }

                        Item { width: 1; height: 4 }
                        Text { text: qsTr("Transform"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold; font.capitalization: Font.AllUppercase }
                        NumberField { width: parent.width; label: qsTr("X"); suffix: "px"; value: props.current.x || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("x", v) }
                        NumberField { width: parent.width; label: qsTr("Y"); suffix: "px"; value: props.current.y || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("y", v) }
                        NumberField { width: parent.width; label: qsTr("Width"); suffix: "px"; value: props.current.width || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("width", v) }
                        NumberField { width: parent.width; label: qsTr("Height"); suffix: "px"; value: props.current.height || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("height", v) }
                        NumberField { width: parent.width; label: qsTr("Rotation"); suffix: "°"; value: props.current.rotation || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("rotation", v) }
                        NumberField { width: parent.width; label: qsTr("Opacity"); suffix: "%"; value: props.current.opacity || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("opacity", v) }
                        FluxButton {
                            text: props.current.fit ? qsTr("Fitted to canvas") : qsTr("Fit to canvas")
                            iconName: "fit"
                            compact: true
                            enabled: props.editable && !props.current.fit
                            onClicked: EngineController.fitLayer()
                        }

                        Item { width: 1; height: 4 }
                        Text { text: qsTr("Crop"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold; font.capitalization: Font.AllUppercase }
                        NumberField { width: parent.width; label: qsTr("Left"); suffix: "px"; value: props.current.cropLeft || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropLeft", v) }
                        NumberField { width: parent.width; label: qsTr("Top"); suffix: "px"; value: props.current.cropTop || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropTop", v) }
                        NumberField { width: parent.width; label: qsTr("Right"); suffix: "px"; value: props.current.cropRight || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropRight", v) }
                        NumberField { width: parent.width; label: qsTr("Bottom"); suffix: "px"; value: props.current.cropBottom || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropBottom", v) }

                        /* Cameras: extra delay to line one up with the others and with the sound. */
                        Item { width: 1; height: 4; visible: props.current.live === true }
                        Text { visible: props.current.live === true; text: qsTr("Sync"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold; font.capitalization: Font.AllUppercase }
                        FluxButton {
                            visible: props.current.title === true
                            text: qsTr("Edit in Flux Motion")
                            iconName: "edit"
                            compact: true
                            onClicked: EngineController.editTitle(props.current.source)
                        }
                        NumberField { visible: props.current.live === true; width: parent.width; label: qsTr("Delay"); suffix: "ms"; value: props.current.syncOffsetMs || 0; onCommitted: (v) => EngineController.setSyncOffset(v) }
                    }
                }
            }
            Panel {
                title: qsTr("Performance")
                Layout.fillWidth: true
                Layout.preferredHeight: 318
                Column {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 5
                    Text { text: GpuStatus.adapterName; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 13; font.weight: Font.DemiBold; width: parent.width; elide: Text.ElideRight }
                    Flow {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: GpuStatus.capabilities
                            delegate: Rectangle {
                                required property string modelData
                                height: 20; width: chip.implicitWidth + 14; radius: 10
                                color: Theme.selection
                                Text { id: chip; anchors.centerIn: parent; text: modelData; color: Theme.accentText; font.family: Theme.fontFamily; font.pixelSize: 10; font.weight: Font.DemiBold }
                            }
                        }
                    }
                    Item { width: 1; height: 4 }
                    Repeater {
                        model: [
                            [qsTr("Engine"), Number(window.stats.fps || 0).toFixed(1) + " fps"],
                            [qsTr("Engine GPU / frame"), window.ms(window.stats.gpuMs)],
                            [qsTr("Engine CPU / frame"), window.ms(window.stats.cpuMs)],
                            [qsTr("Render passes"), (window.stats.executedPasses || 0) + " / " + (window.stats.passes || 0)],
                            [qsTr("Late frames"), String(window.stats.lateFrames || 0)],
                            [qsTr("Interface GPU / frame"), window.ms(programMonitor.gpuFrameMs)],
                            [qsTr("Shared D3D12 device"), programMonitor.sharedDevice ? qsTr("Yes") : qsTr("No")]
                        ]
                        delegate: RowLayout {
                            required property var modelData
                            width: parent.width
                            Text { text: modelData[0]; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; Layout.fillWidth: true }
                            Text { text: modelData[1]; color: Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                        }
                    }
                    RowLayout {
                        visible: OutputController.encodes.length === 0
                        width: parent.width
                        Text { text: qsTr("Encoders"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; Layout.fillWidth: true }
                        Text { text: qsTr("Idle"); color: Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                    }
                    /* One row per running encode: what it carries and what it costs. */
                    Repeater {
                        model: OutputController.encodes
                        delegate: RowLayout {
                            required property var modelData
                            width: parent.width
                            ToolTip.visible: encodeHover.hovered
                            ToolTip.text: modelData.label + "\n" + modelData.feedLabel + "\n" + modelData.outputs
                            HoverHandler { id: encodeHover }
                            Text { text: qsTr("Encode %1").arg(modelData.letter) + " · " + modelData.feedLabel; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; Layout.fillWidth: true; elide: Text.ElideRight }
                            Text { text: window.ms(modelData.encodeMs) + (modelData.skipped > 0 ? " · " + qsTr("%1 skipped").arg(modelData.skipped) : ""); color: modelData.skipped > 0 ? Theme.warning : Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                        }
                    }
                }
            }
        }
    }

    /* Error toast */
    Rectangle {
        id: toast
        visible: opacity > 0
        opacity: 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        width: Math.min(toastText.implicitWidth + 32, parent.width - 80)
        height: toastText.implicitHeight + 18
        radius: Theme.radius
        color: Theme.liveDim
        border.color: Theme.live
        function show() { opacity = 1; toastTimer.restart() }
        Text { id: toastText; anchors.centerIn: parent; width: parent.width - 32; wrapMode: Text.WordWrap; text: window.toastMessage; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Timer { id: toastTimer; interval: 6000; onTriggered: toast.opacity = 0 }
    }

    /* Status bar */
    footer: Rectangle {
        height: 26
        color: Theme.window
        Rectangle { width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 16
            Text { text: window.apiName(programMonitor.GraphicsInfo.api); color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold }
            Text { text: GpuStatus.adapterName; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            Text { text: Number(window.stats.fps || 0).toFixed(0) + " fps · GPU " + window.ms(window.stats.gpuMs); color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
            Text {
                visible: OutputController.encodes.length > 0
                text: window.encodesSummary()
                color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize
            }
            Text {
                visible: !OutputController.encoderAvailable
                text: OutputController.encoderProblem
                color: Theme.warning; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize
            }
            Item { Layout.fillWidth: true }
            Text { text: "Development Version " + fluxDevelopmentVersion; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
        }
    }
}
