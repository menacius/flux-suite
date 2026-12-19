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
    height: Math.min(body.implicitHeight + 32, 800)
    minimumWidth: 480
    minimumHeight: 320
    padding: 16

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
        background: Rectangle { radius: 4; color: Theme.input; border.color: parent.activeFocus ? Theme.accent : Theme.border }
    }
    /* values: what is stored; model: what is shown. */
    component Choice: ComboBox {
        id: combo
        property string settingKey
        property var values: []
        property var current: settingsPopup.s[settingKey]
        implicitHeight: 28
        Layout.fillWidth: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        currentIndex: Math.max(0, values.indexOf(current))
        onActivated: (i) => settingsPopup.set(settingKey, values[i])
        background: Rectangle { radius: 4; color: combo.enabled ? Theme.input : Theme.gutter; border.color: combo.activeFocus ? Theme.accent : Theme.border }
        contentItem: Text {
            leftPadding: 8
            text: combo.displayText
            color: combo.enabled ? Theme.text : Theme.disabled
            font: combo.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        delegate: ItemDelegate {
            required property int index
            required property var modelData
            width: combo.width
            text: modelData
            font: combo.font
            highlighted: combo.highlightedIndex === index
            contentItem: Text { text: modelData; color: Theme.text; font: combo.font; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
            background: Rectangle { color: highlighted ? Theme.selection : Theme.raised }
        }
        popup.background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 4 }
    }

    windowContent: Flickable {
        contentHeight: body.implicitHeight
        clip: true
        ColumnLayout {
            id: body
            width: parent.width
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                FluxIcon { name: settingsPopup.s.kind === "replay" ? "replay" : settingsPopup.s.kind === "record" ? "record" : "stream"; size: 20; color: Theme.accentText }
                Field {
                    text: settingsPopup.s.name || ""
                    font.pixelSize: 15
                    onEditingFinished: settingsPopup.set("name", text)
                }
                FluxButton { text: qsTr("Done"); compact: true; tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright; onClicked: settingsPopup.close() }
            }
            Text {
                visible: settingsPopup.running
                text: qsTr("This output is running: changes apply the next time it starts.")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
            }
            CheckBox {
                id: goLive
                checked: settingsPopup.s.goLive === true
                onToggled: settingsPopup.set("goLive", checked)
                contentItem: Text {
                    leftPadding: goLive.indicator.width + 8
                    text: qsTr("Starts and stops with Go Live")
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    verticalAlignment: Text.AlignVCenter
                }
            }

            /* Stream */
            SectionTitle { visible: settingsPopup.s.kind === "stream"; text: qsTr("Destination") }
            RowLayout {
                visible: settingsPopup.s.kind === "stream"
                Layout.fillWidth: true
                Label { text: qsTr("Protocol") }
                Choice {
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
            SectionTitle { visible: settingsPopup.s.kind !== "stream"; text: settingsPopup.s.kind === "replay" ? qsTr("Replay buffer") : qsTr("Recording") }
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
                Choice {
                    settingKey: "format"
                    values: ["mkv", "mp4", "hls"]
                    model: [qsTr("MKV (survives a crash)"), qsTr("MP4 (fragmented, survives a crash)"), qsTr("HLS (playlist and segments)")]
                }
            }
            RowLayout {
                visible: settingsPopup.s.kind === "replay"
                Layout.fillWidth: true
                Label { text: qsTr("Container") }
                Choice {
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
            SectionTitle { text: qsTr("Picture") }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Source") }
                Choice {
                    settingKey: "feed"
                    values: settingsPopup.feedChoices.map(f => f.id)
                    model: settingsPopup.feedChoices.map(f => f.label)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Size") }
                Choice {
                    settingKey: "size"
                    current: settingsPopup.s.width > 0 ? settingsPopup.s.width + "x" + settingsPopup.s.height : ""
                    values: ["", "3840x2160", "2560x1440", "1920x1080", "1280x720", "1080x1920", "720x1280"]
                    model: [qsTr("Same as the source"), "3840×2160", "2560×1440", "1920×1080", "1280×720", qsTr("1080×1920 (vertical)"), qsTr("720×1280 (vertical)")]
                }
            }

            SectionTitle { text: qsTr("Video encoder (NVENC)") }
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
                Choice { settingKey: "codec"; values: ["h264", "hevc", "av1"]; model: ["H.264", "HEVC (H.265)", "AV1"] }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Colour") }
                Choice {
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
                Choice {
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
                Choice {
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

            SectionTitle { text: settingsPopup.s.kind === "stream" && settingsPopup.s.protocol === "whip" ? qsTr("Audio encoder (Opus)") : qsTr("Audio encoder (AAC)") }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Bitrate") }
                Choice {
                    settingKey: "audioBitrate"
                    values: [96, 128, 160, 192, 256, 320]
                    model: ["96 kbps", "128 kbps", qsTr("160 kbps (default)"), "192 kbps", "256 kbps", "320 kbps"]
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Audio track") }
                Choice {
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

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 8; height: 1; color: Theme.border }
            RowLayout {
                Layout.fillWidth: true
                FluxButton {
                    text: qsTr("Remove output")
                    iconName: "remove"
                    compact: true
                    onClicked: { const id = settingsPopup.outputId; settingsPopup.close(); OutputController.removeOutput(id) }
                }
                Item { Layout.fillWidth: true }
                FluxButton {
                    visible: settingsPopup.s.kind !== "stream"
                    text: qsTr("Open folder")
                    iconName: "folder"
                    compact: true
                    onClicked: OutputController.openOutputFolder(settingsPopup.outputId)
                }
            }
        }
    }
}
