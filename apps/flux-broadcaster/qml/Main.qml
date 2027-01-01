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
    title: "Flux Broadcaster " + fluxVersion + (fluxDevelopmentVersion ? " — Development Version " + fluxDevelopmentVersion : "")

    readonly property var stats: EngineController.stats
    readonly property bool anyLive: OutputController.streaming || OutputController.recording

    /* Set once the window is shown, when the sources are ready: the other
     * windows open then. */
    property bool appReady: false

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

    /* Hotkeys (HotkeyActions: every action, global as in OBS). The
     * interface's own are window shortcuts; each one is also a command in
     * the palette, so the palette is where they are found. */
    readonly property var hotkeys: {
        const first = {}
        for (const action of hotkeyActions.actions)
            first[action.id] = action.keys[0] || ""
        return first
    }
    readonly property var interfaceCommands: [
        { id: "palette", label: qsTr("Command palette"), run: () => commandPalette.open() },
        { id: "settings", label: qsTr("Settings"), run: () => settingsDialog.open() },
        { id: "fullScreen", label: qsTr("Full screen"), run: () => window.toggleFullScreen() },
        { id: "addSource", label: qsTr("Add source"), run: () => sourcesDock.openAdd() },
        { id: "addScene", label: qsTr("Add scene"), run: () => EngineController.addScene() },
        { id: "undo", label: qsTr("Undo"), run: () => window.undoRedo(false) },
        { id: "redo", label: qsTr("Redo"), run: () => window.undoRedo(true) }
    ]
    /* In a text field Ctrl+Z belongs to the text. */
    function undoRedo(again, focusItem) {
        const item = focusItem || window.activeFocusItem
        if (item && typeof item.selectAll === "function")
            return
        if (again)
            EngineController.redo()
        else
            EngineController.undo()
    }
    Shortcut {
        sequence: "Ctrl+Shift+Z"
        enabled: !Hotkeys.capturing && ((hotkeyActions.byId["redo"] || {}).keys || []).length > 0
        onActivated: window.undoRedo(true)
    }
    Instantiator {
        model: window.interfaceCommands
        delegate: Shortcut {
            required property var modelData
            sequences: (hotkeyActions.byId[modelData.id] || {}).keys || []
            enabled: !Hotkeys.capturing
            onActivated: modelData.run()
        }
    }
    HotkeyActions {
        id: hotkeyActions
        manager: dockManager
        window: window
        interfaceCommands: window.interfaceCommands
        onSaveReplaysRequested: window.saveReplays()
    }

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
    readonly property string transitionLabel: (EngineController.transitions.find(t => t.id === EngineController.currentTransition) || {}).name || ""

    function saveReplays() {
        const outputs = OutputController.outputs
        for (let i = 0; i < outputs.length; ++i) {
            const info = OutputController.status[outputs[i].id] || {}
            if (outputs[i].kind === "replay" && (info.state || "off") !== "off")
                OutputController.saveReplay(outputs[i].id)
        }
    }

    readonly property var prompterCommands: [
        { id: "prompterPlay", icon: "play", label: qsTr("Play / pause"), run: () => Teleprompter.playPause() },
        { id: "prompterStop", icon: "stop", label: qsTr("Stop"), run: () => Teleprompter.stop() },
        { id: "prompterRestart", icon: "restart", label: qsTr("Start again"), run: () => Teleprompter.restart() },
        { id: "prompterTop", icon: "move-up", label: qsTr("To the top"), run: () => Teleprompter.top() },
        { id: "prompterFaster", icon: "add", label: qsTr("Faster"), run: () => Teleprompter.changeSpeed(5) },
        { id: "prompterSlower", icon: "remove", label: qsTr("Slower"), run: () => Teleprompter.changeSpeed(-5) },
        { id: "prompterNext", icon: "next", label: qsTr("Next marker"), run: () => Teleprompter.nextMarker() },
        { id: "prompterPrevious", icon: "previous", label: qsTr("Previous marker"),
          run: () => Teleprompter.previousMarker() }
    ]
    function openSettings(page) {
        settingsDialog.page = settingsDialog.pageOf(page === "projectors" ? "projectors" : "teleprompter")
        settingsDialog.open()
    }

    function openHotkeys() {
        settingsDialog.page = settingsDialog.pageOf("hotkeys")
        settingsDialog.open()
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
        add(general, OutputController.recordingPaused ? "play" : "pause",
            OutputController.recordingPaused ? qsTr("Resume recording") : qsTr("Pause recording"),
            () => OutputController.toggleRecordingPause(), hotkeys.recordPause, OutputController.recording)
        add(general, "source-camera", OutputController.virtualCamera ? qsTr("Stop the virtual camera") : qsTr("Start the virtual camera"),
            () => OutputController.toggleVirtualCamera(), hotkeys.virtualCamera)
        add(general, "replay", qsTr("Save replay buffers"), () => window.saveReplays(), hotkeys.replay)
        add(general, "remove", qsTr("Stop every output"), () => OutputController.stopAll(), "", OutputController.live
            || OutputController.recording)
        add(general, "studio-mode", studio ? qsTr("Leave studio mode") : qsTr("Enter studio mode"),
            () => EngineController.studioMode = !studio, hotkeys.studio)
        add(general, "transition", qsTr("Transition to program (%1)").arg(EngineController.nextTransition.name || transitionLabel), () => EngineController.transition(), studio ? hotkeys.fade : "", studio)
        add(general, "transition", qsTr("Cut to program"), () => EngineController.cut(), studio ? hotkeys.cut : "", studio)
        add(general, "transition", EngineController.swapScenes ? qsTr("Keep the preview after a transition") : qsTr("Swap preview and program after a transition"),
            () => EngineController.swapScenes = !EngineController.swapScenes, "", studio)
        for (const transition of EngineController.transitions) {
            const id = transition.id
            add(general, "transition", qsTr("Use transition: %1").arg(transition.name),
                () => EngineController.currentTransition = id, "", id !== EngineController.currentTransition)
        }
        add(general, "table", qsTr("Transition Table…"), () => transitionsDock.openTable())
        add(general, "table", EngineController.transitionTableEnabled ? qsTr("Transition table off") : qsTr("Transition table on"),
            () => EngineController.transitionTableEnabled = !EngineController.transitionTableEnabled)
        add(general, "transition", EngineController.fadedToBlack ? qsTr("Fade back from black") : qsTr("Fade to black"),
            () => EngineController.fadeToBlack())

        const scenes = EngineController.scenes
        const sceneGroup = qsTr("Scene")
        for (let i = 0; i < scenes.length; ++i) {
            const index = i
            add(sceneGroup, "scene", (studio ? qsTr("Preview %1") : qsTr("Switch to %1")).arg(scenes[i].name),
                () => EngineController.activateScene(index), hotkeys["scene." + scenes[i].id + ".switch"] || "")
        }
        add(sceneGroup, "add", qsTr("Add scene"), () => EngineController.addScene(), hotkeys.addScene)
        add(sceneGroup, "transition", qsTr("Scene Automations…"), () => switcherWindow.open())
        add(sceneGroup, "transition", SceneSwitcher.enabled ? qsTr("Pause Scene Automations") : qsTr("Resume Scene Automations"),
            () => SceneSwitcher.enabled = !SceneSwitcher.enabled)
        add(qsTr("Source"), "add", qsTr("Add source"), () => sourcesDock.openAdd(), hotkeys.addSource)
        add(qsTr("Source"), "fit", qsTr("Fit the selected source to the canvas"), () => EngineController.fitLayer(), "",
            EngineController.selectedLayer >= 0)
        add(qsTr("Audio"), "add", qsTr("Add audio input"), () => sourcesDock.openAdd("audio_input"))

        const canvases = EngineController.canvases
        for (let i = 0; i < canvases.length; ++i) {
            const index = i
            add(qsTr("Canvas"), i === 0 ? "canvas-main" : "canvas-vertical",
                qsTr("Show the %1 canvas").arg(canvases[i].name || canvases[i].label || (i + 1)),
                () => { AppSettings.setValue("previewBothCanvases", false); EngineController.viewCanvas(index) }, "",
                i !== EngineController.viewCanvasIndex || AppSettings.values.previewBothCanvases === true)
        }
        add(qsTr("Canvas"), "canvas-main", qsTr("Show both canvases"),
            () => AppSettings.setValue("previewBothCanvases", true), "",
            canvases.length > 1 && AppSettings.values.previewBothCanvases !== true)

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
        const titleGroup = qsTr("Graphics")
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
            add(titleGroup, "edit", qsTr("Edit %1 in the Graphics editor").arg(t.name), () => EngineController.editTitle(t.source))
        }
        add(titleGroup, "refresh", qsTr("Reload the graphics"), () => EngineController.refreshMotionTitles())

        for (const c of prompterCommands)
            add(qsTr("Teleprompter"), c.icon, c.label, c.run, hotkeys[c.id])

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
        for (const id of Object.keys(dockManager.dockNames))
            if (!dockManager.inWindow(id))
                add(layoutGroup, "app-window", qsTr("Move %1 to a new window").arg(dockManager.dockNames[id]),
                    () => dockManager.popOut(id), "", !dockManager.locked)
        for (const name of dockManager.profileNames)
            add(layoutGroup, "layout", qsTr("Use the layout %1").arg(name), () => dockManager.applyProfile(name))
        add(layoutGroup, "refresh", qsTr("Reset to the default layout"), () => dockManager.resetLayout())
        add(layoutGroup, "keyboard", qsTr("Hotkeys…"), () => window.openHotkeys())
        add(layoutGroup, "star", qsTr("Setup wizard…"), () => setupWizard.open())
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
        function onScreenshotSaved(path) { window.toastMessage = qsTr("Screenshot saved: %1").arg(path); toast.show() }
        function onPluginSettingsRequested(key) {
            settingsDialog.page = settingsDialog.pageOf(key)
            settingsDialog.open()
            settingsDialog.raise()
            settingsDialog.requestActivate()
        }
    }
    Connections {
        target: OutputController
        function onLastErrorChanged() { window.toastMessage = OutputController.lastError; toast.show() }
        function onRemuxed(path) { window.toastMessage = qsTr("Remuxed: %1").arg(path); toast.show() }
    }
    Connections {
        target: Workspace
        function onError(message) { window.toastMessage = message; toast.show() }
    }
    WorkspaceMenu {
        id: workspaceMenu
        onTransitionTableRequested: transitionsDock.openTable()
        onSwitcherRequested: switcherWindow.open()
        onObsImportRequested: obsImportWindow.open()
        onMissingFilesRequested: missingFiles.check(true)
        onCreateRequested: (kind) => (kind === "collection" ? collectionWizard : profileWizard).open()
    }
    SetupWizard {
        id: setupWizard
        transientParent: window
        onObsImportRequested: obsImportWindow.open()
        onRestartRequested: {
            AppSettings.setRestart(1)
            window.close()
        }
    }
    CollectionWizard {
        id: collectionWizard
        transientParent: window
        onObsImportRequested: obsImportWindow.open()
    }
    ProfileWizard {
        id: profileWizard
        transientParent: window
        onObsImportRequested: obsImportWindow.open()
    }
    /* On a new install, once the window is there to stand on. */
    Timer {
        interval: 500
        running: window.appReady && AppSettings.values.setupPending === true
        onTriggered: setupWizard.open()
    }
    MissingFilesWindow { id: missingFiles }
    /* Looked for once the program is up, and when another collection opens. */
    Timer {
        id: missingCheck
        interval: 800
        running: window.appReady
        onTriggered: missingFiles.check(false)
    }
    Connections {
        target: Workspace
        function onCollectionChanged() { missingCheck.restart() }
    }
    ObsImportWindow {
        id: obsImportWindow
        transientParent: window
    }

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
        Relief {}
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
            Text { text: "Flux Broadcaster"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.titleFontSize; font.weight: Font.Bold }
            Rectangle {
                visible: fluxSafeMode
                Layout.preferredWidth: safeText.implicitWidth + 16; Layout.preferredHeight: 22
                radius: Theme.r(4); color: "transparent"; border.color: Theme.live
                Text {
                    id: safeText
                    anchors.centerIn: parent
                    text: qsTr("Safe mode")
                    color: Theme.live; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold
                }
            }
            Item { Layout.preferredWidth: 6 }
            /* The scene collection and the profile in use, right of the name: each opens its menu. */
            Repeater {
                model: [
                    { kind: "collection", icon: "folders", caption: qsTr("Scene collection"), tip: qsTr("Scene collection: scenes, sources, media and hotkeys (saved automatically)") },
                    { kind: "profile", icon: "user-circle", caption: qsTr("Profile"), tip: qsTr("Profile: video, outputs and audio settings") }
                ]
                delegate: Rectangle {
                    id: workspaceChip
                    required property var modelData
                    Layout.preferredWidth: Math.min(chipRow.implicitWidth + 24, 300)
                    Layout.preferredHeight: 34
                    radius: Theme.radius
                    color: chipHover.hovered || (workspaceMenu.visible && workspaceMenu.kind === modelData.kind) ? Theme.hover : Theme.input
                    border.color: chipHover.hovered ? Theme.borderStrong : Theme.border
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
                        width: Math.min(implicitWidth, parent.width - 24)
                        spacing: 8
                        FluxIcon { name: workspaceChip.modelData.icon; size: 18; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                text: Theme.capitals(workspaceChip.modelData.caption)
                                color: Theme.muted
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.tinyFontSize + 1
                                font.capitalization: Font.AllUppercase
                                font.letterSpacing: 0.6
                            }
                            Text {
                                text: workspaceChip.modelData.kind === "collection" ? Workspace.collection : Workspace.profile
                                color: Theme.bright
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                width: Math.min(implicitWidth, 220)
                            }
                        }
                        Text { text: "▾"; color: Theme.muted; font.pixelSize: Theme.fontSize + 2; anchors.verticalCenter: parent.verticalCenter }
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
                        width: hint.implicitWidth + 10; height: 20; radius: Theme.r(4)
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
                ToolTip.visible: hovered; ToolTip.text: qsTr("Studio mode, docks, saved layouts and hotkeys")
                onClicked: {
                    const p = layoutButton.mapToItem(layoutMenu.parent, 0, layoutButton.height + 4)
                    layoutMenu.x = Math.min(p.x, layoutMenu.parent.width - layoutMenu.width - 8)
                    layoutMenu.y = p.y
                    layoutMenu.open()
                }
            }
            Rectangle { width: 1; height: 24; color: Theme.border }
            FluxButton {
                text: qsTr("Virtual Camera")
                iconName: "source-camera"
                tone: OutputController.virtualCamera ? Theme.accent : Theme.button
                toneHover: OutputController.virtualCamera ? Theme.accentHover : Theme.hover
                textColor: OutputController.virtualCamera ? Theme.onAccent : Theme.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The program as a camera in Zoom, Teams, Discord or a browser: choose “Flux Broadcaster Virtual Camera” there")
                onClicked: OutputController.toggleVirtualCamera()
            }
            FluxButton {
                text: OutputController.recording ? qsTr("Stop recording") : qsTr("Record")
                iconName: "record"
                tone: OutputController.recording ? Theme.liveDim : Theme.button
                textColor: OutputController.recording ? Theme.bright : Theme.text
                ToolTip.visible: hovered; ToolTip.text: qsTr("Starts or stops every recording output")
                onClicked: OutputController.toggleKind("record")
            }
            FluxButton {
                visible: OutputController.recording
                text: OutputController.recordingPaused ? qsTr("Resume") : qsTr("Pause")
                iconName: OutputController.recordingPaused ? "play" : "pause"
                tone: OutputController.recordingPaused ? Theme.warning : Theme.button
                textColor: OutputController.recordingPaused ? Theme.onAccent : Theme.text
                ToolTip.visible: hovered; ToolTip.text: qsTr("Holds every recording: what happens meanwhile is left out of the file")
                onClicked: OutputController.toggleRecordingPause()
            }
            FluxButton {
                id: goLiveButton
                text: OutputController.live ? qsTr("End") + "  " + OutputController.liveTime : qsTr("Go Live")
                iconName: "stream"
                /* On air, the icon shows how good the connection is. */
                leading: OutputController.live && OutputController.streaming ? connectionChip : null
                tone: OutputController.live ? Theme.live : Theme.accent
                toneHover: OutputController.live ? Theme.liveHover : Theme.accentHover
                textColor: Theme.onAccent
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Starts or stops every output marked for Go Live")
                              + (leading ? "\n" + qsTr("Connection: %1").arg(connectionNames.label) : "")
                SignalBars { id: connectionNames; visible: false; level: OutputController.connectionQuality }
                Component {
                    id: connectionChip
                    SignalIcon {
                        size: 18
                        color: Theme.onAccent
                        level: OutputController.connectionQuality
                    }
                }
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
                width: 3; height: 48; radius: Theme.r(1.5)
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
                    radius: Theme.r(1.5)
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
                    id: canvasRow
                    readonly property bool both: AppSettings.values.previewBothCanvases === true
                                                 && EngineController.canvases.length > 1
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: EngineController.canvases
                        delegate: Rectangle {
                            id: canvasTab
                            required property int index
                            required property var modelData
                            readonly property bool current: index === EngineController.viewCanvasIndex
                                                            && !(canvasRow.both && index < 2)
                            height: 26
                            width: tabRow.implicitWidth + 20
                            radius: Theme.r(13)
                            color: current ? Theme.selection : tabMouse.containsMouse ? Theme.hover : "transparent"
                            border.color: current ? Theme.accent : Theme.border
                            Row {
                                id: tabRow
                                anchors.centerIn: parent
                                spacing: 6
                                FluxIcon { name: canvasTab.modelData.width >= canvasTab.modelData.height ? "canvas-main" : "canvas-vertical"; size: 14; color: canvasTab.current ? Theme.accentText : Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: canvasTab.modelData.name; color: canvasTab.current ? Theme.bright : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.DemiBold; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: canvasTab.modelData.label; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.tinyFontSize + 1; anchors.verticalCenter: parent.verticalCenter }
                            }
                            MouseArea {
                                id: tabMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: (mouse) => {
                                    if (mouse.button === Qt.RightButton && canvasTab.index > 0) {
                                        canvasMenu.popupFor(canvasTab.index)
                                    } else {
                                        AppSettings.setValue("previewBothCanvases", false)
                                        EngineController.viewCanvas(canvasTab.index)
                                    }
                                }
                            }
                        }
                    }
                    Rectangle {
                        visible: EngineController.canvases.length > 1
                        implicitHeight: 26
                        implicitWidth: bothRow.implicitWidth + 20
                        radius: Theme.r(13)
                        color: canvasRow.both ? Theme.selection : bothMouse.containsMouse ? Theme.hover : "transparent"
                        border.color: canvasRow.both ? Theme.accent : Theme.border
                        Row {
                            id: bothRow
                            anchors.centerIn: parent
                            spacing: 6
                            FluxIcon { name: "canvas-main"; size: 14; color: canvasRow.both ? Theme.accentText : Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                            FluxIcon { name: "canvas-vertical"; size: 14; color: canvasRow.both ? Theme.accentText : Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: qsTr("Both"); color: canvasRow.both ? Theme.bright : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.DemiBold; anchors.verticalCenter: parent.verticalCenter }
                        }
                        MouseArea {
                            id: bothMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: AppSettings.setValue("previewBothCanvases", true)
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
                    FluxMenu {
                        id: canvasMenu
                        property int canvasIndex: -1
                        function popupFor(i) { canvasIndex = i; popup() }
                        FluxMenuItem {
                            iconName: "remove"
                            text: qsTr("Remove canvas")
                            onTriggered: EngineController.removeCanvas(canvasMenu.canvasIndex)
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
                        guideTarget: "preview"
                        sceneName: (EngineController.scenes[EngineController.previewIndex] || {}).name || ""
                        output: VideoMonitorItem.Preview
                        onProjectorRequested: projectorManager.choose("preview", 0)
                        editable: EngineController.studioMode
                        sources: sourcesDock
                    }
                    StudioControls {
                        visible: EngineController.studioMode
                        hotkeys: window.hotkeys
                        Layout.fillWidth: false
                        Layout.preferredWidth: 150
                        Layout.maximumHeight: implicitHeight
                        Layout.fillHeight: true
                        Layout.alignment: Qt.AlignVCenter
                    }
                    Monitor {
                        id: programMonitor
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        label: qsTr("Program")
                        guideTarget: "program"
                        sceneName: (EngineController.scenes[EngineController.programIndex] || {}).name || ""
                        onAir: window.anyLive
                        output: VideoMonitorItem.Program
                        onProjectorRequested: projectorManager.choose("program", 0)
                        editable: !EngineController.studioMode
                        sources: sourcesDock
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
            thumbnailsWanted: sourcesDock.showsScenes
            title: qsTr("Scenes")
            manager: dockManager
        }
        SourcesDock {
            id: sourcesDock
            dockId: "sources"
            title: qsTr("Sources")
            settingsWindow: sourceSettings
        }
        TransitionsDock {
            id: transitionsDock
            dockId: "transitions"
            title: qsTr("Scene Transitions")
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
                        radius: Theme.r(4)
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
                    Text { text: props.current.name || ""; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize + 2; font.weight: Font.DemiBold; width: parent.width; elide: Text.ElideRight }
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
                    /* As OBS's Edit Transform: with a box, the numbers above are the box's. */
                    Text { text: qsTr("Bounding box"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    SettingChoice {
                        width: parent.width
                        enabled: props.editable
                        iconName: "fit"
                        options: BoundsTypes.list
                        value: props.current.bounds || "none"
                        onChosen: (id) => EngineController.setSelectedBounds(id)
                    }
                    SettingChoice {
                        visible: (props.current.bounds || "none") !== "none"
                        width: parent.width
                        enabled: props.editable
                        iconName: "center"
                        options: BoundsTypes.places
                        value: String(props.current.boundsAlign !== undefined ? props.current.boundsAlign : 4)
                        onChosen: (id) => EngineController.setLayerProperty("boundsAlign", Number(id))
                    }
                    FormCheck {
                        visible: (props.current.bounds || "none") !== "none"
                        width: parent.width
                        enabled: props.editable
                        text: qsTr("Crop to the bounding box")
                        checked: props.current.boundsCrop === true
                        onToggled: {
                            EngineController.setLayerProperty("boundsCrop", checked ? 1 : 0)
                            checked = Qt.binding(() => props.current.boundsCrop === true)
                        }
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
                    Text { text: qsTr("Blending mode"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    SettingChoice {
                        width: parent.width
                        enabled: props.editable
                        iconName: "stack-2"
                        options: BlendModes.list
                        value: props.current.blend || "normal"
                        onChosen: (id) => EngineController.setSelectedBlend(id)
                    }
                    Text { text: qsTr("Scaling"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; topPadding: 6 }
                    /* OBS's scale filtering, and FSR 1. */
                    SettingChoice {
                        width: parent.width
                        enabled: props.editable
                        iconName: "maximize"
                        options: [
                            { id: "bilinear", label: qsTr("Bilinear"), hint: qsTr("Fast, a little soft.") },
                            { id: "point", label: qsTr("Point"), hint: qsTr("Whole pixels, sharp edges: for pixel art and old games.") },
                            { id: "bicubic", label: qsTr("Bicubic"), hint: qsTr("Sharper than bilinear, up and down.") },
                            { id: "lanczos", label: qsTr("Lanczos"), hint: qsTr("The sharpest of the classic filters; costs more GPU.") },
                            { id: "area", label: qsTr("Area"), hint: qsTr("The mean of what each pixel covers: best when shrinking a lot.") },
                            { id: "fsr", label: qsTr("FSR 1"), hint: qsTr("AMD FSR 1: sharper edges where the source is drawn larger than it is. Costs a little GPU.") }
                        ]
                        value: props.current.scaling || "bilinear"
                        onChosen: (id) => EngineController.setLayerProperty("scaling", ["bilinear", "point", "bicubic", "lanczos", "area", "fsr"].indexOf(id))
                    }
                    NumberField { visible: props.current.scaling === "fsr"; width: parent.width; label: qsTr("Sharpness"); suffix: "%"; value: props.current.sharpness || 0; enabledEdit: props.editable; onCommitted: (v) => EngineController.setLayerProperty("sharpness", v) }

                    /* Cameras: extra delay to line one up with the others and with the sound. */
                    Item { width: 1; height: 4; visible: props.current.live === true }
                    Text { visible: props.current.live === true; text: Theme.capitals(qsTr("Sync")); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold; font.capitalization: Font.AllUppercase }
                    FluxButton {
                        visible: props.current.title === true
                        text: qsTr("Edit graphic")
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
            title: qsTr("Performance stats")
            actions: [
                FluxButton {
                    iconName: "stopwatch"
                    compact: true
                    tone: "transparent"
                    textColor: Theme.muted
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Speed test")
                    onClicked: performanceView.openSpeedTest()
                },
                FluxButton {
                    iconName: "refresh"
                    compact: true
                    tone: "transparent"
                    textColor: Theme.muted
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Reset stats")
                    onClicked: PerformanceMonitor.reset()
                }
            ]
            PerformanceView { id: performanceView; anchors.fill: parent }
        }
        CamerasMasksDock {
            id: camerasDock
            dockId: "masks"
        }
        Panel {
            id: mixerDock
            dockId: "mixer"
            title: qsTr("Audio mixer")
            /* The view is kept in layouts.json ("views.mixer"): only the audio of
             * what is visible or active (on, or about to be on, the program), as
             * the mixer has always shown it, or of every source with sound. */
            readonly property var view: Object.assign({ visibleOnly: true }, (dockManager.views && dockManager.views.mixer) || {})
            readonly property var strips: {
                const visible = OutputController.channels /* those of what is visible; used, so that it follows them */
                /* The filter on: what is visible or active, less the hidden
                 * ones. Off: everything, the hidden ones marked. */
                return view.visibleOnly === true ? visible.filter(c => !c.hidden) : OutputController.channelsFor(false)
            }
            /* The channels that have peaked, by id ("master" too), with the
             * highest dBFS each went, until they are cleared or clicked.
             * Here, so that it outlives a rebuild of the strips. */
            property var clipped: ({})
            /* When each peaked last, for clearing them by themselves; changed
             * in place, at every peak. */
            readonly property var clippedAt: ({})
            readonly property int peakClearSeconds: Number(AppSettings.values.peakClearSeconds || 0)
            Timer {
                interval: 200
                repeat: true
                running: mixerDock.peakClearSeconds > 0 && Object.keys(mixerDock.clipped).length > 0
                onTriggered: {
                    const before = Date.now() - mixerDock.peakClearSeconds * 1000
                    for (const id in mixerDock.clipped)
                        if (!(mixerDock.clippedAt[id] > before))
                            mixerDock.clearClipped(id)
                }
            }
            function setClipped(id, db) {
                clippedAt[id] = Date.now()
                if (clipped[id] >= db)
                    return
                const next = Object.assign({}, clipped)
                next[id] = db
                clipped = next
            }
            function clearClipped(id) {
                if (clipped[id] === undefined)
                    return
                const next = Object.assign({}, clipped)
                delete next[id]
                clipped = next
            }
            actions: [
                FluxButton {
                    iconName: "visible"; compact: true; tone: "transparent"
                    checked: mixerDock.view.visibleOnly === true
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Show only the audio of currently visible or active sources and scenes. Off: every source, the hidden ones too.")
                    onClicked: dockManager.setView("mixer", Object.assign({}, mixerDock.view, { visibleOnly: !mixerDock.view.visibleOnly }))
                },
                FluxButton {
                    iconName: "headphones"; compact: true; tone: "transparent"
                    textColor: OutputController.monitorStatus === "" ? Theme.text
                             : OutputController.monitorOk ? Theme.accent : Theme.warning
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
                        model: mixerDock.strips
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
                            mixerHidden: !!modelData.hidden
                            onHiddenToggled: OutputController.setChannelHidden(channelId, !mixerHidden)
                            clipped: mixerDock.clipped[modelData.id] !== undefined
                            clippedDb: mixerDock.clipped[modelData.id] ?? 0
                            onClipDetected: (db) => mixerDock.setClipped(channelId, db)
                            onClipReset: mixerDock.clearClipped(channelId)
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
                            monitors: OutputController.monitors
                            monitorOn: modelData.monitorOn || []
                            onMonitorDeviceToggled: (monitor, on) => OutputController.setChannelMonitorOn(channelId, monitor, on)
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
                filterCount: OutputController.masterFilterCount
                onSettingsRequested: masterFilters.open()
                clipped: mixerDock.clipped["master"] !== undefined
                clippedDb: mixerDock.clipped["master"] ?? 0
                onClipDetected: (db) => mixerDock.setClipped("master", db)
                onClipReset: mixerDock.clearClipped("master")
                volumeDb: OutputController.masterVolumeDb
                onVolumeMoved: (db) => OutputController.masterVolumeDb = db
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
            cuesHost: cuesDock.bodyItem
            cuesToolsHost: cuesDock.actionItem
        }
        /* The Graphics dock's live text cues, in a dock of their own. */
        Panel {
            id: cuesDock
            dockId: "cues"
            title: qsTr("Live Text Cues")
        }
        KeyerDock {
            id: keyerDock
            dockId: "keyer"
        }
        MediaControlsDock {
            id: mediaDock
            dockId: "media"
            manager: dockManager
            settingsWindow: sourceSettings
        }
        TeleprompterDock {
            id: teleprompterDock
            dockId: "teleprompter"
            onSettingsRequested: (page) => window.openSettings(page)
        }
        Panel {
            id: outputsPanel
            dockId: "outputs"
            title: qsTr("Outputs")
            toolbar: FluxButton {
                iconName: "add"; compact: true; tone: "transparent"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Add output")
                onClicked: addOutputMenu.open()
            }
            Popup {
                id: addOutputMenu
                margins: 4
                x: outputsPanel.width - width - 8
                y: 4
                padding: 4
                background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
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
                /* Right-click on the empty part: add an output. */
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => {
                        if (!outputFlow.childAt(point.position.x, point.position.y + parent.contentY))
                            addOutputMenu.open()
                    }
                }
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
                            onEnableRequested: (on) => OutputController.setOutputSetting(modelData.id, "enabled", on)
                            onSettingsRequested: outputSettings.edit(modelData.id)
                            onSaveRequested: OutputController.saveReplay(modelData.id)
                            onPauseRequested: OutputController.toggleOutputPause(modelData.id)
                        }
                    }
                }
            }
        }
    }

    /* The tooltips' look. The engine has one tooltip for every attached
     * ToolTip, in all its windows, so it is dressed once. */
    Component {
        id: toolTipBackground
        Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.radius }
    }
    Item {
        Component.onCompleted: {
            const tip = ToolTip.toolTip
            tip.background = toolTipBackground.createObject(window)
            tip.palette.toolTipText = Theme.text
        }
    }

    DockManager {
        id: dockManager
        docks: ({ scenes: scenesDock, sources: sourcesDock, properties: propertiesPanel,
                  performance: performanceDock, mixer: mixerDock, titles: titlesDock, outputs: outputsPanel, masks: camerasDock,
                  cues: cuesDock, keyer: keyerDock, teleprompter: teleprompterDock, transitions: transitionsDock, media: mediaDock })
        areas: ({ left: leftArea, right: rightArea, bottom: bottomArea })
        centre: centreSplit
        workspace: workspace
        holder: dockHolder
        mainWindow: window
        ready: window.appReady
        shortcutCommands: window.interfaceCommands
        shortcutKeys: hotkeyActions.byId
        shortcutsPaused: Hotkeys.capturing
        onShortcutUndoRedo: (again, focusItem) => window.undoRedo(again, focusItem)
        pluginDocks: EngineController.pluginDocks.concat(window.webDocks)
        dockBadges: EngineController.pluginDockBadges
    }
    ProjectorManager { id: projectorManager; ready: window.appReady }
    LayoutMenu {
        id: layoutMenu; manager: dockManager
        onHotkeysRequested: window.openHotkeys()
        onWebDocksRequested: webDocksWindow.open()
    }
    WebDocksWindow { id: webDocksWindow }
    SceneSwitcherWindow { id: switcherWindow }
    SourceSettingsWindow { id: sourceSettings; onInteractRequested: (source) => interactWindow.interact(source) }
    MasterFiltersWindow { id: masterFilters }
    InteractWindow { id: interactWindow }
    SettingsDialog {
        id: settingsDialog
        onMultiviewRequested: projectorManager.open("multiview", 0, EngineController.viewCanvasId(), -1)
        actions: hotkeyActions
        onResetLayoutRequested: dockManager.resetLayout()
        onOutputSettingsRequested: (id) => {
            window.raise()
            window.requestActivate()
            outputSettings.edit(id)
        }
        onSetupRequested: { settingsDialog.close(); setupWizard.open() }
        onRestartRequested: (safe) => {
            AppSettings.setRestart(safe ? 2 : 1)
            settingsDialog.close()
            window.close()
        }
        onSourceSettingsRequested: (source) => sourceSettings.edit(source, "audio")
    }
    Component {
        id: pluginDockComponent
        PluginDock {
            onSettingsRequested: (key) => {
                settingsDialog.page = settingsDialog.pageOf(key)
                settingsDialog.open()
            }
        }
    }
    /* Browser docks, made and removed as their list changes. */
    property var webDocks: []
    Component {
        id: webDockComponent
        WebDock { manager: dockManager }
    }
    Component {
        id: broadcastDockComponent
        BroadcastDock {}
    }
    function createWebDock(info) {
        return (info.account ? broadcastDockComponent : webDockComponent).createObject(dockHolder, { info: info })
    }
    function webDockList() {
        return (AppSettings.values.webDocks || []).map(d => ({ key: "web:" + d.id, title: d.title || d.url,
                                                              icon: "source-browser", url: d.url }))
            .concat(Accounts.docks)
    }
    function connectDock(docks, id) {
        const dock = docks[id]
        dock.closeRequested.connect(() => dockManager.setHidden(id, true))
        dock.locked = Qt.binding(() => dockManager.locked)
        dock.dragMoved.connect(p => dockManager.dragMoved(id, p, dock.Window.window))
        dock.dragFinished.connect(p => dockManager.dragFinished(id, p, dock.Window.window))
    }
    /* The profile whose accounts' docks are shown. */
    property string docksProfile: Workspace.profile
    function syncWebDocks() {
        const next = webDockList()
        const switched = docksProfile !== Workspace.profile
        docksProfile = Workspace.profile
        if (JSON.stringify(next) === JSON.stringify(webDocks))
            return
        const docks = Object.assign({}, dockManager.docks)
        const added = []
        /* The docks of the profile left keep their places for its return. */
        dockManager.rememberPlaces(webDocks.map(d => d.key).filter(key => key.startsWith("web:account-") && !next.some(d => d.key === key)))
        for (const key in docks)
            if (key.startsWith("web:") && !next.some(d => d.key === key)) {
                dockManager.releaseDock(key)
                docks[key].destroy()
                delete docks[key]
            }
        for (const info of next) {
            if (docks[info.key]) {
                docks[info.key].info = info
                continue
            }
            docks[info.key] = createWebDock(info)
            connectDock(docks, info.key)
            added.push(info.key)
        }
        webDocks = next
        dockManager.docks = docks
        dockManager.refreshDocks()
        for (const key of (switched ? dockManager.restorePlaces(added) : added))
            dockManager.setHidden(key, false)
    }
    Connections {
        target: AppSettings
        function onChanged() { window.syncWebDocks() }
    }
    Connections {
        target: Accounts
        function onDocksChanged() { window.syncWebDocks() }
    }
    Connections {
        target: Workspace
        function onChanged() { window.syncWebDocks() }
    }
    /* Automations too wait for the window: they start sources and graphics. */
    onAppReadyChanged: if (appReady) SceneSwitcher.start()
    Component.onCompleted: {
        const docks = Object.assign({}, dockManager.docks)
        for (const info of EngineController.pluginDocks)
            docks[info.key] = pluginDockComponent.createObject(dockHolder, { info: info })
        const web = webDockList()
        for (const info of web)
            docks[info.key] = createWebDock(info)
        webDocks = web
        dockManager.docks = docks
        for (const id in dockManager.docks)
            connectDock(dockManager.docks, id)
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
        setupWizard.leaving = true
        dockManager.shutdown()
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
        background: Rectangle { color: Theme.window; border.color: Theme.borderStrong; radius: Theme.r(8) }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                text: qsTr("Close Flux Broadcaster?")
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.titleFontSize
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
                FluxButton { text: qsTr("Keep running"); compact: true; onClicked: { AppSettings.setRestart(0); exitConfirm.close() } }
                FluxButton {
                    text: qsTr("Stop and close")
                    compact: true
                    tone: Theme.live
                    toneHover: Theme.liveHover
                    textColor: Theme.onAccent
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
            Item { Layout.fillWidth: true }
            ActivityStatus {
                id: activity
                /* When each began, for how long it has run. */
                readonly property var began: ({ at: {} })
                property int tick: 0
                Timer { interval: 1000; repeat: true; running: activity.busy; onTriggered: ++activity.tick }
                function timed(list) {
                    const starts = {}, now = Date.now()
                    for (const job of list) {
                        starts[job.key] = began.at[job.key] || now
                        job.seconds = Math.floor((now - starts[job.key]) / 1000)
                        job.left = job.progress > 0.03 && job.seconds > 3 ? Math.ceil(job.seconds / job.progress - job.seconds) : -1
                    }
                    began.at = starts
                    return list
                }
                readonly property var list: {
                    const all = [], stats = window.stats, remux = OutputController.remuxing, tested = SpeedTest.phase
                    /* Shaders compiled for the first time: here and in the
                     * renderer of the graphics. */
                    if (stats.shadersTotal > 0) {
                        const done = stats.shadersDone || 0, total = stats.shadersTotal
                        all.push({ key: "shaders", title: qsTr("Compiling shaders"), progress: done / total,
                                   text: qsTr("Compiling shaders %1 of %2").arg(Math.min(done + 1, total)).arg(total),
                                   detail: qsTr("%1 of %2 are ready").arg(done).arg(total),
                                   hint: qsTr("The graphics card's programs for graphics, virtual sets and effects. It happens once, the first time each is needed or after a new graphics driver.") })
                    }
                    /* No telling how far it is. */
                    if (stats.nvidiaLoading === true)
                        all.push({ key: "nvidia", title: qsTr("Loading the NVIDIA model…"), progress: -1,
                                   hint: qsTr("For the noise and echo removal. Until it is ready the sound passes as it is.") })
                    if (remux.name)
                        all.push({ key: "remux " + remux.name, title: qsTr("Remuxing to MP4"), progress: remux.progress, stop: true, stopping: remux.stopping,
                                   text: qsTr("Remuxing to MP4: %1").arg(remux.name), detail: remux.name,
                                   hint: qsTr("The recording is copied into an MP4 without encoding again. The original stays as it is."),
                                   more: remux.waiting > 0 ? qsTr("%n more waiting: %1", "", remux.waiting).arg(remux.next.join(", ") + (remux.waiting > remux.next.length ? "…" : "")) : "" })
                    for (const item of ContentStore.items)
                        if (item.busy)
                            all.push({ key: "content", title: qsTr("Downloading %1").arg(item.name), progress: ContentStore.progress,
                                       detail: [item.version ? "v" + item.version : "", item.size > 0 ? qsTr("%1 of %2 MB").arg((item.size * ContentStore.progress / 1e6).toFixed(1)).arg((item.size / 1e6).toFixed(1)) : ""].filter(s => s).join("  ·  ") })
                    if (SpeedTest.running)
                        all.push({ key: "speed", title: qsTr("Speed test"), progress: SpeedTest.progress, stop: true,
                                   detail: (tested === "download" ? qsTr("Measuring the download") : tested === "upload" ? qsTr("Measuring the upload") : qsTr("Measuring the latency"))
                                           + (SpeedTest.currentKbps > 0 ? "  ·  " + (SpeedTest.currentKbps / 1000).toFixed(1) + " Mbps" : "") })
                    return all
                }
                jobs: { tick; return timed(list) }
                onStopRequested: (key) => { if (key.startsWith("remux")) OutputController.cancelRemux(); else if (key === "speed") SpeedTest.cancel() }
            }
            Text { text: fluxDevelopmentVersion ? "Development Version " + fluxDevelopmentVersion : "v" + fluxVersion; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            /* The date and time, when the settings ask for it. */
            Text {
                id: statusClock
                property date now: new Date()
                visible: AppSettings.values.statusClock === true
                         && (AppSettings.values.statusClockFullScreenOnly !== true || window.fullScreen)
                text: now.toLocaleDateString(Qt.locale(), "ddd d MMM yyyy") + "   " + Qt.formatTime(now, "HH:mm:ss")
                color: Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold
                Timer { interval: 100; repeat: true; triggeredOnStart: true; running: statusClock.visible; onTriggered: statusClock.now = new Date() }
            }
        }
    }
}
