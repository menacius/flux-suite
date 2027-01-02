import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A source's settings, in a window of its own (double-click a source, or
 * Settings in Properties): its picture, its name and what it shows. Device
 * sources (display, window, camera) choose the device and stop or start.
 * A change opens the source again; the source's layers keep their place. */
FluxWindow {
    id: win
    property int sourceId: 0
    property var info: ({})
    property var choices: []
    readonly property var settings: info.settings || ({})
    readonly property string kindId: info.kindId || ""
    readonly property bool audioKind: kindId === "audio_input" || kindId === "audio_output" || kindId === "audio_app"
    /* The setting that names the device. */
    readonly property string targetKey: kindId === "camera" || kindId === "ndi" || audioKind ? "device" : "target"
    /* Media: where it plays, polled while the window is open. */
    property var media: ({})
    readonly property bool mediaLive: /^[a-z][a-z0-9+.-]*:\/\//i.test(settings.path || "") && !/^file:/i.test(settings.path || "")
    /* More than one file: a playlist. */
    readonly property bool inTurn: (settings.playlist || "").split("\n").filter(x => x.trim() !== "").length > 1
    /* Another file or URL: from its start to its end. */
    function setFile(path) {
        EngineController.setSourceSettings(sourceId, { path: path, "in": "0", out: "0" })
        refresh()
    }
    function fileName(path) { return String(path).replace(/\\/g, "/").split("/").pop() }
    function clock(seconds) { return MediaTime.clock(seconds) }
    /* What it really has: a file without a sound or a picture, a camera or a
     * window with its sound turned off, have no filters for it. */
    readonly property bool hasPicture: info.video === true && media.hasVideo !== false
    readonly property bool hasSound: info.audio === true && media.hasAudio !== false
                                     && !(kindId === "camera" && settings.audio === "none")
                                     && !((kindId === "window" || kindId === "game_capture") && settings.audio === "0")
    /* general, audio or filters */
    property string tab: "general"
    readonly property var tabs: {
        const list = []
        if (!info.audioOnly || info.device)
            list.push(["general", qsTr("Settings")])
        if (info.audio && media.hasAudio !== false)
            list.push(["audio", qsTr("Audio")])
        if (kindId === "media" && !mediaLive && media.hasVideo !== false)
            list.push(["subtitles", qsTr("Subtitles")])
        if (hasPicture || hasSound)
            list.push(["filters", qsTr("Filters")])
        return list
    }
    /* The camera's sound: capture devices to choose from. */
    property var audioInputs: []

    title: qsTr("Source: %1").arg(info.name || "")
    width: 760
    height: 720
    minimumWidth: 620
    minimumHeight: 460

    signal interactRequested(int source)
    function edit(id, page) {
        sourceId = id
        media = {}
        refresh()
        loadChoices()
        tab = page && tabs.some(t => t[0] === page) ? page : (info.audioOnly ? "audio" : "general")
        if (kindId === "title")
            EngineController.refreshMotionTitles()
        if (kindId === "camera")
            audioInputs = OutputController.audioDevices("input").slice(1)
        open()
    }
    function refresh() { info = sourceId > 0 ? EngineController.sourceInfo(sourceId) : ({}) }
    function loadChoices() { choices = info.device ? EngineController.targets(kindId) : [] }
    function set(key, value) {
        const change = {}
        change[key] = String(value)
        EngineController.setSourceSettings(sourceId, change)
        refresh()
    }

    Connections {
        target: EngineController
        function onLayersChanged() { if (win.visible) win.refresh() }
        function onSelectionChanged() { if (win.visible) win.refresh() }
        function onAudioSourcesChanged() { if (win.visible) win.refresh() }
    }
    /* A source removed from every scene is gone: nothing to edit. */
    onInfoChanged: if (visible && sourceId > 0 && info.name === undefined) close()

    component Heading: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        topPadding: 8
    }
    component Hint: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
        Layout.leftMargin: 130
    }
    component Field: TextField {
        id: field
        implicitHeight: 28
        color: Theme.text
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        selectByMouse: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: field.activeFocus ? Theme.accent : Theme.border }
    }

    FileDialog {
        id: imageDialog
        title: qsTr("Choose an image")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.jfif *.bmp *.tif *.tiff *.ico *.heic *.avif *.gif *.webp *.exr)")]
        onAccepted: win.set("path", decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    FileDialog {
        id: mediaDialog
        title: qsTr("Choose a media file")
        nameFilters: [qsTr("Media (*.mp4 *.m4v *.mkv *.mov *.webm *.avi *.ts *.m2ts *.mts *.mxf *.flv *.wmv *.mpg *.mpeg *.ogv *.3gp *.gif *.webp *.mp3 *.wav *.flac *.ogg *.opus *.m4a *.aac *.wma *.aiff *.ac3)"),
                      qsTr("All files (*)")]
        onAccepted: win.setFile(decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    FileDialog {
        id: slidesDialog
        title: qsTr("Add images to the slideshow")
        fileMode: FileDialog.OpenFiles
        nameFilters: imageDialog.nameFilters
        onAccepted: win.setSlides(win.slideFiles.concat(
            selectedFiles.map(f => decodeURIComponent(f.toString().replace(/^file:\/{3}/, "")))))
    }
    FolderDialog {
        id: slidesFolderDialog
        title: qsTr("Choose a folder of images")
        onAccepted: win.set("folder", decodeURIComponent(selectedFolder.toString().replace(/^file:\/{3}/, "")))
    }
    /* Slideshow: the images, in order. */
    readonly property var slideFiles: (settings.files || "").split("\n").map(x => x.trim()).filter(x => x !== "")
    function setSlides(list) {
        EngineController.setSourceSettings(sourceId, {files: list.join("\n")})
        refresh()
    }
    /* Scene: the scenes it can show (not the one being edited). */
    readonly property var sceneChoices: EngineController.scenes.length > 0
        ? EngineController.targets("scene").map(t => ({ id: t.id, label: t.label })) : []
    Timer {
        interval: 250
        repeat: true
        running: win.visible && win.kindId === "media"
        triggeredOnStart: true
        onTriggered: win.media = EngineController.mediaState(win.sourceId)
    }
    /* A camera: the modes it has, and the one it is open in. */
    property var cameraInfo: ({})
    property string cameraText
    readonly property bool customMode: settings.mode === "custom"
    readonly property var cameraModes: cameraInfo.modes || []
    readonly property var cameraSizes: Array.from(new Set(cameraModes.map(m => m.width + "x" + m.height)))
        .sort((a, b) => b.split("x")[0] * b.split("x")[1] - a.split("x")[0] * a.split("x")[1])
    readonly property var sizeModes: cameraModes.filter(m => m.width + "x" + m.height === settings.resolution)
    readonly property var cameraFormats: Array.from(new Set(sizeModes.map(m => m.format)))
    readonly property var cameraRates: Array.from(new Set(sizeModes.filter(m => !settings.videoFormat || m.format === settings.videoFormat)
                                                                   .map(m => rateText(m.fps))))
        .sort((a, b) => Number(b) - Number(a)).map(rate => ({ id: rate, label: rate }))
    function rateText(fps) { return String(Number((fps || 0).toFixed(3))) }
    Timer {
        interval: 700
        repeat: true
        running: win.visible && win.kindId === "camera"
        triggeredOnStart: true
        onTriggered: {
            const now = EngineController.cameraModes(win.sourceId)
            const text = JSON.stringify(now)
            if (text !== win.cameraText) {
                win.cameraText = text
                win.cameraInfo = now
            }
        }
    }
    /* Flux Motion's colour selector; the source follows every edit. */
    FluxColorPopup { id: colorPopup }

    windowContent: ColumnLayout {
        spacing: 0

        /* Name and state; devices stop and restart here. */
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            Layout.bottomMargin: 8
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                FluxIcon { name: win.info.icon || "scene"; size: 18; color: Theme.accentText }
                Field {
                    id: nameField
                    Layout.fillWidth: true
                    onEditingFinished: EngineController.renameSource(win.sourceId, text)
                }
                /* Not while it is being typed in: the info is read again often. */
                Binding { target: nameField; property: "text"; value: win.info.name || ""; when: !nameField.activeFocus }
                FluxButton {
                    visible: win.info.device === true
                    text: win.info.running ? qsTr("Stop") : qsTr("Start")
                    iconName: win.info.running ? "remove" : "check"
                    compact: true
                    tone: win.info.running ? Theme.button : Theme.accent
                    toneHover: win.info.running ? Theme.hover : Theme.accentHover
                    textColor: win.info.running ? Theme.text : Theme.onAccent
                    ToolTip.visible: hovered
                    ToolTip.text: win.info.running ? qsTr("Release the device; the source keeps its place in the scenes")
                                                   : qsTr("The device is free for other programs")
                    onClicked: { EngineController.setSourceRunning(win.sourceId, !win.info.running); win.refresh() }
                }
                FluxButton {
                    visible: win.info.device === true && win.info.running === true
                    iconName: "refresh"
                    compact: true
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Restart")
                    onClicked: EngineController.restartSource(win.sourceId)
                }
            }
            Text {
                Layout.fillWidth: true
                text: (win.info.kind || "") + (win.info.status ? "  ·  " + win.info.status : "")
                color: win.info.health === "bad" ? Theme.live
                     : win.info.running === false || win.info.health === "warn" ? Theme.warning : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                /* A problem is said in full. */
                wrapMode: win.info.health === "warn" || win.info.health === "bad" ? Text.WordWrap : Text.NoWrap
                elide: Text.ElideRight
            }
        }
        FormTabs {
            visible: win.tabs.length > 1
            Layout.leftMargin: 14
            controlled: true
            labels: win.tabs.map(t => t[1])
            current: win.tabs.findIndex(t => t[0] === win.tab)
            onPicked: (i) => win.tab = win.tabs[i][0]
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

        FiltersView {
            visible: win.tab === "filters"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            videoTarget: win.visible && win.tab === "filters" && win.hasPicture ? "video:" + win.sourceId : ""
            audioTarget: win.visible && win.tab === "filters" && win.hasSound ? "audio:" + win.sourceId : ""
            source: win.visible && win.tab === "filters" && win.hasPicture ? win.sourceId : 0
        }

        Flickable {
            id: scroller
            visible: win.tab !== "filters"
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: body.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            /* Each page from its top. */
            Connections {
                target: win
                function onTabChanged() { scroller.contentY = 0 }
            }

            ColumnLayout {
                id: body
                /* Not wider than reads well, in a maximised window. */
                x: Math.max(14, (scroller.width - width) / 2)
                y: 12
                width: Math.min(scroller.width - 28, 960)
                spacing: 8

                /* Sound: the mixer's settings and the sync. */
                ColumnLayout {
                    visible: win.tab === "audio"
                    Layout.fillWidth: true
                    spacing: 8

                    /* Mono comes first: it holds whatever the filters and pan do. */
                    FluxSwitch {
                        text: qsTr("Mono")
                        hint: qsTr("Always heard in mono, whatever the filters do: for a microphone or a mixer heard on one side only.")
                        checked: win.settings.mono === "1"
                        onToggled: (on) => { OutputController.setChannelMono(String(win.sourceId), on); win.refresh() }
                    }
                    SettingRow {
                        label: qsTr("Volume")
                        FluxSlider {
                            id: volumeSlider
                            Layout.fillWidth: true
                            from: -60; to: 12; stepSize: 0.5
                            value: Number(win.settings.volumeDb || 0)
                            onMoved: OutputController.setChannelVolume(String(win.sourceId), value)
                        }
                        Text {
                            text: (volumeSlider.value > 0 ? "+" : "") + volumeSlider.value.toFixed(1) + " dB"
                            color: Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize
                            Layout.preferredWidth: 64
                            horizontalAlignment: Text.AlignRight
                        }
                        FluxButton {
                            readonly property bool muted: win.settings.muted === "1"
                            iconName: muted ? "volume-muted" : "volume"
                            compact: true
                            tone: muted ? Theme.selection : Theme.button
                            ToolTip.visible: hovered; ToolTip.text: muted ? qsTr("Unmute") : qsTr("Mute")
                            onClicked: { OutputController.setChannelMuted(String(win.sourceId), !muted); win.refresh() }
                        }
                    }
                    SettingRow {
                        label: qsTr("Pan")
                        FluxSlider {
                            id: panSlider
                            Layout.fillWidth: true
                            from: -100; to: 100; stepSize: 1
                            value: Number(win.settings.pan || 0)
                            onMoved: { OutputController.setChannelPan(String(win.sourceId), Math.abs(value) < 4 ? 0 : value); win.refresh() }
                            TapHandler { onDoubleTapped: { OutputController.setChannelPan(String(win.sourceId), 0); win.refresh() } }
                        }
                        Text {
                            readonly property real pan: Number(win.settings.pan || 0)
                            text: pan === 0 ? qsTr("Centre") : pan < 0 ? qsTr("L %1").arg(-pan) : qsTr("R %1").arg(pan)
                            color: Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize
                            Layout.preferredWidth: 64
                            horizontalAlignment: Text.AlignRight
                        }
                    }
                    SettingRow {
                        label: qsTr("Monitoring")
                        SettingChoice { icons: ["volume-muted", "headphones", "volume"];
                            Layout.fillWidth: true
                            options: [{id: "off", label: qsTr("Off")}, {id: "only", label: qsTr("Monitor only")}, {id: "both", label: qsTr("Monitor and output")}]
                            value: win.settings.monitor || "off"
                            onChosen: (id) => { OutputController.setChannelMonitor(String(win.sourceId), id); win.refresh() }
                        }
                    }
                    /* The devices it is heard on; they are set in the mixer. */
                    SettingRow {
                        id: monitorRow
                        label: qsTr("Monitored on")
                        readonly property var chosen: (OutputController.channels.find(
                                                           c => c.source === win.sourceId) || {}).monitorOn || []
                        Flow {
                            Layout.fillWidth: true
                            spacing: 12
                            enabled: (win.settings.monitor || "off") !== "off"
                            opacity: enabled ? 1 : 0.5
                            Repeater {
                                model: OutputController.monitors
                                delegate: FormCheck {
                                    required property var modelData
                                    text: modelData.name
                                    checked: monitorRow.chosen.indexOf(modelData.id) >= 0
                                    onToggled: OutputController.setChannelMonitorOn(String(win.sourceId),
                                                                                   modelData.id, checked)
                                }
                            }
                        }
                    }
                    SettingRow {
                        label: qsTr("Sync offset")
                        NumberField {
                            compact: true
                            Layout.preferredWidth: 110
                            suffix: "ms"
                            value: Number(win.settings.audioOffsetMs || 0)
                            onCommitted: (v) => { OutputController.setChannelOffset(String(win.sourceId), v); win.refresh() }
                        }
                        Text { text: qsTr("A positive offset plays the sound later."); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
                        Item { Layout.fillWidth: true }
                    }
                    /* Which tracks it goes to; each output carries one track. */
                    SettingRow {
                        id: trackRow
                        label: qsTr("Tracks")
                        readonly property int mask: win.settings.tracks === undefined ? 63 : Number(win.settings.tracks)
                        Repeater {
                            model: 6
                            delegate: FluxButton {
                                id: trackButton
                                required property int index
                                readonly property bool on: (trackRow.mask & (1 << index)) !== 0
                                text: String(index + 1)
                                compact: true
                                tone: on ? Theme.selection : Theme.button
                                textColor: on ? Theme.bright : Theme.muted
                                ToolTip.visible: hovered; ToolTip.delay: 600
                                ToolTip.text: qsTr("Each output carries one track; the source is heard in the tracks lit here")
                                onClicked: { OutputController.setChannelTracks(String(win.sourceId), trackRow.mask ^ (1 << trackButton.index)); win.refresh() }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    /* Where a camera's sound comes from. */
                    SettingRow {
                        visible: win.kindId === "camera"
                        label: qsTr("Camera sound")
                        SettingChoice { icons: ["audio-input", "volume-muted"]; iconName: "audio-input"
                            Layout.fillWidth: true
                            options: [{id: "auto", label: qsTr("Automatic (the camera's microphone or HDMI)")}, {id: "none", label: qsTr("No sound")}]
                                     .concat(win.audioInputs.map(d => ({id: d.id, label: d.name})))
                            value: win.settings.audio || "auto"
                            missing: qsTr("Device not available")
                            onChosen: (id) => win.set("audio", id)
                        }
                    }
                    Hint {
                        visible: win.kindId === "camera"
                        text: qsTr("The sound is delayed with the picture (Settings → Delay).")
                    }
                    /* A window's sound: its program's, alone. */
                    FluxSwitch {
                        visible: win.kindId === "window"
                        text: qsTr("Capture the window's sound")
                        hint: qsTr("Only the sound of the window's program, not the whole desktop.")
                        checked: (win.settings.audio || "1") === "1"
                        onToggled: (on) => win.set("audio", on ? "1" : "0")
                    }
                }

                /* How its layer in the edited scene mixes with what is under it. */
                SettingRow {
                    id: blendRow
                    /* The selected layer's own, else its first in the scene, as
                     * sourceBlend() has it. The layers and the selected one are
                     * used, not just read: the QML compiler drops a read whose
                     * value goes nowhere, and this would not follow them. */
                    readonly property string current: {
                        const count = EngineController.layers.length
                        const selected = EngineController.layer
                        if (!win.visible || count === 0) return ""
                        return selected.source === win.sourceId ? selected.blend
                                                                : EngineController.sourceBlend(win.sourceId)
                    }
                    visible: win.tab === "general" && win.hasPicture && current !== ""
                    label: qsTr("Blending mode")
                    SettingChoice {
                        Layout.fillWidth: true
                        iconName: "stack-2"
                        options: BlendModes.list
                        value: blendRow.current
                        onChosen: (id) => EngineController.setSourceBlend(win.sourceId, id)
                    }
                }

                /* The picture, as the engine draws the source alone. */
                Rectangle {
                    visible: (win.tab === "general" || win.tab === "subtitles") && win.hasPicture
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(230, width / Math.max(0.3, preview.aspect))
                    color: "#000000"
                    radius: Theme.r(6)
                    border.color: Theme.border
                    SourcePreviewItem {
                        id: preview
                        anchors.fill: parent
                        anchors.margins: 1
                        source: win.visible && (win.tab === "general" || win.tab === "subtitles") ? win.sourceId : 0
                    }
                    Text {
                        visible: !preview.hasPicture
                        anchors.centerIn: parent
                        width: parent.width - 32
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: win.info.status || ""
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                    }
                }

                RowLayout {
                    visible: win.tab === "general" && win.kindId === "media"
                    Layout.fillWidth: true
                    spacing: 6
                    FluxButton {
                        visible: !win.media.live
                        iconName: win.media.paused || win.media.ended ? "play" : "pause"
                        compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: win.media.paused || win.media.ended ? qsTr("Play") : qsTr("Pause")
                        onClicked: EngineController.mediaControl(win.sourceId, win.media.paused || win.media.ended ? "play" : "pause")
                    }
                    FluxButton {
                        visible: (win.media.count || 0) > 1
                        iconName: "previous"
                        compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Previous item")
                        onClicked: EngineController.mediaControl(win.sourceId, "previous")
                    }
                    FluxButton {
                        visible: (win.media.count || 0) > 1
                        iconName: "next"
                        compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Next item")
                        onClicked: EngineController.mediaControl(win.sourceId, "next")
                    }
                    FluxButton {
                        iconName: "restart"
                        compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: win.media.live ? qsTr("Connect again") : qsTr("From the start")
                        onClicked: EngineController.mediaControl(win.sourceId, "restart")
                    }
                    Text {
                        text: win.clock(win.media.position)
                        color: Theme.text
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    FluxSlider {
                        id: seekSlider
                        visible: !win.media.live && (win.media.duration || 0) > 0
                        Layout.fillWidth: true
                        from: 0
                        to: Math.max(0.001, win.media.duration || 0)
                        value: pressed ? value : (win.media.position || 0)
                        onMoved: EngineController.mediaControl(win.sourceId, "seek", value)
                    }
                    Item { visible: !seekSlider.visible; Layout.fillWidth: true }
                    Text {
                        visible: !win.media.live && (win.media.duration || 0) > 0
                        text: win.clock(win.media.duration)
                        color: Theme.muted
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }

                SubtitleOptions {
                    visible: win.tab === "subtitles"
                    Layout.fillWidth: true
                    settings: win.settings
                    media: win.media
                    playlist: win.inTurn
                    onChanged: (key, value) => win.set(key, value)
                }

                /* Which display, window, camera or device. */
                SettingRow {
                    visible: win.tab === "general" && win.info.device === true
                    label: win.kindId === "camera" ? qsTr("Camera") : win.kindId === "audio_app" ? qsTr("Application")
                           : win.audioKind ? qsTr("Device") : win.kindId === "ndi" ? qsTr("NDI source")
                           : win.kindId === "window" ? qsTr("Window")
                           : win.kindId === "game_capture" ? qsTr("Game") : qsTr("Display")
                    SettingChoice {
                        iconName: ({ camera: "source-camera", display: "source-display", window: "source-window",
                                     game_capture: "source-game", ndi: "source-ndi", audio_app: "audio-app", audio_output: "audio-desktop" })[win.kindId]
                                  || "audio-input"
                        Layout.fillWidth: true
                        options: win.choices
                        value: win.settings[win.targetKey] || ""
                        missing: win.choices.length === 0 ? qsTr("Nothing found") : qsTr("Not available (closed or unplugged)")
                        onChosen: (id) => win.set(win.targetKey, id)
                    }
                    FluxButton { iconName: "refresh"; compact: true
                                 ToolTip.visible: hovered; ToolTip.text: qsTr("List again")
                                 onClicked: win.loadChoices() }
                }
                SettingRow {
                    id: asioRow
                    visible: win.tab === "general" && win.kindId === "audio_input" && String(win.settings.device || "").startsWith("asio:")
                    label: qsTr("Channels")
                    readonly property var modes: {
                        const list = []
                        for (let i = 1; i < 32; i += 2)
                            list.push({id: i + "-" + (i + 1), label: qsTr("Inputs %1 and %2 (stereo)").arg(i).arg(i + 1)},
                                      {id: String(i), label: qsTr("Input %1 (mono)").arg(i)}, {id: String(i + 1), label: qsTr("Input %1 (mono)").arg(i + 1)})
                        return list
                    }
                    SettingChoice { iconName: "audio-input";
                        Layout.fillWidth: true
                        options: asioRow.modes
                        value: win.settings.asioChannels || "1-2"
                        onChosen: (id) => win.set("asioChannels", id)
                    }
                }
                Hint {
                    visible: asioRow.visible
                    text: qsTr("While an ASIO device is open here, other programs may not be able to use it. It runs at 48 kHz.")
                }

                /* Game capture: how it gets into the game. */
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "game_capture"
                    text: qsTr("Anti-cheat compatible hook")
                    checked: (win.settings.compatible || "1") === "1"
                    onToggled: (on) => win.set("compatible", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "game_capture"
                    text: qsTr("Capture the game's sound")
                    checked: (win.settings.audio || "1") === "1"
                    onToggled: (on) => win.set("audio", on ? "1" : "0")
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "game_capture"
                    text: qsTr("The mouse pointer is not in the picture. A game run as administrator needs the Broadcaster run as administrator too.")
                }

                /* Capture: the cursor and the format. */
                SettingRow {
                    visible: win.tab === "general" && (win.kindId === "display" || win.kindId === "window")
                    label: qsTr("Colour format")
                    SettingChoice { icons: ["check", "photo", "star"];
                        Layout.fillWidth: true
                        options: [{id: "auto", label: qsTr("Automatic (FP16 on an HDR display)")}, {id: "sdr", label: qsTr("8-bit SDR")}, {id: "fp16", label: qsTr("FP16 HDR")}]
                        value: win.settings.captureFormat || "auto"
                        onChosen: (id) => win.set("captureFormat", id)
                    }
                }
                FluxSwitch {
                    visible: win.tab === "general" && (win.kindId === "display" || win.kindId === "window")
                    text: qsTr("Show the cursor")
                    checked: (win.settings.cursor || "1") === "1"
                    onToggled: (on) => win.set("cursor", on ? "1" : "0")
                }

                /* Cameras: the driver's own windows, as OBS has them. */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera" && win.info.running === true
                    label: qsTr("Driver")
                    FluxButton {
                        iconName: "settings"; text: qsTr("Configure video…"); compact: true
                        ToolTip.visible: hovered; ToolTip.delay: 400
                        ToolTip.text: qsTr("The camera's own settings: brightness, exposure, focus and what else its driver has")
                        onClicked: EngineController.openCameraDialog(win.sourceId, "video")
                    }
                    FluxButton {
                        iconName: "source-camera"; text: qsTr("Configure crossbar…"); compact: true
                        ToolTip.visible: hovered; ToolTip.delay: 400
                        ToolTip.text: qsTr("Which input a capture card reads, if it has more than one")
                        onClicked: EngineController.openCameraDialog(win.sourceId, "crossbar")
                    }
                    Item { Layout.fillWidth: true }
                    FluxButton {
                        iconName: "restart"; text: qsTr("Defaults"); compact: true
                        ToolTip.visible: hovered; ToolTip.delay: 400
                        ToolTip.text: qsTr("The settings below, as they are for a new camera")
                        onClicked: {
                            EngineController.setSourceSettings(win.sourceId, { mode: "auto", resolution: "", fps: "", videoFormat: "",
                                colorSpace: "", colorRange: "", buffering: "", flipV: "0", closeWhenInactive: "0", syncOffsetMs: "0" })
                            win.refresh()
                        }
                    }
                }
                /* The mode it opens in. */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera"
                    label: qsTr("Resolution and FPS")
                    SettingChoice {
                        icons: ["check", "settings"]
                        Layout.fillWidth: true
                        options: [{id: "auto", label: qsTr("Automatic (the best mode for the canvas)")}, {id: "custom", label: qsTr("Custom")}]
                        value: win.customMode ? "custom" : "auto"
                        onChosen: (id) => {
                            const now = win.cameraInfo.mode || {}
                            const change = { mode: id }
                            if (id === "custom" && !win.settings.resolution && now.width > 0)
                                change.resolution = now.width + "x" + now.height
                            EngineController.setSourceSettings(win.sourceId, change)
                            win.refresh()
                        }
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera" && win.customMode
                    label: qsTr("Resolution")
                    SettingChoice {
                        iconName: "stretch"
                        Layout.fillWidth: true
                        options: win.cameraSizes.map(size => ({ id: size, label: size.replace("x", " × ") }))
                        value: win.settings.resolution || ""
                        missing: win.settings.resolution ? win.settings.resolution.replace("x", " × ") + " · " + qsTr("not available") : ""
                        onChosen: (id) => win.set("resolution", id)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera" && win.customMode
                    label: qsTr("FPS")
                    SettingChoice {
                        iconName: "clock"
                        Layout.fillWidth: true
                        options: [{id: "canvas", label: qsTr("As the canvas (%1)").arg(win.cameraInfo.canvasFps || "–")},
                                  {id: "highest", label: qsTr("Highest")}].concat(win.cameraRates)
                        value: win.settings.fps || "canvas"
                        missing: win.settings.fps ? win.settings.fps + " · " + qsTr("not available") : ""
                        onChosen: (id) => win.set("fps", id)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera" && win.customMode
                    label: qsTr("Video format")
                    SettingChoice {
                        iconName: "photo"
                        Layout.fillWidth: true
                        options: [{id: "", label: qsTr("Any")}].concat(win.cameraFormats.map(f => ({ id: f, label: f })))
                        value: win.settings.videoFormat || ""
                        missing: win.settings.videoFormat ? win.settings.videoFormat + " · " + qsTr("not available") : ""
                        onChosen: (id) => win.set("videoFormat", id)
                    }
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "camera" && text !== ""
                    text: {
                        const now = win.cameraInfo.mode || {}
                        return now.width > 0 ? qsTr("Now: %1 × %2 at %3 fps, %4").arg(now.width).arg(now.height).arg(win.rateText(now.fps)).arg(now.format) : ""
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera"
                    label: qsTr("Colour space")
                    SettingChoice {
                        iconName: "palette"
                        Layout.fillWidth: true
                        options: [{id: "", label: qsTr("Default (Rec. 709)")}, {id: "601", label: qsTr("Rec. 601")}, {id: "709", label: qsTr("Rec. 709")}]
                        value: win.settings.colorSpace || ""
                        onChosen: (id) => win.set("colorSpace", id)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera"
                    label: qsTr("Colour range")
                    SettingChoice {
                        iconName: "palette"
                        Layout.fillWidth: true
                        options: [{id: "", label: qsTr("Default (limited)")}, {id: "partial", label: qsTr("Limited (16 – 235)")}, {id: "full", label: qsTr("Full (0 – 255)")}]
                        value: win.settings.colorRange || ""
                        onChosen: (id) => win.set("colorRange", id)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera"
                    label: qsTr("Buffering")
                    SettingChoice {
                        icons: ["link", "unlink"]
                        Layout.fillWidth: true
                        options: [{id: "", label: qsTr("In step with the other cameras")}, {id: "own", label: qsTr("On its own (the least delay for it)")}]
                        value: win.settings.buffering || ""
                        onChosen: (id) => win.set("buffering", id)
                    }
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "camera"
                    text: qsTr("Flip vertically")
                    checked: win.settings.flipV === "1"
                    onToggled: (on) => win.set("flipV", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "camera"
                    text: qsTr("Close the camera when not showing")
                    hint: qsTr("Frees it for other programs while neither the program nor the preview shows it. It takes a moment to come back.")
                    checked: win.settings.closeWhenInactive === "1"
                    onToggled: (on) => win.set("closeWhenInactive", on ? "1" : "0")
                }
                /* Cameras: line it up with the others and with the sound. */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "camera"
                    label: qsTr("Delay")
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: "ms"
                        value: Number(win.settings.syncOffsetMs || 0)
                        onCommitted: (v) => win.set("syncOffsetMs", v)
                    }
                }

                /* A plugin source: the plugin's own numbers. */
                Heading { visible: win.tab === "general" && win.kindId === "plugin"; text: qsTr("Plugin settings") }
                Repeater {
                    model: win.tab === "general" && win.kindId === "plugin" ? (win.info.pluginParams || []) : []
                    delegate: NumberField {
                        required property var modelData
                        Layout.fillWidth: true
                        label: modelData.label
                        suffix: modelData.unit
                        value: modelData.value
                        onCommitted: (v) => win.set(modelData.key, Math.max(modelData.min, Math.min(modelData.max, v)))
                    }
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "plugin"
                    text: (win.info.pluginParams || []).length === 0 && String(win.info.status || "").indexOf(qsTranslate("Engine", "The plugin for %1 is not installed or is turned off").split("%1").pop()) >= 0
                          ? qsTr("Install its plugin, or turn it on in Settings → Plugins, and restart Flux Broadcaster to see this source.")
                          : qsTr("A change starts the source again.")
                }

                /* NDI: the bandwidth and the buffer. */
                Heading { visible: win.tab === "general" && win.kindId === "ndi"; text: qsTr("Reception") }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "ndi"
                    text: qsTr("Low bandwidth")
                    hint: qsTr("The sender's preview stream: smaller and lighter, for a monitor or a multiview.")
                    checked: win.settings.bandwidth === "lowest"
                    onToggled: (on) => win.set("bandwidth", on ? "lowest" : "highest")
                }
                NumberField {
                    visible: win.tab === "general" && win.kindId === "ndi"
                    Layout.fillWidth: true
                    label: qsTr("Buffer")
                    suffix: "ms"
                    value: Number(win.settings.bufferMs || 100)
                    onCommitted: (v) => win.set("bufferMs", Math.max(0, Math.min(2000, v)))
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "ndi"
                    text: qsTr("How long after arriving a picture shows: more absorbs network jitter, less is closer to live.")
                }

                /* Media: what plays and how. */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "media" && !win.inTurn
                    label: qsTr("File or URL")
                    Field {
                        id: pathField
                        Layout.fillWidth: true
                        enabled: !win.inTurn
                        text: win.mediaLive ? (win.settings.path || "") : (win.settings.path || "").replace(/\//g, "\\")
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        ToolTip.visible: hovered && !activeFocus
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("A file, or a stream's URL: srt://, rist://, rtmp://, rtsp://, udp://, http(s):// (rist://@:5000 waits for a sender)")
                        onEditingFinished: {
                            const value = text.trim()
                            if (value !== "" && value !== (win.settings.path || "").replace(/\//g, "\\") && value !== win.settings.path)
                                win.setFile(value)
                        }
                    }
                    FluxButton { text: qsTr("Choose…"); compact: true; enabled: !win.inTurn; onClicked: mediaDialog.open() }
                }
                /* The files, each whole or a section of it. */
                RowLayout {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    Layout.fillWidth: true
                    spacing: 10
                    Text {
                        text: win.inTurn ? qsTr("Playlist") : qsTr("Section")
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        Layout.preferredWidth: 120
                        Layout.topMargin: 6
                        Layout.alignment: Qt.AlignTop
                    }
                    /* One for each source: a section window goes with its file. */
                    Loader {
                        id: playlist
                        Layout.fillWidth: true
                        active: win.visible && win.kindId === "media" && !win.mediaLive
                        sourceComponent: MediaPlaylist {
                            sourceId: win.sourceId
                            settings: win.settings
                            media: win.media
                            onChanged: win.refresh()
                        }
                        Connections {
                            target: win
                            function onSourceIdChanged() { playlist.active = false; playlist.active = Qt.binding(() => win.visible && win.kindId === "media" && !win.mediaLive) }
                        }
                    }
                }
                SettingRow {
                    id: startRow
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    label: qsTr("Starts playing")
                    SettingChoice { icons: ["play", "scene", "cue", "transition"];
                        Layout.fillWidth: true
                        options: [{id: "always", label: qsTr("Immediately")},
                                  {id: "program", label: qsTr("When its scene enters the program")},
                                  {id: "point", label: qsTr("At transition point")},
                                  {id: "transition", label: qsTr("After the transition to the program")}]
                        value: win.settings.start || "always"
                        onChosen: (id) => win.set("start", id)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    label: qsTr("Speed")
                    NumberField {
                        wheelNeedsFocus: true
                        Layout.fillWidth: true
                        suffix: "%"
                        from: 10; to: 400
                        value: Number(win.settings.speed || 100)
                        onCommitted: (v) => win.set("speed", String(Math.round(v)))
                    }
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                             && Number(win.settings.speed || 100) !== 100 && win.media.fileAudio !== false
                    text: qsTr("Keep the pitch of the sound")
                    hint: checked ? qsTr("Voices sound as they are, faster or slower.")
                                  : qsTr("The sound goes higher or lower with the speed, as on a tape.")
                    checked: (win.settings.keepPitch || "1") === "1"
                    onToggled: (on) => win.set("keepPitch", on ? "1" : "0")
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive && win.media.fileVideo !== false
                    label: qsTr("Frame blending")
                    SettingChoice { icons: ["photo", "transition", "source-media"];
                        Layout.fillWidth: true
                        options: [{id: "off", label: qsTr("Off: each picture as it is")},
                                  {id: "blend", label: qsTr("Blend: a mix of the two nearest pictures")},
                                  {id: "smooth", label: qsTr("Smooth: a shorter mix, less ghosting")}]
                        value: win.settings.frameBlend || "off"
                        onChosen: (id) => win.set("frameBlend", id)
                    }
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive && !win.inTurn
                    text: qsTr("Loop")
                    checked: (win.settings.loop || "1") === "1"
                    onToggled: (on) => win.set("loop", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    text: qsTr("Restart playback when source becomes active")
                    hint: checked ? qsTr("Plays from the beginning each time it enters the program.")
                                  : qsTr("Goes on from where it was.")
                    checked: (win.settings.restartOnActive || "1") === "1"
                    onToggled: (on) => win.set("restartOnActive", on ? "1" : "0")
                }
                SettingRow {
                    /* Only for a file with both (or one already left out, to bring it back). */
                    visible: win.tab === "general" && win.kindId === "media" &&
                             ((win.media.fileVideo === true && win.media.fileAudio === true) ||
                              (win.settings.streams || "both") !== "both")
                    label: qsTr("Load")
                    SettingChoice { icons: ["source-media", "photo", "volume"];
                        Layout.fillWidth: true
                        options: [{id: "both", label: qsTr("Video and audio")},
                                  {id: "video", label: qsTr("Video only")},
                                  {id: "audio", label: qsTr("Audio only")}]
                        value: win.settings.streams || "both"
                        onChosen: (id) => win.set("streams", id)
                    }
                }
                Text {
                    visible: win.tab === "general" && win.kindId === "media" && (win.settings.streams || "both") !== "both"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: win.settings.streams === "video" ? qsTr("The audio is not loaded: the source is not in the audio mixer.")
                                                           : qsTr("The video is not loaded: only the sound plays.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize - 1
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    text: qsTr("Close file when inactive")
                    hint: qsTr("Frees the file and its memory while neither the program nor the preview shows it.")
                    checked: win.settings.closeWhenInactive === "1"
                    onToggled: (on) => win.set("closeWhenInactive", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media" && !win.mediaLive
                    text: qsTr("Preload into memory")
                    hint: {
                        const p = win.media.preloaded === undefined ? -1 : win.media.preloaded
                        return p >= 1 ? qsTr("In memory.") : p >= 0 ? qsTr("Loading: %1%").arg(Math.floor(p * 100))
                                      : qsTr("Very large files play from the disk.")
                    }
                    checked: (win.settings.preload || "1") === "1"
                    onToggled: (on) => win.set("preload", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media"
                    text: qsTr("Hardware decoding")
                    checked: (win.settings.hardware || "1") === "1"
                    onToggled: (on) => win.set("hardware", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media"
                    text: qsTr("Show in Media Controls")
                    hint: qsTr("Lists this file in the Media Controls dock.")
                    checked: win.settings.mediaControls !== "0"
                    onToggled: (on) => win.set("mediaControls", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "media"
                    text: qsTr("Time on projectors")
                    hint: qsTr("The projector timers count this file while it is on the program or cued in the preview (Settings → Projectors → Timers).")
                    checked: win.settings.projectorTimer === "1"
                    onToggled: (on) => win.set("projectorTimer", on ? "1" : "0")
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "media" && win.mediaLive
                    label: qsTr("Buffer")
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: "ms"
                        value: Number(win.settings.bufferMs || 200)
                        onCommitted: (v) => win.set("bufferMs", Math.max(0, Math.min(5000, v)))
                    }
                }

                /* Browser: the page, its size, its looks and its sound. */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "browser"
                    label: qsTr("Page")
                    Field {
                        Layout.fillWidth: true
                        text: win.settings.url || ""
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        onEditingFinished: if (text.trim() !== (win.settings.url || "")) win.set("url", text.trim())
                    }
                    FluxButton {
                        iconName: "refresh"; compact: true
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Load the page again")
                        onClicked: EngineController.browserControl(win.sourceId, "refresh")
                    }
                    FluxButton {
                        text: qsTr("Interact"); compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Click and type in the page of the source itself")
                        onClicked: win.interactRequested(win.sourceId)
                    }
                    FluxButton {
                        iconName: "app-window"; compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Open in a window, to sign in or set the page up: the source shares its cookies and loads again when the window closes")
                        onClicked: EngineController.browserControl(win.sourceId, "window")
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "browser"
                    label: qsTr("Size")
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: "px"
                        value: Number(win.settings.width || 1920)
                        onCommitted: (v) => win.set("width", Math.max(16, Math.min(7680, Math.round(v))))
                    }
                    Text { text: "×"; color: Theme.muted; font.pixelSize: Theme.fontSize }
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: "px"
                        value: Number(win.settings.height || 1080)
                        onCommitted: (v) => win.set("height", Math.max(16, Math.min(4320, Math.round(v))))
                    }
                }
                SettingRow {
                    id: browserSound
                    visible: win.tab === "general" && win.kindId === "browser"
                    label: qsTr("Sound")
                    SettingChoice { icons: ["volume", "audio-desktop"];
                        Layout.fillWidth: true
                        options: [{id: "mixer", label: qsTr("In the mixer")},
                                  {id: "desktop", label: qsTr("Only on this computer (desktop sound)")},
                                  {id: "off", label: qsTr("Muted")}]
                        value: win.settings.audio || "mixer"
                        onChosen: (id) => win.set("audio", id)
                    }
                }
                Hint {
                    visible: browserSound.visible && (win.settings.audio || "mixer") === "mixer"
                    text: qsTr("It is heard on this computer too. With desktop sound in the mixer as well, choose only one of the two.")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "browser"
                    text: qsTr("Load again when it enters the program")
                    checked: win.settings.refreshOnAir === "1"
                    onToggled: (on) => win.set("refreshOnAir", on ? "1" : "0")
                }
                Heading { visible: win.tab === "general" && win.kindId === "browser"; text: qsTr("Custom CSS") }
                ScrollView {
                    visible: win.tab === "general" && win.kindId === "browser"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 90
                    TextArea {
                        text: win.settings.css || ""
                        color: Theme.text
                        selectedTextColor: Theme.bright
                        selectionColor: Theme.selection
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: parent.activeFocus ? Theme.accent : Theme.border }
                        onEditingFinished: if (text !== (win.settings.css || "")) win.set("css", text)
                    }
                }

                /* WHIP input: where to publish. */
                Heading { visible: win.tab === "general" && win.kindId === "whip"; text: qsTr("Publish to") }
                Repeater {
                    model: win.tab === "general" && win.kindId === "whip" && win.settings.port !== undefined ? EngineController.whipUrls(win.sourceId) : []
                    delegate: RowLayout {
                        required property string modelData
                        Layout.fillWidth: true
                        spacing: 6
                        Field { Layout.fillWidth: true; readOnly: true; text: parent.modelData; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                        FluxButton { iconName: "copy"; compact: true; ToolTip.visible: hovered; ToolTip.text: qsTr("Copy"); onClicked: EngineController.copyText(parent.modelData) }
                    }
                }
                RowLayout {
                    visible: win.tab === "general" && win.kindId === "whip"
                    Layout.fillWidth: true
                    spacing: 6
                    Text { text: qsTr("Bearer token"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; Layout.preferredWidth: 120 }
                    Field {
                        Layout.fillWidth: true
                        text: win.settings.token || ""
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        onEditingFinished: if (text.trim() !== (win.settings.token || "")) win.set("token", text.trim())
                    }
                    FluxButton { iconName: "copy"; compact: true; ToolTip.visible: hovered; ToolTip.text: qsTr("Copy"); onClicked: EngineController.copyText(win.settings.token || "") }
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "whip"
                    text: (win.settings.token || "") === "" ? qsTr("Without a token, anyone on the network can publish here.")
                                                            : qsTr("In OBS: Settings → Stream → WHIP, with this server and bearer token. H.264 or HEVC, and Opus.")
                }
                RowLayout {
                    visible: win.tab === "general" && win.kindId === "whip"
                    Layout.fillWidth: true
                    spacing: 8
                    Text { text: qsTr("Name in the URL"); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; Layout.preferredWidth: 120 }
                    Field {
                        Layout.fillWidth: true
                        text: win.settings.name || ""
                        validator: RegularExpressionValidator { regularExpression: /[A-Za-z0-9_-]{1,64}/ }
                        onEditingFinished: if (text !== (win.settings.name || "")) win.set("name", text)
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "whip"
                    label: qsTr("Port (TCP)")
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: ""
                        value: Number(win.settings.port || 8190)
                        onCommitted: (v) => win.set("port", Math.max(1, Math.min(65535, Math.round(v))))
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "whip"
                    label: qsTr("Buffer")
                    NumberField {
                        compact: true
                        Layout.preferredWidth: 110
                        suffix: "ms"
                        value: Number(win.settings.bufferMs || 150)
                        onCommitted: (v) => win.set("bufferMs", Math.max(0, Math.min(2000, v)))
                    }
                }

                /* Image */
                Heading { visible: win.tab === "general" && win.kindId === "image"; text: qsTr("Image") }
                RowLayout {
                    visible: win.tab === "general" && win.kindId === "image"
                    Layout.fillWidth: true
                    spacing: 6
                    Field { Layout.fillWidth: true; readOnly: true; text: (win.settings.path || "").replace(/\//g, "\\") }
                    FluxButton { text: qsTr("Choose…"); compact: true; onClicked: imageDialog.open() }
                }

                /* Scene */
                Heading { visible: win.tab === "general" && win.kindId === "scene"; text: qsTr("Scene") }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "scene"
                    label: qsTr("Scene")
                    SettingChoice {
                        Layout.fillWidth: true
                        options: win.sceneChoices
                        value: win.settings.scene || ""
                        onChosen: (id) => win.set("scene", id)
                    }
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "scene"
                    text: qsTr("The scene's sources, drawn as one picture of the canvas's size. Sources in it play while this one is on the program.")
                }

                /* Image slideshow */
                Heading { visible: win.tab === "general" && win.kindId === "slideshow"; text: qsTr("Images") }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    label: qsTr("Images")
                    FluxButton { text: qsTr("Add images…"); compact: true; onClicked: slidesDialog.open() }
                    FluxButton { text: qsTr("Clear"); compact: true; enabled: win.slideFiles.length > 0; onClicked: win.setSlides([]) }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("%1 images").arg(win.slideFiles.length)
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    visible: win.tab === "general" && win.kindId === "slideshow" && win.slideFiles.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 130
                    Layout.preferredHeight: Math.min(win.slideFiles.length, 7) * 28 + 2
                    color: Theme.input
                    radius: Theme.r(4)
                    border.color: Theme.border
                    clip: true
                    ListView {
                        anchors.fill: parent
                        anchors.margins: 1
                        model: win.slideFiles
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Rectangle {
                            id: slideRow
                            required property int index
                            required property string modelData
                            width: ListView.view.width
                            height: 28
                            color: slideHover.hovered ? Theme.hover : "transparent"
                            HoverHandler { id: slideHover }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 4
                                spacing: 4
                                Text {
                                    text: slideRow.index + 1
                                    Layout.preferredWidth: 22
                                    color: Theme.muted
                                    font.family: Theme.monoFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: win.fileName(slideRow.modelData)
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    elide: Text.ElideMiddle
                                }
                                FluxButton {
                                    iconName: "move-up"; compact: true; enabled: slideRow.index > 0
                                    onClicked: {
                                        const l = win.slideFiles.slice()
                                        l.splice(slideRow.index - 1, 0, l.splice(slideRow.index, 1)[0])
                                        win.setSlides(l)
                                    }
                                }
                                FluxButton {
                                    iconName: "move-down"; compact: true; enabled: slideRow.index < win.slideFiles.length - 1
                                    onClicked: {
                                        const l = win.slideFiles.slice()
                                        l.splice(slideRow.index + 1, 0, l.splice(slideRow.index, 1)[0])
                                        win.setSlides(l)
                                    }
                                }
                                FluxButton {
                                    iconName: "remove"; compact: true
                                    onClicked: {
                                        const l = win.slideFiles.slice()
                                        l.splice(slideRow.index, 1)
                                        win.setSlides(l)
                                    }
                                }
                            }
                        }
                    }
                }
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    label: qsTr("Folder")
                    Field { Layout.fillWidth: true; readOnly: true; text: (win.settings.folder || "").replace(/\//g, "\\") }
                    FluxButton { text: qsTr("Choose…"); compact: true; onClicked: slidesFolderDialog.open() }
                    FluxButton { iconName: "remove"; compact: true; enabled: (win.settings.folder || "") !== ""; onClicked: win.set("folder", "") }
                }
                Hint {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    text: qsTr("The images of the folder (by name) show after the listed ones.")
                }
                NumberField {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    Layout.leftMargin: 130
                    label: qsTr("Each image")
                    suffix: "s"
                    value: Number(win.settings.interval || 5)
                    onCommitted: (v) => win.set("interval", String(Math.max(0.5, v)))
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    text: qsTr("Loop")
                    checked: (win.settings.loop || "1") === "1"
                    onToggled: (on) => win.set("loop", on ? "1" : "0")
                }
                FluxSwitch {
                    visible: win.tab === "general" && win.kindId === "slideshow"
                    text: qsTr("Shuffle")
                    checked: (win.settings.shuffle || "0") === "1"
                    onToggled: (on) => win.set("shuffle", on ? "1" : "0")
                }

                /* Colour */
                Heading { visible: win.tab === "general" && win.kindId === "color"; text: qsTr("Colour") }
                RowLayout {
                    visible: win.tab === "general" && win.kindId === "color"
                    spacing: 8
                    Rectangle {
                        width: 28; height: 28; radius: Theme.r(4)
                        color: win.settings.color || "#202a44"
                        border.color: Theme.borderStrong
                    }
                    Field {
                        Layout.preferredWidth: 120
                        text: win.settings.color || ""
                        onEditingFinished: if (/^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(text)) win.set("color", text)
                    }
                    FluxButton { id: colorButton; text: qsTr("Choose…"); compact: true
                                 onClicked: colorPopup.choose(colorButton, win.settings.color || "#202a44",
                                                              (c) => win.set("color", String(c)), true, qsTr("Colour")) }
                }

                /* Virtual set */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "virtual_set"
                    label: qsTr("Set")
                    SettingChoice {
                        Layout.fillWidth: true
                        options: win.kindId === "virtual_set" ? EngineController.targets("virtual_set") : []
                        value: win.settings.set || "newsroom"
                        onChosen: (id) => {
                            /* The places keep their scenes; each set has its own cameras. */
                            EngineController.setSourceSettings(win.sourceId, { set: id, camera: "wide" })
                            win.refresh()
                        }
                    }
                }
                Loader {
                    Layout.fillWidth: true
                    active: win.visible && win.tab === "general" && win.kindId === "virtual_set"
                    visible: active
                    sourceComponent: CameraControls { source: win.sourceId }
                }

                /* The pictures standing in the set: scenes (a keyed camera), a
                 * card for each place, as a graphic's scene masks have. */
                FormHeading { visible: win.tab === "general" && win.kindId === "virtual_set"; text: Theme.capitals(qsTr("Presenters and screen")); Layout.topMargin: 6 }
                FormHint {
                    visible: win.tab === "general" && win.kindId === "virtual_set"
                    Layout.fillWidth: true
                    text: qsTr("Choose a scene for each place, for example a scene with a camera and a chroma key.")
                }
                Repeater {
                    model: win.kindId === "virtual_set" ? EngineController.targets("virtual_set_slot:" + (win.settings.set || "newsroom")) : []
                    delegate: Rectangle {
                        id: slot
                        required property var modelData
                        readonly property string key: modelData.id
                        readonly property bool used: Number(win.settings[key] || 0) > 0
                        function value(suffix, base) { return Number(win.settings[key + suffix] ?? base) }
                        function put(suffix, value) { win.set(key + suffix, value.toFixed(2)) }
                        visible: win.tab === "general"
                        Layout.fillWidth: true
                        implicitHeight: place.implicitHeight + 16
                        color: Theme.raised
                        border.color: Theme.border
                        radius: Theme.r(8)
                        ColumnLayout {
                            id: place
                            x: 8; y: 8
                            width: parent.width - 16
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Text {
                                    Layout.fillWidth: true
                                    text: slot.modelData.label
                                    elide: Text.ElideRight
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    font.weight: Font.DemiBold
                                }
                                SettingChoice {
                                    iconName: "scene"
                                    Layout.preferredWidth: 220
                                    options: EngineController.targets("virtual_set_scene")
                                    value: String(win.settings[slot.key] || "0")
                                    missing: qsTr("(not found)")
                                    onChosen: (id) => win.set(slot.key, id)
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: slot.used
                                spacing: 10
                                MaskPad {
                                    Layout.alignment: Qt.AlignTop
                                    valueX: slot.value("X", 0)
                                    valueY: -slot.value("Y", 0)
                                    step: 0.01
                                    fineStep: 0.002
                                    decimals: 2
                                    limitX: 2
                                    limitY: 1
                                    onMoved: (x, y) => { slot.put("X", x); slot.put("Y", -y) }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.alignment: Qt.AlignTop
                                    spacing: 2
                                    Text {
                                        text: qsTr("X %1   Y %2").arg(slot.value("X", 0).toFixed(2) + " m").arg(slot.value("Y", 0).toFixed(2) + " m")
                                        color: Theme.muted
                                        font.family: Theme.monoFamily
                                        font.pixelSize: Theme.smallFontSize
                                    }
                                    FormDial {
                                        label: qsTr("Size"); from: 40; to: 200; step: 1; base: 100; unit: "%"
                                        value: slot.value("Size", 100)
                                        onTurned: (v) => slot.put("Size", v)
                                    }
                                    FluxButton { text: qsTr("Center"); compact: true; onClicked: { slot.put("X", 0); slot.put("Y", 0) } }
                                }
                            }
                            FormDial {
                                visible: slot.used
                                label: qsTr("Brightness"); from: 50; to: 150; step: 1; base: 100; unit: "%"
                                value: slot.value("Brightness", 100)
                                onTurned: (v) => slot.put("Brightness", v)
                            }
                            FormDial {
                                visible: slot.used
                                label: qsTr("Warmth"); from: -100; to: 100; step: 1; base: 0
                                value: slot.value("Warmth", 0)
                                onTurned: (v) => slot.put("Warmth", v)
                            }
                        }
                    }
                }
                /* How the presenters are tied to the set. */
                Rectangle {
                    visible: win.tab === "general" && win.kindId === "virtual_set"
                    Layout.fillWidth: true
                    implicitHeight: ties.implicitHeight + 16
                    color: Theme.raised
                    border.color: Theme.border
                    radius: Theme.r(8)
                    ColumnLayout {
                        id: ties
                        x: 8; y: 8
                        width: parent.width - 16
                        spacing: 6
                        Text {
                            text: qsTr("Blend with the set")
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.DemiBold
                        }
                        Repeater {
                            model: win.kindId === "virtual_set"
                                   ? [{ key: "lightWrap", label: qsTr("Light wrap"), base: 35 },
                                      { key: "contactShadow", label: qsTr("Contact shadow"), base: 60 },
                                      { key: "colorMatch", label: qsTr("Colour match"), base: 50 }]
                                   : []
                            delegate: FormDial {
                                required property var modelData
                                label: modelData.label
                                from: 0; to: 100; step: 1; base: modelData.base; unit: "%"
                                value: Number(win.settings[modelData.key] ?? modelData.base)
                                onTurned: (v) => win.set(modelData.key, v.toFixed(0))
                            }
                        }
                    }
                }

                /* Flux Motion title */
                SettingRow {
                    visible: win.tab === "general" && win.kindId === "title"
                    label: qsTr("Graphic")
                    SettingChoice {
                        Layout.fillWidth: true
                        options: EngineController.motionTitles.map(t => ({ id: t.id, label: t.label }))
                        value: win.settings.title || ""
                        missing: qsTr("(not found)")
                        onChosen: (id) => win.set("title", id)
                    }
                }
                FluxButton {
                    visible: win.tab === "general" && win.kindId === "title"
                    text: qsTr("Edit graphic")
                    iconName: "edit"
                    compact: true
                    onClicked: EngineController.editTitle(win.sourceId)
                }
                Loader {
                    Layout.fillWidth: true
                    active: win.visible && win.tab === "general" && win.kindId === "title"
                    visible: active
                    sourceComponent: TitleOptions {
                        behaviour: true
                        setup: EngineController.titleSetups.find(s => s.source === win.sourceId) || ({})
                    }
                }
            }
        }

        WindowFooter { onCloseClicked: win.close() }
    }
}
