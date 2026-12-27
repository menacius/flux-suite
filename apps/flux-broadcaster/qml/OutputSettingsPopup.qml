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

    function edit(id) { outputId = id; feedChoices = EngineController.feedChoices(); open() }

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
    function set(key, value) { OutputController.setOutputSetting(outputId, key, value) }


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
                    values: ["rtmp", "srt", "whip"]
                    model: [qsTr("RTMP / RTMPS"), qsTr("SRT"), qsTr("WHIP (WebRTC)")]
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: settingsPopup.s.protocol === "whip" ? qsTr("Endpoint") : qsTr("Server") }
                Field {
                    text: settingsPopup.s.server || ""
                    placeholderText: settingsPopup.s.protocol === "srt" ? "srt://host:port?latency=200000"
                                   : settingsPopup.s.protocol === "whip" ? "https://host/whip/endpoint"
                                   : "rtmps://a.rtmp.youtube.com/live2  ·  rtmp://live.twitch.tv/app"
                    onEditingFinished: settingsPopup.set("server", text)
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: settingsPopup.s.protocol === "whip" ? qsTr("Bearer token") : settingsPopup.s.protocol === "srt" ? qsTr("Stream ID") : qsTr("Stream key") }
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
                visible: settingsPopup.s.kind === "replay"
                Layout.fillWidth: true
                label: qsTr("Length")
                suffix: "s"
                value: settingsPopup.s.replaySeconds || 30
                onCommitted: (v) => settingsPopup.set("replaySeconds", v)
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

            SectionTitle { text: Theme.capitals(qsTr("Video encoder (NVENC)")) }
            Text {
                visible: !OutputController.encoderAvailable
                text: OutputController.encoderProblem
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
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
                Layout.fillWidth: true
                visible: settingsPopup.s.rateControl !== "cqp"
                label: qsTr("Bitrate")
                suffix: "kbps"
                value: settingsPopup.s.bitrate || 6000
                onCommitted: (v) => settingsPopup.set("bitrate", Math.round(v))
            }
            NumberField {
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
                    model: [qsTr("P1 (fastest)"), "P2", "P3", "P4", qsTr("P5 (default)"), "P6", qsTr("P7 (best quality)")]
                }
            }
            NumberField {
                Layout.fillWidth: true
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
                Label { text: qsTr("Audio track") }
                Choice { iconName: "audio-input";
                    settingKey: "audioTrack"
                    values: [1, 2, 3, 4, 5, 6]
                    model: [qsTr("Track 1 (default)"), qsTr("Track 2"), qsTr("Track 3"), qsTr("Track 4"), qsTr("Track 5"), qsTr("Track 6")]
                }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("The output carries the sources routed to this track (a source's Audio page chooses its tracks).")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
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
            text: qsTr("Open folder")
            iconName: "folder"
            onClicked: OutputController.openOutputFolder(settingsPopup.outputId)
        }
      }
    }
}
