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

    /* Hotkeys. Each one is also a command in the palette (paletteCommands
     * lists the same key), so the palette is where they are found. */
    readonly property var hotkeys: dockManager.hotkeys
    readonly property bool shortcutsOn: !hotkeysDialog.visible
    Shortcut { sequence: window.hotkeys.settings || ""; enabled: window.shortcutsOn; onActivated: settingsDialog.open() }
    Shortcut { sequence: window.hotkeys.fullScreen || ""; enabled: window.shortcutsOn; onActivated: window.toggleFullScreen() }

    /* Full screen: the window covers the whole screen, without the taskbar.
     * Leaving it goes back to how the window was (maximised or not). */
    readonly property bool fullScreen: window.visibility === Window.FullScreen
    property int visibilityBeforeFullScreen: Window.Windowed
    function toggleFullScreen() {
        if (fullScreen) {
            window.visibility = visibilityBeforeFullScreen
        } else {
            visibilityBeforeFullScreen = window.visibility === Window.Maximized ? Window.Maximized : Window.Windowed
            window.visibility = Window.FullScreen
        }
    }
    Shortcut { sequence: window.hotkeys.palette; enabled: window.shortcutsOn; onActivated: commandPalette.open() }
    readonly property string transitionLabel: (EngineController.transitionKinds.find(k => k.id === EngineController.transitionKind) || {}).label || ""
    Shortcut { sequence: window.hotkeys.fade; enabled: window.shortcutsOn && EngineController.studioMode; onActivated: EngineController.transition() }
    Shortcut { sequence: window.hotkeys.cut; enabled: window.shortcutsOn && EngineController.studioMode; onActivated: EngineController.cut() }
    Shortcut { sequence: window.hotkeys.studio; enabled: window.shortcutsOn; onActivated: EngineController.studioMode = !EngineController.studioMode }
    Shortcut { sequence: window.hotkeys.live; enabled: window.shortcutsOn; onActivated: OutputController.toggleLive() }
    Shortcut { sequence: window.hotkeys.record; enabled: window.shortcutsOn; onActivated: OutputController.toggleKind("record") }
    Shortcut { sequence: window.hotkeys.replay; enabled: window.shortcutsOn; onActivated: window.saveReplays() }
    Shortcut { sequence: window.hotkeys.addSource; enabled: window.shortcutsOn; onActivated: addSource.open() }
    Shortcut { sequence: window.hotkeys.addScene; enabled: window.shortcutsOn; onActivated: EngineController.addScene() }
    /* Ctrl+1 to Ctrl+9: the first nine scenes (to preview in studio mode). */
    Instantiator {
        model: Math.min(9, EngineController.scenes.length)
        delegate: Shortcut {
            required property int index
            sequence: window.hotkeys["scene" + (index + 1)] || ""
            enabled: window.shortcutsOn
            onActivated: EngineController.activateScene(index)
        }
    }

    function saveReplays() {
        const outputs = OutputController.outputs
        for (let i = 0; i < outputs.length; ++i) {
            const info = OutputController.status[outputs[i].id] || {}
            if (outputs[i].kind === "replay" && (info.state || "off") !== "off")
                OutputController.saveReplay(outputs[i].id)
        }
    }

    /* Everything the palette offers, built when it opens. */
    function paletteCommands() {
        const list = []
        const add = (group, icon, label, run, shortcut, enabled) =>
            list.push({ group: group, icon: icon, label: label, run: run,
                        shortcut: shortcut || "", enabled: enabled !== false })
        const studio = EngineController.studioMode
        const general = qsTr("Broadcast")
        add(general, "stream", OutputController.live ? qsTr("End the broadcast") : qsTr("Go live"),
            () => OutputController.toggleLive(), hotkeys.live)
        add(general, "record", OutputController.recording ? qsTr("Stop recording") : qsTr("Start recording"),
            () => OutputController.toggleKind("record"), hotkeys.record)
        add(general, "replay", qsTr("Save replay buffers"), () => window.saveReplays(), hotkeys.replay)
        add(general, "remove", qsTr("Stop every output"), () => OutputController.stopAll(), "", OutputController.live
            || OutputController.recording)
        add(general, "studio-mode", studio ? qsTr("Leave studio mode") : qsTr("Enter studio mode"),
            () => EngineController.studioMode = !studio, hotkeys.studio)
        add(general, "transition", qsTr("Transition to program (%1)").arg(transitionLabel), () => EngineController.transition(), studio ? hotkeys.fade : "", studio)
        add(general, "transition", qsTr("Cut to program"), () => EngineController.cut(), studio ? hotkeys.cut : "", studio)
        add(general, "transition", EngineController.swapScenes ? qsTr("Keep the preview after a transition") : qsTr("Swap preview and program after a transition"),
            () => EngineController.swapScenes = !EngineController.swapScenes, "", studio)
        for (const kind of EngineController.transitionKinds)
            add(general, "transition", qsTr("Use transition: %1").arg(kind.label), () => EngineController.transitionKind = kind.id, "",
                studio && kind.id !== EngineController.transitionKind)

        const scenes = EngineController.scenes
        const sceneGroup = qsTr("Scene")
        for (let i = 0; i < scenes.length; ++i) {
            const index = i
            add(sceneGroup, "scene", (studio ? qsTr("Preview %1") : qsTr("Switch to %1")).arg(scenes[i].name),
                () => EngineController.activateScene(index), i < 9 ? (hotkeys["scene" + (i + 1)] || "") : "")
        }
        add(sceneGroup, "add", qsTr("Add scene"), () => EngineController.addScene(), hotkeys.addScene)
        add(qsTr("Source"), "add", qsTr("Add source"), () => addSource.open(), hotkeys.addSource)
        add(qsTr("Source"), "fit", qsTr("Fit the selected source to the canvas"), () => EngineController.fitLayer(), "",
            EngineController.selectedLayer >= 0)
        add(qsTr("Audio"), "add", qsTr("Add audio input"), () => addSource.open())

        const canvases = EngineController.canvases
        for (let i = 0; i < canvases.length; ++i) {
            const index = i
            add(qsTr("Canvas"), i === 0 ? "canvas-main" : "canvas-vertical",
                qsTr("Show the %1 canvas").arg(canvases[i].name || canvases[i].label || (i + 1)),
                () => EngineController.viewCanvas(index), "", i !== EngineController.viewCanvasIndex)
        }

        const outputs = OutputController.outputs
        const outputGroup = qsTr("Output")
        for (let i = 0; i < outputs.length; ++i) {
            const o = outputs[i]
            const running = ((OutputController.status[o.id] || {}).state || "off") !== "off"
            const icon = o.kind === "replay" ? "replay" : o.kind === "record" ? "record" : "stream"
            add(outputGroup, icon, (running ? qsTr("Stop %1") : qsTr("Start %1")).arg(o.name),
                () => OutputController.toggleOutput(o.id))
            add(outputGroup, "settings", qsTr("Settings of %1").arg(o.name), () => outputSettings.edit(o.id))
        }
        for (const kind of [["stream", qsTr("Add stream output")], ["record", qsTr("Add recording output")],
                            ["replay", qsTr("Add replay buffer")]]) {
            const k = kind[0]
            add(outputGroup, "add", kind[1], () => outputSettings.edit(OutputController.addOutput(k)))
        }

        const titles = EngineController.titleCues
        const titleGroup = qsTr("Title")
        for (let i = 0; i < titles.length; ++i) {
            const t = titles[i]
            add(titleGroup, "cue", qsTr("Cue %1").arg(t.name), () => EngineController.cueTitle(t.source))
            const rows = t.rows || []
            for (let r = 0; r < rows.length; ++r) {
                const row = r
                add(titleGroup, "cue", qsTr("Cue %1, row %2: %3").arg(t.name).arg(r + 1).arg(rows[r]),
                    () => EngineController.cueTitleRow(t.source, row))
            }
            add(titleGroup, "uncue", qsTr("Uncue %1").arg(t.name), () => EngineController.uncueTitle(t.source), "",
                t.active)
            add(titleGroup, "edit", qsTr("Edit %1 in Flux Motion").arg(t.name), () => EngineController.editTitle(t.source))
        }
        add(titleGroup, "refresh", qsTr("Reload titles from Flux Motion"), () => EngineController.refreshMotionTitles())

        const layoutGroup = qsTr("Layout")
        for (const id of Object.keys(dockManager.dockNames)) {
            const hidden = dockManager.isHidden(id)
            const name = dockManager.dockNames[id]
            add(layoutGroup, "layout", (hidden ? qsTr("Show the %1 dock") : qsTr("Hide the %1 dock")).arg(name),
                () => dockManager.setHidden(id, !hidden))
            for (const area of [["left", qsTr("Move the %1 dock to the left")], ["right", qsTr("Move the %1 dock to the right")],
                                ["bottom", qsTr("Move the %1 dock to the bottom")]])
                if (dockManager.areaOf(id) !== area[0])
                    add(layoutGroup, "layout", area[1].arg(name), () => dockManager.moveDock(id, area[0], 9999))
        }
        for (const name of dockManager.profileNames)
            add(layoutGroup, "layout", qsTr("Use the layout %1").arg(name), () => dockManager.applyProfile(name))
        add(layoutGroup, "refresh", qsTr("Reset to the default layout"), () => dockManager.resetLayout())
        add(layoutGroup, "keyboard", qsTr("Hotkeys…"), () => hotkeysDialog.open())
        add(layoutGroup, "settings", qsTr("Settings…"), () => settingsDialog.open(), hotkeys.settings)
        add(layoutGroup, fullScreen ? "minimize" : "maximize", fullScreen ? qsTr("Leave full screen") : qsTr("Full screen"),
            () => window.toggleFullScreen(), hotkeys.fullScreen)
        return list
    }
    CommandPalette { id: commandPalette; provider: window.paletteCommands }

    property string toastMessage
    Connections {
        target: EngineController
        function onLastErrorChanged() { window.toastMessage = EngineController.lastError; toast.show() }
    }
    Connections {
        target: OutputController
        function onLastErrorChanged() { window.toastMessage = OutputController.lastError; toast.show() }
    }
    Connections {
        target: Workspace
        function onError(message) { window.toastMessage = message; toast.show() }
    }
    WorkspaceMenu { id: workspaceMenu }

    OutputSettingsPopup { id: outputSettings }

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

            Image {
                source: "qrc:/flux-broadcaster-icon.svg"
                sourceSize: Qt.size(28, 28)
                width: 28; height: 28
            }
            Column {
                Text { text: "Flux Broadcaster"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.Bold }
                /* The scene collection and the profile in use: each opens its menu. */
                Row {
                    spacing: 2
                    Repeater {
                        model: [
                            { kind: "collection", icon: "folders", tip: qsTr("Scene collection (saved automatically)") },
                            { kind: "profile", icon: "user-circle", tip: qsTr("Profile: outputs and audio") }
                        ]
                        delegate: Rectangle {
                            id: workspaceChip
                            required property var modelData
                            width: chipRow.implicitWidth + 10
                            height: 18
                            radius: 4
                            color: chipHover.hovered ? Theme.hover : "transparent"
                            HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: {
                                    workspaceMenu.kind = workspaceChip.modelData.kind
                                    const p = workspaceChip.mapToItem(workspaceMenu.parent, 0, workspaceChip.height + 4)
                                    workspaceMenu.x = p.x
                                    workspaceMenu.y = p.y
                                    workspaceMenu.open()
                                }
                            }
                            ToolTip.visible: chipHover.hovered
                            ToolTip.text: modelData.tip
                            ToolTip.delay: 500
                            Row {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: 4
                                FluxIcon { name: workspaceChip.modelData.icon; size: 12; color: Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                                Text {
                                    text: (workspaceChip.modelData.kind === "collection" ? Workspace.collection : Workspace.profile) + "  ▾"
                                    color: Theme.muted
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }

            /* Opens the command palette; shows its hotkey. */
            Rectangle {
                Layout.preferredWidth: 260
                Layout.preferredHeight: 30
                radius: Theme.radius
                color: paletteHover.hovered ? Theme.hover : Theme.input
                border.color: Theme.border
                HoverHandler { id: paletteHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: commandPalette.open() }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 6
                    spacing: 8
                    FluxIcon { name: "search"; size: 15; color: Theme.muted }
                    Text {
                        text: qsTr("Commands")
                        color: Theme.muted
                        Layout.fillWidth: true
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                    }
                    Rectangle {
                        width: hint.implicitWidth + 10; height: 20; radius: 4
                        color: Theme.raised; border.color: Theme.borderStrong
                        Text {
                            id: hint
                            anchors.centerIn: parent
                            text: window.hotkeys.palette
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }

            FluxButton {
                iconName: window.fullScreen ? "minimize" : "maximize"
                compact: true
                ToolTip.visible: hovered
                ToolTip.text: (window.fullScreen ? qsTr("Leave full screen") : qsTr("Full screen"))
                              + (window.hotkeys.fullScreen ? " (" + window.hotkeys.fullScreen + ")" : "")
                onClicked: window.toggleFullScreen()
            }
            FluxButton {
                iconName: "settings"
                compact: true
                ToolTip.visible: hovered; ToolTip.text: qsTr("Settings") + (window.hotkeys.settings ? " (" + window.hotkeys.settings + ")" : "")
                onClicked: settingsDialog.open()
            }
            FluxButton {
                id: layoutButton
                text: qsTr("Layout")
                iconName: "layout"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Docks, saved layouts and hotkeys")
                onClicked: {
                    const p = layoutButton.mapToItem(layoutMenu.parent, 0, layoutButton.height + 4)
                    layoutMenu.x = Math.min(p.x, layoutMenu.parent.width - layoutMenu.width - 8)
                    layoutMenu.y = p.y
                    layoutMenu.open()
                }
            }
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

    /* Workspace: dock areas left, right and below the monitors. The docks
     * live in dockHolder; DockManager puts them in the areas. */
    SplitView {
        id: workspace
        anchors.fill: parent
        anchors.margins: 8
        orientation: Qt.Horizontal
        handle: Item {
            implicitWidth: 8
            Rectangle {
                anchors.centerIn: parent
                width: 3; height: 48; radius: 1.5
                color: SplitHandle.pressed ? Theme.accent : Theme.borderStrong
                visible: SplitHandle.hovered || SplitHandle.pressed
            }
        }
        onResizingChanged: if (!resizing) dockManager.sizesChanged()

        DockArea {
            id: leftArea
            orientation: Qt.Vertical
            SplitView.minimumWidth: 200
            onResizingChanged: if (!resizing) dockManager.sizesChanged()
        }

        /* Centre: monitors above, the bottom area below; the boundary drags. */
        SplitView {
            id: centreSplit
            SplitView.fillWidth: true
            SplitView.minimumWidth: 400
            orientation: Qt.Vertical
            handle: Item {
                implicitHeight: 8
                Rectangle {
                    anchors.centerIn: parent
                    width: 48
                    height: 3
                    radius: 1.5
                    color: SplitHandle.pressed ? Theme.accent : Theme.borderStrong
                    visible: SplitHandle.hovered || SplitHandle.pressed
                }
            }
            onResizingChanged: if (!resizing) dockManager.sizesChanged()

            Rectangle {
                SplitView.fillHeight: true
                SplitView.minimumHeight: 240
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
                        sceneName: (EngineController.scenes[EngineController.previewIndex] || {}).name || ""
                        output: VideoMonitorItem.Preview
                        onProjectorRequested: projectorManager.choose("preview", 0)
                    }
                    ColumnLayout {
                        visible: EngineController.studioMode
                        Layout.fillWidth: false
                        Layout.preferredWidth: 132
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 8
                        FluxSwitch {
                            id: swapSwitch
                            text: qsTr("Swap")
                            checked: EngineController.swapScenes
                            onToggled: (on) => EngineController.swapScenes = on
                            HoverHandler { id: swapHover }
                            ToolTip.visible: swapHover.hovered
                            ToolTip.delay: 500
                            ToolTip.text: checked ? qsTr("After the transition, the scene that left the program goes to the preview")
                                                  : qsTr("The preview keeps its scene after the transition")
                        }
                        FluxButton { text: qsTr("Cut"); Layout.fillWidth: true; onClicked: EngineController.cut()
                                     ToolTip.visible: hovered; ToolTip.text: qsTr("Cut to preview (%1)").arg(window.hotkeys.cut || "–") }
                        FluxButton { text: qsTr("Transition"); iconName: "transition"; Layout.fillWidth: true
                                     tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright
                                     enabled: !EngineController.transitioning
                                     onClicked: EngineController.transition()
                                     ToolTip.visible: hovered; ToolTip.text: qsTr("%1 to preview (%2)").arg(window.transitionLabel).arg(window.hotkeys.fade || "–") }
                        FormChoice {
                            Layout.fillWidth: true
                            model: EngineController.transitionKinds
                            textRole: "label"
                            valueRole: "id"
                            popup.width: 150
                            currentIndex: EngineController.transitionKinds.findIndex(k => k.id === EngineController.transitionKind)
                            onActivated: (i) => EngineController.transitionKind = EngineController.transitionKinds[i].id
                            ToolTip.visible: hovered && !popup.visible
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("What the transition does; the sound follows it")
                        }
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
                        sceneName: (EngineController.scenes[EngineController.programIndex] || {}).name || ""
                        onAir: window.anyLive
                        output: VideoMonitorItem.Program
                        onProjectorRequested: projectorManager.choose("program", 0)
                    }
                }
                }
            }

            DockArea {
                id: bottomArea
                orientation: Qt.Horizontal
                SplitView.minimumHeight: 150
                onResizingChanged: if (!resizing) dockManager.sizesChanged()
            }
        }

        DockArea {
            id: rightArea
            orientation: Qt.Vertical
            SplitView.minimumWidth: 220
            onResizingChanged: if (!resizing) dockManager.sizesChanged()
        }
    }

    /* The docks, created once; shown in the areas above. */
    Item {
        id: dockHolder
        visible: false

        ScenesDock {
            onProjectorRequested: (sceneId) => projectorManager.choose("scene", sceneId)
            id: scenesDock
            dockId: "scenes"
            title: qsTr("Scenes")
            manager: dockManager
        }
        Panel {
            id: sourcesDock
            dockId: "sources"
            title: qsTr("Sources")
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
                onAdded: if (EngineController.layers.length > 0) sourceSettings.edit(EngineController.layers[Math.max(0, EngineController.selectedLayer)].source)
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
                    height: 46
                    iconName: modelData.icon
                    label: modelData.name
                    subtitle: modelData.status || ""
                    selected: index === EngineController.selectedLayer
                    opacity: modelData.visible ? 1 : 0.5
                    onClicked: EngineController.selectedLayer = index
                    onDoubleClicked: sourceSettings.edit(modelData.source)
                    trailing: [
                        IconToggle { name: "settings"; ToolTip.visible: settingsHover.hovered; ToolTip.text: qsTr("Source settings")
                                     HoverHandler { id: settingsHover }
                                     onClicked: { EngineController.selectedLayer = index; sourceSettings.edit(modelData.source) } },
                        IconToggle { name: "visible"; on: modelData.visible; onClicked: EngineController.setLayerVisible(index, !modelData.visible) },
                        IconToggle { name: "lock"; on: modelData.locked; onClicked: EngineController.setLayerLocked(index, !modelData.locked) }
                    ]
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
        Panel {
            id: propertiesPanel
            dockId: "properties"
            title: qsTr("Properties")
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

                    /* The source on its own, live. */
                    Rectangle {
                        width: parent.width
                        height: Math.min(220, width / Math.max(0.3, sourcePreview.aspect))
                        color: "#000000"
                        radius: 4
                        border.color: Theme.border
                        SourcePreviewItem {
                            id: sourcePreview
                            anchors.fill: parent
                            anchors.margins: 1
                            source: propertiesPanel.hasLayer ? (props.current.source || 0) : 0
                        }
                        Text {
                            visible: !sourcePreview.hasPicture
                            anchors.centerIn: parent
                            width: parent.width - 20
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            text: props.current.status || ""
                            color: Theme.muted
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                    }
                    Text { text: props.current.name || ""; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.DemiBold; width: parent.width; elide: Text.ElideRight }
                    Text { text: (props.current.kind || "") + " · " + (props.current.status || ""); color: Theme.accentText; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; width: parent.width; elide: Text.ElideRight }
                    Flow {
                        width: parent.width
                        spacing: 6
                        FluxButton { text: qsTr("Settings…"); iconName: "settings"; compact: true
                                     onClicked: sourceSettings.edit(props.current.source) }
                        FluxButton { text: qsTr("Filters…"); iconName: "filter"; compact: true
                                     onClicked: sourceSettings.edit(props.current.source, "filters") }
                        FluxButton {
                            visible: props.current.device === true
                            text: props.current.running ? qsTr("Stop") : qsTr("Start")
                            iconName: props.current.running ? "remove" : "check"
                            compact: true
                            onClicked: EngineController.setSourceRunning(props.current.source, !props.current.running)
                        }
                    }
                    Text { visible: props.current.locked === true; text: qsTr("Locked: unlock it in Sources to edit"); color: Theme.warning; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }

                    Text { text: qsTr("Position and size"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    GridLayout {
                        width: parent.width
                        columns: 2
                        columnSpacing: 10
                        rowSpacing: 6
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("X"); suffix: "px"; value: props.current.x || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("x", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("Y"); suffix: "px"; value: props.current.y || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("y", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("W"); suffix: "px"; value: props.current.width || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("width", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("H"); suffix: "px"; value: props.current.height || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("height", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("Rot"); suffix: "°"; value: props.current.rotation || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("rotation", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("Op"); suffix: "%"; value: props.current.opacity || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("opacity", v) }
                    }
                    FluxButton {
                        text: props.current.fit ? qsTr("Fitted to canvas") : qsTr("Fit to canvas")
                        iconName: "fit"
                        compact: true
                        enabled: props.editable && !props.current.fit
                        onClicked: EngineController.fitLayer()
                    }
                    Text { text: qsTr("Crop"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    GridLayout {
                        width: parent.width
                        columns: 2
                        columnSpacing: 10
                        rowSpacing: 6
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("L"); suffix: "px"; value: props.current.cropLeft || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropLeft", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("R"); suffix: "px"; value: props.current.cropRight || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropRight", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("T"); suffix: "px"; value: props.current.cropTop || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropTop", v) }
                        NumberField { compact: true; Layout.fillWidth: true; Layout.preferredWidth: 1; label: qsTr("B"); suffix: "px"; value: props.current.cropBottom || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("cropBottom", v) }
                    }
                    Text { text: qsTr("Scaling"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    /* Bilinear, or FSR 1 where the layer is drawn larger than its source. */
                    Row {
                        spacing: 4
                        Repeater {
                            model: [{ value: "bilinear", label: qsTr("Bilinear") }, { value: "fsr", label: qsTr("FSR 1") }]
                            delegate: FluxButton {
                                required property var modelData
                                readonly property bool picked: (props.current.scaling || "bilinear") === modelData.value
                                text: modelData.label
                                compact: true
                                enabled: props.editable
                                tone: picked ? Theme.selection : Theme.button
                                textColor: picked ? Theme.bright : Theme.text
                                ToolTip.visible: hovered && modelData.value === "fsr"
                                ToolTip.text: qsTr("AMD FSR 1: sharper edges where the source is drawn larger than it is. Costs a little GPU.")
                                onClicked: EngineController.setLayerProperty("scaling", modelData.value === "fsr" ? 1 : 0)
                            }
                        }
                    }
                    NumberField { visible: props.current.scaling === "fsr"; width: parent.width; label: qsTr("Sharpness"); suffix: "%"; value: props.current.sharpness || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("sharpness", v) }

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
            id: performanceDock
            dockId: "performance"
            title: qsTr("Performance")
            PerformanceView {
                anchors.fill: parent
                interfaceGpuMs: programMonitor.gpuFrameMs
                sharedDevice: programMonitor.sharedDevice
            }
        }
        CamerasMasksDock {
            id: camerasDock
            dockId: "masks"
        }
        Panel {
            id: mixerDock
            dockId: "mixer"
            title: qsTr("Audio mixer")
            actions: [
                FluxButton {
                    iconName: "headphones"; compact: true; tone: "transparent"
                    textColor: OutputController.monitorStatus === "" ? Theme.text
                             : OutputController.monitorStatus === "Monitoring" ? Theme.accent : Theme.warning
                    ToolTip.visible: hovered && !monitorPopup.visible
                    ToolTip.text: OutputController.monitorStatus === "" ? qsTr("Audio monitoring")
                                : qsTr("Audio monitoring: %1").arg(OutputController.monitorStatus)
                    onClicked: monitorPopup.visible ? monitorPopup.close() : monitorPopup.open()
                }
            ]
            MonitorPopup {
                id: monitorPopup
                x: mixerDock.width - width - 4
                y: 4
            }
            /* The sources' channels scroll; the master stays on the right. */
            Flickable {
                anchors.left: parent.left
                anchors.right: masterStrip.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: 10
                contentWidth: mixerRow.implicitWidth
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded; height: 4 }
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
                            icon: modelData.icon || ""
                            active: modelData.active
                            global: modelData.global
                            filterCount: modelData.filterCount || 0
                            onSettingsRequested: sourceSettings.edit(modelData.source, "audio")
                            volumeDb: modelData.volumeDb
                            muted: modelData.muted
                            status: OutputController.channelStatus[modelData.id] || ""
                            level: OutputController.levels[modelData.id] || [-90, -90]
                            onVolumeMoved: (db) => OutputController.setChannelVolume(channelId, db)
                            onMuteClicked: OutputController.setChannelMuted(channelId, !muted)
                            onRemoveRequested: EngineController.removeGlobalAudio(modelData.source)
                            monitor: modelData.monitor || "off"
                            monitorFeedback: !!modelData.monitorFeedback
                            onMonitorChosen: (mode) => OutputController.setChannelMonitor(channelId, mode)
                            mono: !!modelData.mono
                            monoSound: !!OutputController.monoSounds[modelData.id]
                            pan: modelData.pan || 0
                            onMonoClicked: OutputController.setChannelMono(channelId, !mono)
                            onPanMoved: (p) => OutputController.setChannelPan(channelId, p)
                        }
                    }
                }
            }
            Rectangle {
                anchors.right: masterStrip.left
                anchors.rightMargin: 6
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: 10
                width: 1
                color: Theme.border
            }
            AudioStrip {
                id: masterStrip
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: 10
                master: true
                name: qsTr("Master")
                level: OutputController.levels["master"] || [-90, -90]
                loudness: OutputController.loudness
                onLoudnessResetRequested: OutputController.resetLoudness()
                masterMonitor: OutputController.monitorMaster
                previewMonitor: OutputController.monitorPreview
                onMasterMonitorClicked: OutputController.monitorMaster = !OutputController.monitorMaster
                onPreviewMonitorClicked: OutputController.monitorPreview = !OutputController.monitorPreview
            }
        }
        /* The Graphics dock keeps the id "titles" of saved layouts. */
        GraphicsDock {
            id: titlesDock
            dockId: "titles"
            manager: dockManager
        }
        Panel {
            id: outputsPanel
            dockId: "outputs"
            title: qsTr("Outputs")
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
                Column {
                    id: outputFlow
                    width: parent.width
                    spacing: 4
                    Repeater {
                        model: OutputController.outputs
                        delegate: OutputCard {
                            required property var modelData
                            width: outputFlow.width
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

    DockManager {
        id: dockManager
        docks: ({ scenes: scenesDock, sources: sourcesDock, properties: propertiesPanel,
                  performance: performanceDock, mixer: mixerDock, titles: titlesDock, outputs: outputsPanel, masks: camerasDock })
        areas: ({ left: leftArea, right: rightArea, bottom: bottomArea })
        centre: centreSplit
        workspace: workspace
        holder: dockHolder
    }
    DockMenu { id: dockMenu; manager: dockManager }
    ProjectorManager { id: projectorManager }
    LayoutMenu { id: layoutMenu; manager: dockManager; onHotkeysRequested: hotkeysDialog.open() }
    HotkeysDialog { id: hotkeysDialog; manager: dockManager }
    SourceSettingsWindow { id: sourceSettings }
    SettingsDialog {
        id: settingsDialog
        onHotkeysRequested: hotkeysDialog.open()
        onResetLayoutRequested: dockManager.resetLayout()
        onSourceSettingsRequested: (source) => sourceSettings.edit(source, "audio")
    }
    Component.onCompleted: {
        for (const id in dockManager.docks) {
            const dock = dockManager.docks[id]
            dock.menuRequested.connect(anchor => dockMenu.openFor(id, anchor))
            dock.dragMoved.connect(p => dockManager.dragMoved(id, p))
            dock.dragFinished.connect(p => dockManager.dragFinished(id, p))
        }
        dockManager.load()
    }
    /* Closing stops every output: ask first, if the settings say so. */
    property bool closeConfirmed: false
    onClosing: (close) => {
        if (!closeConfirmed && AppSettings.values.confirmExit === true && OutputController.anyActive()) {
            close.accepted = false
            exitConfirm.open()
            return
        }
        dockManager.capture(); dockManager.store()
        projectorManager.shutdown()
        /* Their windows go only later: they would keep the program running. */
        Qt.quit()
    }
    Popup {
        id: exitConfirm
        modal: true
        anchors.centerIn: Overlay.overlay
        width: 380
        padding: 18
        background: Rectangle { color: Theme.window; border.color: Theme.borderStrong; radius: 8 }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                text: qsTr("Close Flux Broadcaster?")
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Outputs are running. Closing stops every stream, recording and replay buffer.")
                color: Theme.text
                wrapMode: Text.WordWrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            RowLayout {
                spacing: 8
                Item { Layout.fillWidth: true }
                FluxButton { text: qsTr("Keep running"); compact: true; onClicked: exitConfirm.close() }
                FluxButton {
                    text: qsTr("Stop and close")
                    compact: true
                    tone: Theme.live
                    toneHover: Theme.liveHover
                    textColor: Theme.bright
                    onClicked: { exitConfirm.close(); window.closeConfirmed = true; window.close() }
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
