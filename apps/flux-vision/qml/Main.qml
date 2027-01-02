import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* The window: the monitors on top, the project and the timeline under them. */
ApplicationWindow {
    id: window
    width: 1600
    height: 900
    minimumWidth: 1100
    minimumHeight: 640
    color: Theme.gutter
    title: (Editor.projectName || qsTr("Untitled")) + (Editor.modified ? " *" : "") + " - Flux Vision"
    palette.window: Theme.window
    palette.windowText: Theme.text
    palette.text: Theme.text
    palette.toolTipBase: Theme.raised
    palette.toolTipText: Theme.text

    property var levels: ({})
    property bool leaving: false
    readonly property bool onSource: sourcePanel.activeFocus
    readonly property var timeline: timelinePanel.view
    property bool shown: false
    onFrameSwapped: shown = true

    /* ---- what the menus and the keys ask for ---- */

    function showStart() { startScreen.show() }
    function newGraphic() { startScreen.visible = false; dockManager.bring("project"); projectPanel.newGraphic() }
    function newSequence() { startScreen.visible = false; sequenceDialog.show(true) }
    function sequenceSettings() { sequenceDialog.show(false) }
    function openProject() { leave(() => openDialog.open()) }
    function saveAs(then) { saveDialog.then = then || null; saveDialog.open() }
    function importFiles() { startScreen.visible = false; dockManager.bring("project"); projectPanel.importFiles() }
    function saveFrame() { frameDialog.open() }
    function openSettings(page) { settingsWindow.openAt(page) }
    function autoCameras() { autoCamerasDialog.show() }
    function montage(media) { montageDialog.show(media) }
    function silence() { silenceDialog.open() }
    function speed() { speedDialog.show() }
    function gain() { gainDialog.open() }
    function channels(media) { channelsDialog.show(media) }
    function pasteAttributes() { Editor.copied.section ? Editor.pasteSection() : pasteDialog.show() }
    function duck() { duckDialog.open() }
    function shots() { shotsDialog.open() }
    function reframe() { reframeDialog.open() }
    function exportExchange() { exchangeDialog.open() }
    function collect() { collectDialog.open() }
    function importCaptions() { captionsIn.open() }
    function exportCaptions() { captionsOut.open() }
    function exportMarkers() { markersOut.open() }
    function addCaption() { dockManager.bring("captions"); Editor.addCaption(); Qt.callLater(() => captionsPanel.edit(Editor.caption)) }
    function keepReference() { Editor.keepReference(); programPanel.compare = true }
    function compare() { programPanel.compare = !programPanel.compare }
    function removeChosen() { if (projectPanel.listFocused) projectPanel.removeChosen(); else Editor.removeSelected(false) }
    function selectAll() { if (projectPanel.listFocused) projectPanel.chooseAll(); else Editor.selectAll() }
    /* On the picture the mouse goes through in the project, in the source, or in the sequence. */
    function mark(what) {
        const over = projectPanel.scrubAt
        if (over) Editor.markMedia(over.id, what, over.seconds)
        else if (onSource) Editor.markSource(what)
        else Editor.mark(what)
    }
    function goMark(out) {
        const of = onSource ? Editor.source : Editor.sequence
        const at = out ? of.out : of.in
        if (at === undefined || at < 0) return
        if (onSource) Editor.seekSource(at); else Editor.seek(at)
    }
    /* Silent: until the meters have fallen, and then nothing is drawn again. */
    property int quiet: 0
    function readLevels() {
        const now = Editor.meters()
        quiet = Object.keys(now).length ? 0 : quiet + 1
        if (quiet < 120) levels = now
    }
    function ask(title, value, done) { nameDialog.show(title, value, done) }
    /* Before the project is left: what is not saved. */
    function leave(then) {
        if (!Editor.modified) { then(); return }
        unsavedDialog.then = then
        unsavedDialog.open()
    }
    onClosing: (close) => {
        if (!leaving && Editor.modified) {
            close.accepted = false
            leave(() => { leaving = true; window.close() })
            return
        }
        dockManager.shutdown()
        settingsWindow.close()
        effectsWindow.close()
        /* A recovery copy that was not opened stays for the next time. */
        if (!recoverDialog.visible && !recoverDialog.kept)
            Editor.dropRecovered()
        Qt.quit()
    }
    Component.onCompleted: {
        Commands.app = window
        for (const id in dockManager.docks)
            connectDock(id)
        dockManager.load()
        /* Not when a project was double-clicked in a folder. */
        if (AppSettings.values.startScreen !== false && !Qt.application.arguments.slice(1).some(a => /\.fxvp$/i.test(a)))
            startScreen.show()
        if (Editor.recovered() !== "") recoverDialog.open()
    }
    function connectDock(id) {
        const dock = dockManager.docks[id]
        dock.closeRequested.connect(() => dockManager.setHidden(id, true))
        dock.locked = Qt.binding(() => dockManager.locked)
        dock.dragMoved.connect(p => dockManager.dragMoved(id, p, dock.Window.window))
        dock.dragFinished.connect(p => dockManager.dragFinished(id, p, dock.Window.window))
    }

    Connections {
        target: Editor
        function onMessage(text, problem) { toast.show(text, problem) }
        function onProjectOpened() { startScreen.visible = false }
        function onAskedToSave() { window.saveAs() }
        function onShowMedia() { dockManager.bring("project") }
        function onShowSource() { dockManager.bring("source"); sourcePanel.forceActiveFocus() }
    }
    Timer { interval: 40; repeat: true; running: window.visible; onTriggered: window.readLevels() }

    /* ---- the header ---- */

    header: Rectangle {
        visible: !startScreen.visible
        height: 52
        color: Theme.window
        Relief {}
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 10
            Image { source: "qrc:/flux-vision-icon.svg"; sourceSize: Qt.size(28, 28); Layout.preferredWidth: 28; Layout.preferredHeight: 28 }
            Text { text: "Flux Vision"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.titleFontSize; font.weight: Font.Bold }
            /* The project, right of the name as the Broadcaster's collection: it opens its menu. */
            Rectangle {
                id: projectChip
                Layout.leftMargin: 6
                Layout.preferredWidth: Math.min(chip.implicitWidth + 24, 300)
                Layout.preferredHeight: 34
                radius: Theme.radius
                color: chipHover.hovered || projectMenu.visible ? Theme.hover : Theme.input
                border.color: chipHover.hovered ? Theme.borderStrong : Theme.border
                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: projectMenu.popup(projectChip, 0, projectChip.height + 4) }
                ToolTip.visible: chipHover.hovered && !projectMenu.visible
                ToolTip.delay: 500
                ToolTip.text: Editor.projectPath || qsTr("Not saved yet")
                FluxMenu {
                    id: projectMenu
                    Cmd { command: "newProject" }
                    Cmd { command: "openProject" }
                    FluxMenu {
                        title: qsTr("Open recent")
                        iconName: "clock"
                        enabled: Editor.recent.length > 0
                        Repeater {
                            model: Editor.recent
                            delegate: FluxMenuItem { required property string modelData; text: modelData.replace(/^.*[\\\/]/, ""); iconName: "folder"; onTriggered: { const path = modelData; window.leave(() => Editor.openPath(path)) } }
                        }
                    }
                    Cmd { command: "startScreen" }
                    FluxMenuSeparator {}
                    Cmd { command: "save" }
                    Cmd { command: "saveAs" }
                    FluxMenuSeparator {}
                    Cmd { command: "collect" }
                    FluxMenuItem { text: qsTr("Show in its folder"); iconName: "search"; enabled: Editor.projectPath !== ""; onTriggered: Editor.revealFile(Editor.projectPath) }
                }
                Row {
                    id: chip
                    anchors.centerIn: parent
                    spacing: 8
                    FluxIcon { name: "folder"; size: 18; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        Text { text: Theme.capitals(qsTr("Project")); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.tinyFontSize + 1; font.capitalization: Font.AllUppercase; font.letterSpacing: 0.6 }
                        VisionLabel { text: (Editor.projectName || qsTr("Untitled")) + (Editor.modified ? " *" : ""); color: Theme.bright; font.weight: Font.DemiBold; width: Math.min(implicitWidth, 220) }
                    }
                    Text { text: "▾"; color: Theme.muted; font.pixelSize: Theme.fontSize + 2; anchors.verticalCenter: parent.verticalCenter }
                }
            }
            MainMenu { app: window; docks: dockManager }
            IconButton { iconName: "undo"; tip: Editor.undoText ? qsTr("Undo: %1").arg(Editor.undoText) : qsTr("Undo"); keys: Commands.shown.undo; enabled: Editor.undoText !== ""; onClicked: Editor.undo() }
            IconButton { iconName: "redo"; tip: Editor.redoText ? qsTr("Redo: %1").arg(Editor.redoText) : qsTr("Redo"); keys: Commands.shown.redo; enabled: Editor.redoText !== ""; onClicked: Editor.redo() }
            Item { Layout.fillWidth: true }
            FluxButton {
                iconName: "settings"
                compact: true
                focusPolicy: Qt.NoFocus
                ToolTip.visible: hovered; ToolTip.text: qsTr("Settings") + (Commands.shown.settings ? " (" + Commands.shown.settings + ")" : "")
                onClicked: window.openSettings("general")
            }
            FluxButton {
                id: layoutButton
                text: qsTr("Layout")
                iconName: "layout"
                focusPolicy: Qt.NoFocus
                ToolTip.visible: hovered; ToolTip.text: qsTr("Docks, saved layouts and keys")
                onClicked: {
                    const p = layoutButton.mapToItem(layoutMenu.parent, 0, layoutButton.height + 4)
                    layoutMenu.x = Math.min(p.x, layoutMenu.parent.width - layoutMenu.width - 8)
                    layoutMenu.y = p.y
                    layoutMenu.open()
                }
            }
            Rectangle { width: 1; height: 24; color: Theme.border }
            FluxButton { iconName: "encode"; text: qsTr("Export"); tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent; focusPolicy: Qt.NoFocus; onClicked: Editor.exportSequence() }
        }
    }

    footer: StatusBar {}

    /* ---- the docks ---- */

    /* As the Broadcaster's, with the same files: areas left and right of the
     * program monitor, and one below for the whole width. The docks are made
     * once, in dockHolder; DockManager puts them in the areas. */
    SplitView {
        id: workspace
        enabled: !startScreen.visible
        anchors.fill: parent
        anchors.margins: 8
        orientation: Qt.Vertical
        handle: PanelHandle {}
        onResizingChanged: if (!resizing) dockManager.sizesChanged()
        SplitView {
            id: upper
            SplitView.fillHeight: true
            SplitView.minimumHeight: 220
            handle: PanelHandle {}
            onResizingChanged: if (!resizing) dockManager.sizesChanged()
            DockArea { id: leftArea; orientation: Qt.Vertical; SplitView.minimumWidth: 240; onResizingChanged: if (!resizing) dockManager.sizesChanged() }
            Panel {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 420
                title: Editor.sequence.name ? qsTr("Program: %1").arg(Editor.sequence.name) : qsTr("Program")
                actions: VisionLabel {
                    visible: Editor.problems.length > 0
                    height: 24
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("%n problem(s)", "", Editor.problems.length)
                    color: Theme.warning
                    HoverHandler { id: problemHover }
                    ToolTip.visible: problemHover.hovered
                    ToolTip.text: Editor.problems.join("\n")
                }
                toolbar: [
                    IconButton { iconName: "multiview"; tip: qsTr("Cameras of the multicam clip"); keys: Commands.shown.multicamView; checked: Editor.multicamView; onClicked: Editor.multicamView = !Editor.multicamView },
                    IconButton { iconName: "arrows-shuffle"; tip: qsTr("Automatic cameras…"); onClicked: window.autoCameras() },
                    IconButton { iconName: "fit"; tip: qsTr("Handles on the chosen clip"); checked: programPanel.handles; onClicked: programPanel.handles = !programPanel.handles },
                    IconButton { iconName: "stretch"; tip: qsTr("Safe areas"); checked: programPanel.guides; onClicked: programPanel.guides = !programPanel.guides },
                    IconButton { iconName: "center-h"; tip: Editor.hasReference ? qsTr("Compare with the kept picture") : qsTr("Keep this picture to compare"); checked: programPanel.compare && Editor.hasReference; onClicked: Editor.hasReference ? window.compare() : window.keepReference() },
                    IconButton { iconName: "photo"; tip: qsTr("Save this picture…"); keys: Commands.shown.saveFrame; onClicked: window.saveFrame() }
                ]
                ProgramPanel { id: programPanel; anchors.fill: parent; }
            }
            DockArea { id: rightArea; orientation: Qt.Vertical; SplitView.minimumWidth: 240; onResizingChanged: if (!resizing) dockManager.sizesChanged() }
        }
        DockArea { id: bottomArea; orientation: Qt.Horizontal; SplitView.minimumHeight: 160; onResizingChanged: if (!resizing) dockManager.sizesChanged() }
    }
    Item {
        id: dockHolder
        visible: false
        Panel { id: sourceDock; dockId: "source"; title: qsTr("Source"); SourcePanel { id: sourcePanel; anchors.fill: parent; onChannelsRequested: window.channels([Editor.source.id]) } }
        Panel { id: clipDock; dockId: "clip"; title: qsTr("Clip"); ClipPanel { anchors.fill: parent; onChannelsRequested: window.channels([]); onPasteRequested: window.pasteAttributes(); onColorRequested: (anchor, value, title, done) => colorPopup.choose(anchor, value, done, false, title) } }
        Panel { id: mixerDock; dockId: "mixer"; title: qsTr("Audio mixer"); MixerPanel { anchors.fill: parent; levels: window.levels; onEffectsRequested: (track, name) => effectsWindow.openAt(track, name) } }
        Panel {
            id: projectDock; dockId: "project"; title: qsTr("Project")
            toolbar: [
                IconButton { iconName: "remove"; tip: qsTr("Remove"); enabled: projectPanel.chosen.length > 0; onClicked: projectPanel.removeChosen() },
                ViewButton { id: projectView; setting: "projectList" },
                IconButton { iconName: "file-import"; tip: qsTr("Import"); keys: Commands.shown.import; onClicked: projectPanel.importFiles() },
                IconButton { id: newButton; iconName: "add"; tip: qsTr("New"); onClicked: projectPanel.openNew(newButton) }
            ]
            ProjectPanel {
                id: projectPanel
                anchors.fill: parent
                viewMode: projectView.mode; viewSize: projectView.size
                onMulticamRequested: (media) => multicamDialog.show(media)
                onMontageRequested: (media) => montageDialog.show(media)
                onChannelsRequested: (media) => window.channels(media)
                onNameRequested: (title, value, done) => window.ask(title, value, done)
                onNewSequenceRequested: window.newSequence()
                onColorRequested: (anchor, value, done) => colorPopup.choose(anchor, value, done, false, qsTr("Colour"))
            }
        }
        Panel { id: graphicsDock; dockId: "graphics"; title: qsTr("Graphics"); 
            toolbar: [
                ViewButton { id: graphicsView; setting: "graphicsList" },
                IconButton { visible: graphicsPanel.page < 2; iconName: "refresh"; tip: qsTr("Read them again"); enabled: !Editor.templatesLoading; onClicked: Editor.loadTemplates() }
            ]
            GraphicsPanel { id: graphicsPanel; anchors.fill: parent; viewMode: graphicsView.mode; viewSize: graphicsView.size }
        }
        Panel { id: textsDock; dockId: "texts"; title: qsTr("Texts"); TextsPanel { anchors.fill: parent } }
        Panel { id: effectsDock; dockId: "effects"; title: qsTr("Effects"); EffectsPanel { anchors.fill: parent } }
        Panel {
            id: captionsDock; dockId: "captions"; title: qsTr("Captions")
            toolbar: [
                IconButton { iconName: "palette"; tip: qsTr("How they look"); checked: captionsPanel.styling; onClicked: captionsPanel.styling = !captionsPanel.styling },
                IconButton { iconName: "visible"; tip: qsTr("Show the captions"); checked: Editor.captionsShown; onClicked: Editor.captionsShown = !Editor.captionsShown },
                IconButton { iconName: "file-import"; tip: qsTr("Import subtitles…"); onClicked: window.importCaptions() },
                IconButton { iconName: "file-export"; tip: qsTr("Export subtitles…"); enabled: Editor.captions.length > 0; onClicked: window.exportCaptions() },
                IconButton { iconName: "scissors"; tip: qsTr("Split the caption at the playhead"); onClicked: Editor.splitCaption() },
                IconButton { iconName: "add"; tip: qsTr("Add a caption"); keys: Commands.shown.addCaption; onClicked: window.addCaption() }
            ]
            CaptionsPanel { id: captionsPanel; anchors.fill: parent; onColorRequested: (anchor, value, title, done) => colorPopup.choose(anchor, value, done, false, title) }
        }
        Panel {
            id: markersDock; dockId: "markers"; title: qsTr("Markers")
            toolbar: [
                IconButton { iconName: "copy"; tip: qsTr("Copy as YouTube chapters"); onClicked: Editor.copyChapters() },
                IconButton { iconName: "file-export"; tip: qsTr("Export the markers…"); onClicked: window.exportMarkers() },
                IconButton { iconName: "add"; tip: qsTr("Add a marker"); keys: Commands.shown.addMarker; onClicked: Editor.addMarker() }
            ]
            MarkersPanel { anchors.fill: parent; onMarkerRequested: (marker) => markerDialog.show(marker) }
        }
        Panel { id: historyDock; dockId: "history"; title: qsTr("History"); HistoryPanel { anchors.fill: parent } }
        Panel { id: scopesDock; dockId: "scopes"; title: qsTr("Scopes"); ScopesPanel { anchors.fill: parent } }
        Panel {
            id: timelineDock; dockId: "timeline"; title: qsTr("Timeline")
            toolbar: [
                IconButton { id: clipsButton; iconName: "view-thumbs"; tip: qsTr("What the clips show"); onClicked: clipsMenu.popup(clipsButton, 0, clipsButton.height) },
                IconButton { iconName: "magnet"; tip: qsTr("Snap"); keys: Commands.shown.snap; checked: Editor.snapping; onClicked: Editor.snapping = !Editor.snapping },
                IconButton { iconName: "link"; tip: qsTr("Choose linked picture and sound together"); keys: Commands.shown.linking; checked: Editor.linking; onClicked: Editor.linking = !Editor.linking },
                IconButton { iconName: "source-title"; tip: qsTr("Add text"); keys: Commands.shown.addText; onClicked: Editor.addText() },
                IconButton { iconName: "record"; tip: Editor.recording ? qsTr("Stop recording") : qsTr("Record a voice over"); keys: Commands.shown.record; checked: Editor.recording; onClicked: Editor.record() },
                IconButton { iconName: "star"; tip: qsTr("Add a marker"); keys: Commands.shown.addMarker; onClicked: Editor.addMarker() },
                IconButton { iconName: "settings"; tip: qsTr("Sequence settings…"); onClicked: window.sequenceSettings() }
            ]
            TimelinePanel {
                id: timelinePanel
                anchors.fill: parent
                levels: window.levels
                onClipMenuRequested: clipMenu.popup(timelinePanel)
                onMarkerRequested: (marker) => markerDialog.show(marker)
                onSequenceSettingsRequested: window.sequenceSettings()
                onCaptionRequested: (id) => { dockManager.bring("captions"); Editor.caption = id; Qt.callLater(() => captionsPanel.edit(id)) }
                onNameRequested: (title, value, done) => window.ask(title, value, done)
            }
        }
    }
    DockManager {
        id: dockManager
        programName: "Flux Vision"
        ownDocks: ({
            names: { source: qsTr("Source"), clip: qsTr("Clip"), mixer: qsTr("Audio mixer"), project: qsTr("Project"),
                     graphics: qsTr("Graphics"), texts: qsTr("Texts"), effects: qsTr("Effects"), timeline: qsTr("Timeline"),
                     captions: qsTr("Captions"), markers: qsTr("Markers"), history: qsTr("History"), scopes: qsTr("Scopes") },
            icons: { source: "source-media", clip: "settings", mixer: "volume", project: "folder",
                     graphics: "source-title", texts: "rename", effects: "filter", timeline: "playlist",
                     captions: "teleprompter", markers: "star", history: "clock", scopes: "scopes" },
            fill: ["timeline", "source", "clip", "project", "graphics", "texts", "effects", "mixer", "captions", "markers", "history", "scopes"],
            beside: { captions: "project", texts: "graphics", markers: "effects", history: "effects", scopes: "clip" },
            layout: {
                areas: { left: [window.tabs(["source", "clip", "mixer", "scopes"])], right: [],
                         bottom: [window.tabs(["project", "graphics", "texts", "effects", "captions", "markers", "history"]), window.tabs(["timeline"])] },
                hidden: ["captions", "markers", "history", "scopes"], windows: [],
                sizes: { left: 640, right: 380, bottom: 420, cross: {}, docks: { project: 430, timeline: 1100 } }
            }
        })
        docks: ({ source: sourceDock, clip: clipDock, mixer: mixerDock, project: projectDock, graphics: graphicsDock, texts: textsDock,
                  effects: effectsDock, timeline: timelineDock,
                  captions: captionsDock, markers: markersDock, history: historyDock, scopes: scopesDock })
        areas: ({ left: leftArea, right: rightArea, bottom: bottomArea })
        centre: workspace
        workspace: upper
        holder: dockHolder
        mainWindow: window
        ready: window.shown
        shortcutCommands: Commands.list
        shortcutKeys: Commands.byId
        shortcutsPaused: Commands.capturing || startScreen.visible
        onShortcutUndoRedo: (again) => again ? Editor.redo() : Editor.undo()
        onWindowMade: (win) => Editor.shareDevice(win)
    }
    function tabs(ids) { return { docks: ids, current: ids[0], tabs: "both", tabPosition: "top", stacked: false } }
    Binding { target: Commands; property: "chosen"; value: dockManager.hotkeyOverrides }
    Connections { target: Commands; function onKeysChosen(id, keys) { dockManager.setHotkey(id, keys) } }
    LayoutMenu { id: layoutMenu; manager: dockManager; studio: false; webDocks: false; onHotkeysRequested: window.openSettings("keys") }

    StartScreen { id: startScreen; anchors.fill: parent; visible: false; app: window; onDone: visible = false }

    /* A choice in the timeline shows its values, in place of the source. */
    Connections {
        target: Editor
        function onSelectionChanged() {
            const group = dockManager.groupOf("clip")
            if (Editor.form.length > 0 && !Editor.sourcePlaying && group && group.current === "source" && !dockManager.isHidden("clip"))
                dockManager.bring("clip")
        }
    }

    ClipMenu { id: clipMenu; app: window }
    ClipsMenu { id: clipsMenu }
    FluxColorPopup { id: colorPopup }

    /* ---- messages ---- */

    Rectangle {
        id: toast
        property bool problem: false
        function show(text, isProblem) { words.text = text; problem = isProblem; opacity = 1; hide.interval = isProblem ? 7000 : 3500; hide.restart() }
        parent: Overlay.overlay
        z: 1000
        anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
        anchors.bottom: parent ? parent.bottom : undefined
        anchors.bottomMargin: 40
        width: Math.min(words.implicitWidth + 32, 720)
        height: words.height + 20
        radius: Theme.radius
        color: Theme.raised
        border.color: problem ? Theme.live : Theme.borderStrong
        opacity: 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Text { id: words; anchors.centerIn: parent; width: Math.min(implicitWidth, 688); wrapMode: Text.WordWrap; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
        TapHandler { onTapped: toast.opacity = 0 }
        Timer { id: hide; onTriggered: toast.opacity = 0 }
    }

    /* ---- dialogs ---- */

    FileDialog {
        id: openDialog
        title: qsTr("Open project")
        nameFilters: [qsTr("Flux Vision projects (*.fxvp)")]
        onAccepted: Editor.open(selectedFile)
    }
    FileDialog {
        id: saveDialog
        property var then: null
        title: qsTr("Save project")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "fxvp"
        nameFilters: [qsTr("Flux Vision projects (*.fxvp)")]
        onAccepted: if (Editor.saveAs(selectedFile) && then) then()
    }
    FileDialog {
        id: frameDialog
        title: qsTr("Save this picture")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "png"
        nameFilters: [qsTr("Pictures (*.png *.jpg)")]
        onAccepted: Editor.saveFrame(selectedFile)
    }
    FileDialog {
        id: exchangeDialog
        title: qsTr("Export for other programs")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "xml"
        nameFilters: [qsTr("Final Cut Pro 7 XML, for Premiere and Resolve (*.xml)"), qsTr("Edit list, first video track only (*.edl)")]
        onAccepted: Editor.exportExchange(selectedFile)
    }
    FolderDialog { id: collectDialog; title: qsTr("Where to put the project's folder"); onAccepted: Editor.collect(selectedFolder) }
    FileDialog { id: captionsIn; title: qsTr("Import subtitles"); nameFilters: [qsTr("Subtitles (*.srt *.vtt)")]; onAccepted: { dockManager.bring("captions"); Editor.importCaptions(selectedFile) } }
    FileDialog { id: captionsOut; title: qsTr("Export subtitles"); fileMode: FileDialog.SaveFile; defaultSuffix: "srt"; nameFilters: ["SubRip (*.srt)", "WebVTT (*.vtt)"]; onAccepted: Editor.exportCaptions(selectedFile) }
    FileDialog { id: markersOut; title: qsTr("Export the markers"); fileMode: FileDialog.SaveFile; defaultSuffix: "csv"; nameFilters: [qsTr("Tables (*.csv)")]; onAccepted: Editor.exportMarkers(selectedFile) }
    FluxDialog {
        id: unsavedDialog
        property var then: null
        title: qsTr("The project is not saved")
        acceptText: qsTr("Save")
        width: 420
        contentItem: ColumnLayout {
            spacing: 12
            VisionLabel { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Do you want to save the changes to “%1”?").arg(Editor.projectName || qsTr("Untitled")) }
            FluxButton { compact: true; iconName: "remove"; text: qsTr("Do not save"); onClicked: { unsavedDialog.close(); unsavedDialog.then() } }
        }
        onAccepted: {
            if (Editor.projectPath === "") window.saveAs(then)
            else if (Editor.save()) then()
        }
    }
    FluxDialog {
        id: recoverDialog
        property bool kept: false
        title: qsTr("A project that was not saved")
        acceptText: qsTr("Open it")
        rejectText: qsTr("Later")
        width: 440
        contentItem: ColumnLayout {
            spacing: 12
            VisionLabel { id: recoverText; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            FluxButton { compact: true; iconName: "remove"; text: qsTr("Throw it away"); onClicked: { Editor.dropRecovered(); recoverDialog.close(); recoverDialog.kept = false } }
        }
        onAboutToShow: recoverText.text = qsTr("Flux Vision closed without saving. There is a copy from %1.").arg(Editor.recovered())
        onAccepted: { Editor.openRecovered(); kept = false }
        onRejected: kept = true
    }
    FluxDialog {
        id: nameDialog
        property var done: null
        acceptEnabled: nameField.text.trim() !== ""
        function show(what, value, then) { title = what; done = then; nameField.text = value; open(); nameField.forceActiveFocus(); nameField.selectAll() }
        contentItem: FormField { id: nameField; onAccepted: if (nameDialog.acceptEnabled) nameDialog.accept() }
        onAccepted: done(nameField.text.trim())
    }
    SequenceDialog { id: sequenceDialog }
    SpeedDialog { id: speedDialog }
    MulticamDialog { id: multicamDialog }
    AutoCamerasDialog { id: autoCamerasDialog }
    SilenceDialog { id: silenceDialog }
    GainDialog { id: gainDialog }
    ChannelsDialog { id: channelsDialog }
    PasteDialog { id: pasteDialog }
    DuckDialog { id: duckDialog }
    ShotsDialog { id: shotsDialog }
    ReframeDialog { id: reframeDialog }
    MontageDialog { id: montageDialog }
    MarkerDialog { id: markerDialog }
    SettingsWindow { id: settingsWindow; transientParent: window }
    TrackEffectsWindow { id: effectsWindow; transientParent: window }

    /* ---- keys ---- */

    Instantiator {
        model: Commands.list
        delegate: Shortcut {
            required property var modelData
            sequences: (Commands.byId[modelData.id] || {}).keys || []
            autoRepeat: modelData.repeats
            enabled: !Commands.capturing && (!startScreen.visible || modelData.group === "file")
            onActivated: modelData.run()
        }
    }
}
