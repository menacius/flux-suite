import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings of one output: where it goes, what it carries, how it is
 * encoded. Encoder settings apply the next time the output starts; outputs
 * that end up with the same feed, size and encoder settings share an encode. */
FluxWindow {
    id: settingsPopup
    property string outputId
    title: qsTr("Output: %1").arg(s.name || "")
    width: 600
    /* As tall as its settings, unless maximised. */
    Binding {
        target: settingsPopup
        property: "height"
        value: Math.min(body.implicitHeight + 32 + 54, 800)
        when: !settingsPopup.maximized
        restoreMode: Binding.RestoreNone
    }
    minimumWidth: 480
    minimumHeight: 320
    padding: 0

    function edit(id) {
        outputId = id
        feedChoices = EngineController.feedChoices()
        if (encoders.length === 0)
            encoders = OutputController.encoderChoices()
        open()
    }

    readonly property var s: {
        const list = OutputController.outputs
        for (let i = 0; i < list.length; ++i)
            if (list[i].id === outputId)
                return list[i]
        return ({})
    }
    readonly property var st: OutputController.status[outputId] || ({})
    readonly property bool running: (st.state || "off") !== "off"
    property var feedChoices: []
    /* The profiles of this kind of output first; then the others. */
    /* Of the output only its kind: a list made anew would lose its choice. */
    readonly property bool recordingKind: (s.kind || "stream") !== "stream"
    readonly property var profiles: {
        const recording = recordingKind
        const all = EncodingProfiles.profiles
        return all.filter(p => p.recording === recording).concat(all.filter(p => p.recording !== recording))
    }
    readonly property bool oneTrack: s.kind === "stream" && s.protocol !== "srt" && s.protocol !== "rist"
    function addVariable(name) {
        nameField.insert(nameField.cursorPosition, "{" + name + "}")
        set("fileName", nameField.text)
    }
    function set(key, value) { OutputController.setOutputSetting(outputId, key, value) }
    /* Asked for when the window first opens: finding them takes a moment. */
    property var encoders: []
    readonly property var encoderIds: ["auto"].concat(encoders.map(e => e.id).filter((id, i, all) => all.indexOf(id) === i))
    readonly property var encoderGpus: encoders.filter(e => e.gpu !== "" && (!s.encoder || s.encoder === "auto" || e.id === s.encoder))
        .map(e => e.gpu).filter((name, i, all) => all.indexOf(name) === i)
    readonly property bool codecMissing: encoders.length > 0 && s.codec !== undefined && !encoders.some(e =>
        (!s.encoder || s.encoder === "auto" || e.id === s.encoder) && (!s.gpu || e.gpu === s.gpu || e.id === "x264")
        && e.codecs.indexOf(s.codec) >= 0)


    EncodingProfilesWindow {
        id: profilesWindow
        transientParent: settingsPopup
    }
    FluxDialog {
        id: saveProfileDialog
        title: qsTr("Save as a profile")
        acceptText: qsTr("Save")
        acceptEnabled: profileName.text.trim() !== ""
        onAboutToShow: { profileName.text = qsTr("My profile"); profileName.selectAll(); profileName.forceActiveFocus() }
        onAccepted: OutputController.saveProfile(settingsPopup.outputId, profileName.text)
        contentItem: Field {
            id: profileName
            onAccepted: if (text.trim() !== "") saveProfileDialog.accept()
        }
    }

    FileDialog {
        id: remuxDialog
        title: qsTr("Recordings to remux to MP4")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Video files (*.mkv *.flv *.ts *.mov)")]
        onAccepted: OutputController.remuxFiles(selectedFiles)
    }
    FluxMenu {
        id: variables
        implicitWidth: 300
        /* [{ label, name }]: the built-in ones, then the graphics' fields. */
        readonly property var list: {
            const out = [["date", qsTr("Date")], ["time", qsTr("Time")], ["output", qsTr("Output name")],
                         ["scene", qsTr("Program scene")], ["collection", qsTr("Scene collection")],
                         ["profile", qsTr("Profile")], ["resolution", qsTr("Resolution")], ["fps", qsTr("Frame rate")],
                         ["part", qsTr("Part number of a split file")]].map(v => ({ name: v[0], label: v[1] }))
            for (const graphic of EngineController.graphics) {
                const columns = graphic.columns || []
                if (!graphic.inCollection || !(graphic.cells || []).length)
                    continue
                for (const column of columns)
                    out.push({ name: graphic.name + "." + column, label: graphic.name + " · " + column })
            }
            return out
        }
        Instantiator {
            model: variables.list
            delegate: FluxMenuItem {
                required property var modelData
                iconName: modelData.name.indexOf(".") > 0 ? "source-title" : "variable"
                text: modelData.label + "  {" + modelData.name + "}"
                onTriggered: settingsPopup.addVariable(modelData.name)
            }
            onObjectAdded: (index, object) => variables.insertItem(index, object)
            onObjectRemoved: (index, object) => variables.removeItem(object)
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Folder")
        onAccepted: settingsPopup.set("folder", selectedFolder)
    }

    component SectionTitle: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.Bold
        font.letterSpacing: 0.8
        font.capitalization: Font.AllUppercase
        Layout.topMargin: 8
    }
    component Label: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        Layout.preferredWidth: 150
    }
    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
    component Field: TextField {
        implicitHeight: 28
        color: Theme.text
        placeholderTextColor: Theme.disabled
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        selectByMouse: true
        Layout.fillWidth: true
        background: Rectangle { radius: Theme.r(4); color: Theme.input; border.color: parent.activeFocus ? Theme.accent : Theme.border }
    }
    /* values: what is stored; model: what is shown. */
    component Choice: FormChoice {
        property string settingKey
        property var values: []
        property var current: settingsPopup.s[settingKey]
        Layout.fillWidth: true
        currentIndex: Math.max(0, values.indexOf(current))
        onActivated: (i) => settingsPopup.set(settingKey, values[i])
    }

    windowContent: ColumnLayout {
      spacing: 0
      Flickable {
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentHeight: body.implicitHeight + 32
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ColumnLayout {
            id: body
            x: Math.max(16, (parent.width - width) / 2)
            y: 16
            width: Math.min(parent.width - 32, 860)
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                FluxIcon { name: settingsPopup.s.kind === "replay" ? "replay" : settingsPopup.s.kind === "record" ? "record" : "stream"; size: 20; color: Theme.accentText }
                Field {
                    id: outputName
                    font.pixelSize: Theme.titleFontSize
                    onEditingFinished: settingsPopup.set("name", text)
                }
                /* Not while it is being typed in: the output is read again often. */
                Binding { target: outputName; property: "text"; value: settingsPopup.s.name || ""; when: !outputName.activeFocus }
            }
            Text {
                visible: settingsPopup.running
                text: qsTr("This output is running: changes apply the next time it starts.")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
            }
            FluxSwitch {
                text: qsTr("Enabled")
                hint: settingsPopup.running ? qsTr("Stop the output to disable it.")
                                            : qsTr("A disabled output is not started by Go Live, a hotkey or the remote control.")
                checked: settingsPopup.s.enabled !== false
                enabled: !settingsPopup.running
                onToggled: (on) => settingsPopup.set("enabled", on)
            }
            FluxSwitch {
                text: qsTr("Starts and stops with Go Live")
                checked: settingsPopup.s.goLive === true
                onToggled: (on) => settingsPopup.set("goLive", on)
            }

            /* Stream */
            SectionTitle { visible: settingsPopup.s.kind === "stream"; text: Theme.capitals(qsTr("Destination")) }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: qsTr("Protocol") }
                Choice { iconName: "stream";
                    settingKey: "protocol"
                    values: ["rtmp", "srt", "rist", "whip"]
                    model: [qsTr("RTMP / RTMPS"), qsTr("SRT"), qsTr("RIST"), qsTr("WHIP (WebRTC)")]
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: settingsPopup.s.protocol === "whip" ? qsTr("Endpoint") : qsTr("Server") }
                Field {
                    text: settingsPopup.s.server || ""
                    placeholderText: settingsPopup.s.protocol === "srt" ? "srt://host:port?latency=200000"
                                   : settingsPopup.s.protocol === "rist" ? "rist://host:port?buffer=1000"
                                   : settingsPopup.s.protocol === "whip" ? "https://host/whip/endpoint"
                                   : "rtmps://a.rtmp.youtube.com/live2  ·  rtmp://live.twitch.tv/app"
                    onEditingFinished: settingsPopup.set("server", text)
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: settingsPopup.s.protocol === "whip" ? qsTr("Bearer token") : settingsPopup.s.protocol === "srt" ? qsTr("Stream ID") : settingsPopup.s.protocol === "rist" ? qsTr("Secret (encryption)") : qsTr("Stream key") }
                Field {
                    echoMode: TextInput.Password
                    placeholderText: settingsPopup.s.hasKey ? qsTr("Saved (encrypted): type to replace")
                                   : settingsPopup.s.protocol === "rtmp" ? qsTr("From your platform's dashboard") : qsTr("Optional")
                    onEditingFinished: if (text !== "") { OutputController.setOutputSecret(settingsPopup.outputId, text); text = "" }
                }
            }
            Text {
                visible: settingsPopup.s.kind === "stream" && settingsPopup.s.protocol === "whip"
                text: qsTr("WebRTC carries Opus audio; the video keyframe interval is at most 2 s.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }

            NumberField {
                visible: settingsPopup.s.kind === "stream"
                wheelNeedsFocus: true
                Layout.fillWidth: true
                label: qsTr("Delay")
                suffix: "s"
                from: 0; to: 900
                value: settingsPopup.s.delaySeconds || 0
                onCommitted: (v) => settingsPopup.set("delaySeconds", v)
            }
            Note {
                visible: settingsPopup.s.kind === "stream" && (settingsPopup.s.delaySeconds || 0) > 0
                text: qsTr("Everything is sent this much later, and the server is connected to only then. Stopping ends the stream at once: what still waits is not sent. It is kept in memory (about %1 MB).")
                      .arg(Math.ceil(((settingsPopup.s.bitrate || 0) + (settingsPopup.s.audioBitrate || 0))
                                     * (settingsPopup.s.delaySeconds || 0) / 8192))
            }

            /* Record and replay */
            SectionTitle { visible: settingsPopup.s.kind !== "stream"; text: Theme.capitals(settingsPopup.s.kind === "replay" ? qsTr("Replay buffer") : qsTr("Recording")) }
            RowLayout {
                visible: settingsPopup.s.kind !== "stream"
                Layout.fillWidth: true
                Label { text: qsTr("Folder") }
                Field { text: settingsPopup.s.folder || ""; readOnly: true }
                FluxButton { iconName: "folder"; compact: true; onClicked: folderDialog.open() }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "record"
                Layout.fillWidth: true
                Label { text: qsTr("Container") }
                Choice { iconName: "record";
                    settingKey: "format"
                    values: ["mkv", "mp4", "hls"]
                    model: [qsTr("MKV (survives a crash)"), qsTr("MP4 (fragmented, survives a crash)"), qsTr("HLS (playlist and segments)")]
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "replay"
                Layout.fillWidth: true
                Label { text: qsTr("Container") }
                Choice { iconName: "record";
                    settingKey: "format"
                    values: ["mkv", "mp4"]
                    model: ["MKV", "MP4"]
                }
            }
            NumberField {
                wheelNeedsFocus: true
                visible: settingsPopup.s.kind === "replay"
                Layout.fillWidth: true
                label: qsTr("Length")
                suffix: "s"
                value: settingsPopup.s.replaySeconds || 30
                onCommitted: (v) => settingsPopup.set("replaySeconds", v)
            }

            RowLayout {
                visible: settingsPopup.s.kind !== "stream"
                Layout.fillWidth: true
                Label { text: qsTr("File name") }
                Field {
                    id: nameField
                    text: settingsPopup.s.fileName || ""
                    placeholderText: "{output} {date} {time}"
                    onEditingFinished: settingsPopup.set("fileName", text)
                }
                FluxButton {
                    iconName: "variable"; compact: true
                    ToolTip.visible: hovered && !variables.visible; ToolTip.text: qsTr("Add a variable")
                    onClicked: variables.popup()
                }
            }
            Note {
                visible: settingsPopup.s.kind !== "stream"
                /* The graphics named as they change on air. */
                text: {
                    const unused = [EngineController.graphics, settingsPopup.s.name]
                    return qsTr("For example: %1").arg(OutputController.fileNamePreview(settingsPopup.outputId,
                                                                                        nameField.text))
                }
            }
            NumberField {
                visible: settingsPopup.s.kind === "record" && settingsPopup.s.format !== "hls"
                wheelNeedsFocus: true
                Layout.fillWidth: true
                label: qsTr("New file every")
                suffix: "min"
                from: 0; to: 1440
                value: settingsPopup.s.splitMinutes || 0
                onCommitted: (v) => settingsPopup.set("splitMinutes", v)
            }
            NumberField {
                visible: settingsPopup.s.kind === "record" && settingsPopup.s.format !== "hls"
                wheelNeedsFocus: true
                Layout.fillWidth: true
                label: qsTr("New file at")
                suffix: "MB"
                from: 0; to: 1048576
                value: settingsPopup.s.splitMegabytes || 0
                onCommitted: (v) => settingsPopup.set("splitMegabytes", v)
            }
            Note {
                visible: settingsPopup.s.kind === "record" && settingsPopup.s.format !== "hls"
                text: qsTr("0: no limit. The next file starts at the first keyframe past the limit, with nothing lost in between.")
            }
            FluxSwitch {
                visible: settingsPopup.s.kind !== "stream" && settingsPopup.s.format === "mkv"
                text: qsTr("Remux to MP4 when a file is complete")
                hint: qsTr("Copied without encoding again; the MKV stays.")
                checked: settingsPopup.s.remux === true
                onToggled: (on) => settingsPopup.set("remux", on)
            }

            /* Feed */
            SectionTitle { text: Theme.capitals(qsTr("Picture")) }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Source") }
                Choice { iconName: "canvas-main";
                    settingKey: "feed"
                    values: settingsPopup.feedChoices.map(f => f.id)
                    model: settingsPopup.feedChoices.map(f => f.label)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Size") }
                Choice { iconName: "fit";
                    settingKey: "size"
                    current: settingsPopup.s.width > 0 ? settingsPopup.s.width + "x" + settingsPopup.s.height : ""
                    values: ["", "3840x2160", "2560x1440", "1920x1080", "1280x720", "1080x1920", "720x1280"]
                    model: [qsTr("Same as the source"), "3840×2160", "2560×1440", "1920×1080", "1280×720", qsTr("1080×1920 (vertical)"), qsTr("720×1280 (vertical)")]
                }
            }

            FluxSwitch {
                visible: (settingsPopup.s.feed || "").indexOf("source:") !== 0
                text: qsTr("Downstream keys in the picture")
                hint: qsTr("Off: a clean feed, without what the downstream keyer holds over the program (its sound stays).")
                checked: settingsPopup.s.downstreamKeys !== false
                onToggled: (on) => settingsPopup.set("downstreamKeys", on)
            }

            SectionTitle { text: Theme.capitals(qsTr("Video encoder")) }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Encoder") }
                Choice { iconName: "encode"
                    settingKey: "encoder"
                    values: settingsPopup.encoderIds
                    model: values.map(id => id === "nvenc" ? "NVIDIA NVENC"
                        : id === "mf" ? qsTr("Graphics card through Windows (AMD, Intel, NVIDIA)")
                        : id === "x264" ? qsTr("x264 (processor, H.264)") : qsTr("Automatic"))
                }
            }
            RowLayout {
                visible: settingsPopup.s.encoder !== "x264"
                Layout.fillWidth: true
                Label { text: qsTr("Graphics card") }
                Choice { iconName: "settings"
                    settingKey: "gpu"
                    /* A card that is gone stays listed until another is chosen. */
                    values: {
                        const names = settingsPopup.encoderGpus
                        const chosen = settingsPopup.s.gpu || ""
                        return [""].concat(chosen === "" || names.indexOf(chosen) >= 0 ? names : names.concat([chosen]))
                    }
                    model: values.map(name => name === "" ? qsTr("The one that renders (%1)").arg(GpuStatus.adapterName) : name)
                }
            }
            Text {
                visible: settingsPopup.codecMissing
                text: qsTr("This encoder cannot encode the chosen codec on this computer: the output will not start.")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Profile") }
                FormChoice {
                    id: profileChoice
                    Layout.fillWidth: true
                    iconName: "settings"
                    /* The names are wider than the box beside the buttons. */
                    popup.width: Math.max(width, 300)
                    readonly property int found: settingsPopup.profiles.findIndex(p => p.id === settingsPopup.s.profile)
                    /* Settings of its own: an entry for them, at the top. */
                    readonly property bool custom: found < 0
                    model: (custom ? [qsTr("Custom")] : []).concat(settingsPopup.profiles.map(p => p.name))
                    /* A new model starts at its first entry: choose again. */
                    function sync() { currentIndex = Math.max(0, found) }
                    onModelChanged: Qt.callLater(sync)
                    onFoundChanged: Qt.callLater(sync)
                    Component.onCompleted: sync()
                    onActivated: (i) => {
                        const p = settingsPopup.profiles[i - (found < 0 ? 1 : 0)]
                        if (p)
                            OutputController.applyProfile(settingsPopup.outputId, p.id)
                    }
                }
                FluxButton {
                    compact: true
                    text: qsTr("Save as…")
                    onClicked: saveProfileDialog.open()
                }
                FluxButton {
                    compact: true
                    text: qsTr("Manage…")
                    onClicked: profilesWindow.edit(settingsPopup.s.profile)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Codec") }
                Choice { iconName: "encode"; settingKey: "codec"; values: ["h264", "hevc", "av1"]; model: ["H.264", "HEVC (H.265)", "AV1"] }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Colour") }
                Choice { iconName: "palette";
                    settingKey: "color"
                    values: ["sdr", "sdr10", "pq", "hlg"]
                    model: [qsTr("SDR (Rec.709, 8-bit)"), qsTr("SDR 10-bit"), qsTr("HDR10 (PQ)"), qsTr("HDR HLG")]
                }
            }
            Text {
                visible: settingsPopup.s.color !== undefined && settingsPopup.s.color !== "sdr"
                text: qsTr("10-bit and HDR use HEVC or AV1.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Rate control") }
                Choice { iconName: "settings";
                    settingKey: "rateControl"
                    values: ["cbr", "vbr", "cqp"]
                    model: [qsTr("CBR (streaming)"), qsTr("VBR"), qsTr("Constant quality (recording)")]
                }
            }
            NumberField {
                wheelNeedsFocus: true
                Layout.fillWidth: true
                visible: settingsPopup.s.rateControl !== "cqp"
                label: qsTr("Bitrate")
                suffix: "kbps"
                value: settingsPopup.s.bitrate || 6000
                onCommitted: (v) => settingsPopup.set("bitrate", Math.round(v))
            }
            NumberField {
                wheelNeedsFocus: true
                Layout.fillWidth: true
                visible: settingsPopup.s.rateControl === "cqp"
                label: qsTr("Quality (CQ, lower is better)")
                value: settingsPopup.s.cq || 20
                onCommitted: (v) => settingsPopup.set("cq", Math.round(v))
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Preset") }
                Choice { iconName: "clock";
                    settingKey: "preset"
                    values: [1, 2, 3, 4, 5, 6, 7]
                    model: [qsTr("1 (fastest)"), "2", "3", "4", qsTr("5 (default)"), "6", qsTr("7 (best quality)")]
                }
            }
            NumberField {
                wheelNeedsFocus: true
                Layout.fillWidth: true
                decimals: 1
                step: 0.5
                from: 0.5
                to: 10
                label: qsTr("Keyframe interval")
                suffix: "s"
                value: settingsPopup.s.keyframeSeconds || 2
                onCommitted: (v) => settingsPopup.set("keyframeSeconds", v)
            }

            SectionTitle { text: Theme.capitals(settingsPopup.s.kind === "stream" && settingsPopup.s.protocol === "whip" ? qsTr("Audio encoder (Opus)") : qsTr("Audio encoder (AAC)")) }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Bitrate") }
                Choice { iconName: "volume";
                    settingKey: "audioBitrate"
                    values: [96, 128, 160, 192, 256, 320]
                    model: ["96 kbps", "128 kbps", qsTr("160 kbps (default)"), "192 kbps", "256 kbps", "320 kbps"]
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Label { text: qsTr("Audio tracks") }
                Repeater {
                    model: 6
                    delegate: FluxButton {
                        required property int index
                        readonly property int mask: settingsPopup.s.audioTracks || 1
                        text: String(index + 1)
                        compact: true
                        tone: (mask & (1 << index)) !== 0 ? Theme.accent : Theme.button
                        toneHover: (mask & (1 << index)) !== 0 ? Theme.accentHover : Theme.hover
                        /* One stream: a choice. Else each on or off. */
                        onClicked: settingsPopup.set("audioTracks", settingsPopup.oneTrack ? 1 << index
                                                                                          : mask ^ (1 << index))
                    }
                }
                Item { Layout.fillWidth: true }
            }
            Note {
                text: settingsPopup.oneTrack
                      ? qsTr("RTMP and WHIP carry one audio track: the one chosen here. A source's Audio page chooses its tracks.")
                      : qsTr("Each chosen track is a sound stream of its own, with the sources routed to it (a source's Audio page chooses its tracks).")
            }

        }
      }
      WindowFooter {
        onCloseClicked: settingsPopup.close()
        FluxButton {
            text: qsTr("Remove output")
            iconName: "remove"
            onClicked: { const id = settingsPopup.outputId; settingsPopup.close(); OutputController.removeOutput(id) }
        }
        FluxButton {
            visible: settingsPopup.s.kind !== "stream"
            text: qsTr("Remux to MP4…")
            iconName: "file-export"
            onClicked: { remuxDialog.currentFolder = "file:///" + (settingsPopup.s.folder || ""); remuxDialog.open() }
        }
        FluxButton {
            visible: settingsPopup.s.kind !== "stream"
            text: qsTr("Open folder")
            iconName: "folder"
            onClicked: OutputController.openOutputFolder(settingsPopup.outputId)
        }
      }
    }
}
