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
    readonly property bool onSource: upperLeft.current === 0 && sourcePanel.activeFocus

    /* ---- what the menus and the keys ask for ---- */

    function newSequence() { sequenceDialog.show(true) }
    function sequenceSettings() { sequenceDialog.show(false) }
    function openProject() { leave(() => openDialog.open()) }
    function saveAs(then) { saveDialog.then = then || null; saveDialog.open() }
    function importFiles() { lowerLeft.current = 0; projectPanel.importFiles() }
    function saveFrame() { frameDialog.open() }
    function openSettings(page) { settingsWindow.openAt(page) }
    function autoCameras() { autoCamerasDialog.show() }
    function montage(media) { montageDialog.show(media) }
    function silence() { silenceDialog.open() }
    function speed() { speedDialog.show() }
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
        AppSettings.setValue("layout", { upper: upper.height / Math.max(1, vertical.height), left: upperLeft.width / Math.max(1, upper.width), project: lowerLeft.width / Math.max(1, lower.width) })
        settingsWindow.close()
        effectsWindow.close()
        /* A recovery copy that was not opened stays for the next time. */
        if (!recoverDialog.visible && !recoverDialog.kept)
            Editor.dropRecovered()
    }
    Component.onCompleted: if (Editor.recovered() !== "") recoverDialog.open()

    Connections {
        target: Editor
        function onMessage(text, problem) { toast.show(text, problem) }
        function onAskedToSave() { window.saveAs() }
        function onShowMedia() { lowerLeft.current = 0 }
        function onShowSource() { upperLeft.current = 0; sourcePanel.forceActiveFocus() }
    }
    Timer { interval: 40; repeat: true; running: window.visible; onTriggered: window.levels = Editor.meters() }

    /* ---- the header ---- */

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
            Image { source: "qrc:/flux-vision-icon.svg"; sourceSize: Qt.size(28, 28); Layout.preferredWidth: 28; Layout.preferredHeight: 28 }
            Text { text: "Flux Vision"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: Theme.titleFontSize; font.weight: Font.Bold }
            MainMenu { app: window; Layout.leftMargin: 6 }
            IconButton { iconName: "undo"; tip: Editor.undoText ? qsTr("Undo: %1").arg(Editor.undoText) : qsTr("Undo"); keys: "Ctrl+Z"; enabled: Editor.undoText !== ""; onClicked: Editor.undo() }
            IconButton { iconName: "redo"; tip: Editor.redoText ? qsTr("Redo: %1").arg(Editor.redoText) : qsTr("Redo"); keys: "Ctrl+Shift+Z"; enabled: Editor.redoText !== ""; onClicked: Editor.redo() }
            Item { Layout.fillWidth: true }
            /* Work going on */
            RowLayout {
                visible: !!Editor.task.title
                spacing: 8
                Label { text: Editor.task.title || ""; color: Theme.muted; Layout.maximumWidth: 260 }
                Rectangle {
                    Layout.preferredWidth: 130; Layout.preferredHeight: 6
                    radius: Theme.r(3)
                    color: Theme.input
                    clip: true
                    Rectangle {
                        id: bar
                        readonly property real progress: Editor.task.progress !== undefined ? Editor.task.progress : -1
                        property real at: 0
                        width: progress < 0 ? 36 : parent.width * Math.min(1, progress)
                        x: progress < 0 ? at * (parent.width - width) : 0
                        height: parent.height
                        radius: parent.radius
                        color: Theme.accent
                        SequentialAnimation on at { running: bar.progress < 0 && !!Editor.task.title; loops: Animation.Infinite; NumberAnimation { from: 0; to: 1; duration: 900 } NumberAnimation { from: 1; to: 0; duration: 900 } }
                    }
                }
                IconToggle { name: "close"; onClicked: Editor.cancelTask() }
            }
            Rectangle {
                Layout.preferredWidth: Math.min(chip.implicitWidth + 24, 320)
                Layout.preferredHeight: 34
                radius: Theme.radius
                color: chipHover.hovered ? Theme.hover : Theme.input
                border.color: chipHover.hovered ? Theme.borderStrong : Theme.border
                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: Editor.save() }
                ToolTip.visible: chipHover.hovered
                ToolTip.delay: 500
                ToolTip.text: Editor.projectPath || qsTr("Not saved yet")
                Row {
                    id: chip
                    anchors.centerIn: parent
                    spacing: 8
                    FluxIcon { name: "folder"; size: 18; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        Text { text: Theme.capitals(qsTr("Project")); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.tinyFontSize + 1; font.capitalization: Font.AllUppercase; font.letterSpacing: 0.6 }
                        Label { text: (Editor.projectName || qsTr("Untitled")) + (Editor.modified ? " *" : ""); color: Theme.bright; font.weight: Font.DemiBold; width: Math.min(implicitWidth, 240) }
                    }
                }
            }
            FluxButton { iconName: "encode"; text: qsTr("Export"); tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent; focusPolicy: Qt.NoFocus; onClicked: Editor.exportSequence() }
            IconButton { iconName: "settings"; tip: qsTr("Settings"); onClicked: window.openSettings("general") }
        }
    }

    /* ---- the panels ---- */

    readonly property var layout: AppSettings.values.layout || ({})
    SplitView {
        id: vertical
        anchors.fill: parent
        anchors.margins: 8
        orientation: Qt.Vertical
        handle: PanelHandle {}
        SplitView {
            id: upper
            SplitView.preferredHeight: vertical.height * (window.layout.upper || 0.52)
            SplitView.minimumHeight: 220
            handle: PanelHandle {}
            TabPanel {
                id: upperLeft
                SplitView.preferredWidth: upper.width * (window.layout.left || 0.42)
                SplitView.minimumWidth: 320
                titles: [qsTr("Source"), qsTr("Clip"), qsTr("Audio mixer")]
                SourcePanel { id: sourcePanel }
                ClipPanel { onColorRequested: (anchor, value, title, done) => colorPopup.choose(anchor, value, done, false, title) }
                MixerPanel { levels: window.levels; onEffectsRequested: (track, name) => effectsWindow.openAt(track, name) }
            }
            TabPanel {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 420
                titles: [Editor.sequence.name ? qsTr("Program: %1").arg(Editor.sequence.name) : qsTr("Program")]
                actions: Label {
                    visible: Editor.problems.length > 0
                    height: 24
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("%n problem(s)", "", Editor.problems.length)
                    color: Theme.warning
                    HoverHandler { id: problemHover }
                    ToolTip.visible: problemHover.hovered
                    ToolTip.text: Editor.problems.join("\n")
                }
                ProgramPanel { id: programPanel; onAutoCamerasRequested: window.autoCameras(); onSaveFrameRequested: window.saveFrame() }
            }
        }
        SplitView {
            id: lower
            SplitView.fillHeight: true
            SplitView.minimumHeight: 200
            handle: PanelHandle {}
            TabPanel {
                id: lowerLeft
                SplitView.preferredWidth: lower.width * (window.layout.project || 0.27)
                SplitView.minimumWidth: 280
                titles: [qsTr("Project"), qsTr("Graphics"), qsTr("Effects")]
                ProjectPanel {
                    id: projectPanel
                    onMulticamRequested: (media) => multicamDialog.show(media)
                    onMontageRequested: (media) => montageDialog.show(media)
                    onNameRequested: (title, value, done) => nameDialog.show(title, value, done)
                    onNewSequenceRequested: window.newSequence()
                    onColorRequested: (anchor, value, done) => colorPopup.choose(anchor, value, done, false, qsTr("Colour"))
                }
                GraphicsPanel {}
                EffectsPanel {}
            }
            TimelinePanel {
                id: timelinePanel
                SplitView.fillWidth: true
                SplitView.minimumWidth: 480
                levels: window.levels
                onClipMenuRequested: clipMenu.popup()
                onMarkerRequested: (marker) => markerDialog.show(marker)
                onSequenceSettingsRequested: window.sequenceSettings()
                onNameRequested: (title, value, done) => nameDialog.show(title, value, done)
            }
        }
    }

    /* A choice in the timeline shows its values, unless the mixer is wanted. */
    Connections {
        target: Editor
        function onSelectionChanged() { if (Editor.form.length > 0 && upperLeft.current === 0 && !Editor.sourcePlaying) upperLeft.current = 1 }
    }

    ClipMenu { id: clipMenu; app: window }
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
        anchors.bottomMargin: 24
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
    FluxDialog {
        id: unsavedDialog
        property var then: null
        title: qsTr("The project is not saved")
        acceptText: qsTr("Save")
        width: 420
        contentItem: ColumnLayout {
            spacing: 12
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Do you want to save the changes to “%1”?").arg(Editor.projectName || qsTr("Untitled")) }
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
            Label { id: recoverText; Layout.fillWidth: true; wrapMode: Text.WordWrap }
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
    MontageDialog { id: montageDialog }
    MarkerDialog { id: markerDialog }
    SettingsWindow { id: settingsWindow; transientParent: window }
    TrackEffectsWindow { id: effectsWindow; transientParent: window }

    /* ---- keys ---- */

    component Key: Shortcut { autoRepeat: false }
    Key { sequence: "Ctrl+Alt+N"; onActivated: window.leave(() => Editor.newProject()) }
    Key { sequence: "Ctrl+N"; onActivated: window.newSequence() }
    Key { sequence: "Ctrl+O"; onActivated: window.openProject() }
    Key { sequence: "Ctrl+S"; onActivated: Editor.save() }
    Key { sequence: "Ctrl+Shift+S"; onActivated: window.saveAs() }
    Key { sequence: "Ctrl+I"; onActivated: window.importFiles() }
    Key { sequence: "Ctrl+M"; onActivated: Editor.exportSequence() }
    Key { sequence: "Ctrl+Shift+E"; onActivated: window.saveFrame() }
    Key { sequence: "F1"; onActivated: window.openSettings("keys") }
    Shortcut { sequence: "Ctrl+Z"; onActivated: Editor.undo() }
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; onActivated: Editor.redo() }
    Key { sequence: "Ctrl+X"; onActivated: Editor.copy(true) }
    Key { sequence: "Ctrl+C"; onActivated: Editor.copy(false) }
    Key { sequence: "Ctrl+V"; onActivated: Editor.paste(false) }
    Key { sequence: "Ctrl+Shift+V"; onActivated: Editor.paste(true) }
    Key { sequence: "Ctrl+Alt+V"; onActivated: Editor.pasteAttributes() }
    Key { sequences: ["Delete", "Backspace"]; enabled: !projectPanel.listFocused; onActivated: Editor.removeSelected(false) }
    Key { sequences: ["Shift+Delete", "Shift+Backspace"]; onActivated: Editor.removeSelected(true) }
    Key { sequence: "Ctrl+A"; enabled: !projectPanel.listFocused; onActivated: Editor.selectAll() }
    Key { sequence: "Ctrl+Shift+A"; onActivated: Editor.selectAll("none") }

    Key { sequence: "Space"; onActivated: window.onSource ? Editor.toggleSource() : Editor.togglePlay() }
    Key { sequence: "J"; onActivated: Editor.shuttle(-1) }
    Key { sequence: "K"; onActivated: Editor.shuttle(0) }
    Key { sequence: "L"; onActivated: Editor.shuttle(1) }
    Key { sequence: "Shift+K"; onActivated: Editor.playAround() }
    Key { sequence: "Ctrl+Shift+Space"; onActivated: Editor.playInOut() }
    Shortcut { sequence: "Left"; onActivated: window.onSource ? Editor.stepSource(-1) : Editor.step(-1) }
    Shortcut { sequence: "Right"; onActivated: window.onSource ? Editor.stepSource(1) : Editor.step(1) }
    Shortcut { sequence: "Shift+Left"; onActivated: window.onSource ? Editor.stepSource(-5) : Editor.step(-5) }
    Shortcut { sequence: "Shift+Right"; onActivated: window.onSource ? Editor.stepSource(5) : Editor.step(5) }
    Shortcut { sequence: "Up"; onActivated: Editor.goEdit(-1) }
    Shortcut { sequence: "Down"; onActivated: Editor.goEdit(1) }
    Key { sequence: "Home"; onActivated: Editor.goStart() }
    Key { sequence: "End"; onActivated: Editor.goEnd() }
    Shortcut { sequence: "Alt+Left"; onActivated: Editor.nudge(-1) }
    Shortcut { sequence: "Alt+Right"; onActivated: Editor.nudge(1) }
    Shortcut { sequence: "Alt+Shift+Left"; onActivated: Editor.nudge(-5) }
    Shortcut { sequence: "Alt+Shift+Right"; onActivated: Editor.nudge(5) }

    Key { sequence: "I"; onActivated: window.onSource ? Editor.markSource("in") : Editor.mark("in") }
    Key { sequence: "O"; onActivated: window.onSource ? Editor.markSource("out") : Editor.mark("out") }
    Key { sequence: "X"; onActivated: Editor.mark("clip") }
    Key { sequence: "Ctrl+Shift+X"; onActivated: window.onSource ? Editor.markSource("clear") : Editor.mark("clear") }
    Key { sequence: ","; onActivated: Editor.putSource(true) }
    Key { sequence: "."; onActivated: Editor.putSource(false) }
    Key { sequence: ";"; onActivated: Editor.lift(false) }
    Key { sequence: "'"; onActivated: Editor.lift(true) }
    Key { sequence: "Ctrl+K"; onActivated: Editor.razorHere(false) }
    Key { sequence: "Ctrl+Shift+K"; onActivated: Editor.razorHere(true) }
    Key { sequence: "Q"; onActivated: Editor.trimHere(true, true) }
    Key { sequence: "W"; onActivated: Editor.trimHere(false, true) }
    Key { sequence: "Ctrl+D"; onActivated: Editor.addTransition("", false) }
    Key { sequence: "Ctrl+Shift+D"; onActivated: Editor.addTransition("", true) }
    Key { sequence: "Ctrl+R"; onActivated: window.speed() }
    Key { sequence: "Ctrl+L"; onActivated: Editor.link(!Editor.clip.linked) }
    Key { sequence: "Shift+E"; onActivated: Editor.toggleEnabled() }
    Key { sequence: "Shift+F"; onActivated: Editor.showInProject() }
    Key { sequence: "M"; onActivated: Editor.addMarker() }
    Key { sequence: "Shift+M"; onActivated: Editor.goMarker(1) }
    Key { sequence: "Ctrl+Shift+M"; onActivated: Editor.goMarker(-1) }
    Key { sequence: "S"; onActivated: Editor.snapping = !Editor.snapping }
    Key { sequence: "Shift+L"; onActivated: Editor.linking = !Editor.linking }
    Key { sequence: "Shift+0"; onActivated: Editor.multicamView = !Editor.multicamView }
    Shortcut { sequences: ["=", "+"]; onActivated: timelinePanel.view.zoomBy(1.4) }
    Shortcut { sequence: "-"; onActivated: timelinePanel.view.zoomBy(1 / 1.4) }
    Key { sequence: "\\"; onActivated: timelinePanel.view.fit() }
    Instantiator { model: timelinePanel.tools; delegate: Shortcut { required property var modelData; sequence: modelData.keys; onActivated: Editor.tool = modelData.id } }
    Instantiator { model: 9; delegate: Shortcut { required property int index; sequence: String(index + 1); onActivated: Editor.switchAngle(index) } }
}
