import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's page: where the stream goes, its key and its encoding. The
 * first stream output of the profile takes them. */
ColumnLayout {
    id: page
    /* The canvas chosen on the page before: the encoding depends on it. */
    required property WizardVideoPage video
    property string platform: "none"
    property string server
    property string key
    property string encoding
    /* The output has a key already. */
    property bool hasKey: false
    /* Chosen by hand: a new suggestion does not replace it. */
    property bool encodingPicked: false
    property bool testing: false
    property real upload: -1
    spacing: 12

    readonly property var platforms: [
        { value: "none", label: qsTr("Not now"), icon: "none" },
        { value: "youtube", label: "YouTube", icon: "brand-youtube",
          server: "rtmps://a.rtmps.youtube.com:443/live2", keyUrl: "https://www.youtube.com/live_dashboard" },
        { value: "twitch", label: "Twitch", icon: "brand-twitch",
          server: "rtmp://live.twitch.tv/app", keyUrl: "https://dashboard.twitch.tv/settings/stream" },
        { value: "facebook", label: "Facebook", icon: "brand-facebook",
          server: "rtmps://live-api-s.facebook.com:443/rtmp/", keyUrl: "https://www.facebook.com/live/producer" },
        { value: "kick", label: "Kick", icon: "brand-kick", server: "", keyUrl: "https://dashboard.kick.com/stream" },
        { value: "other", label: qsTr("Another server"), icon: "stream", server: "" }
    ]
    readonly property var chosen: platforms.find(p => p.value === platform) || platforms[0]
    readonly property bool streams: platform !== "none"
    readonly property string encodingName: (encodings.find(e => e.id === encoding) || encodings[0]).label
    readonly property string summary: !streams ? qsTr("Not now")
        : [chosen.label, encodingName].concat(server.trim() === "" ? [qsTr("the server is missing")] : [])
              .concat(key === "" && !hasKey ? [qsTr("the key is missing")] : []).join(" · ")

    readonly property var suggestion: streams && upload > 0
        ? OutputController.suggestProfiles(upload, { width: video.videoWidth, height: video.videoHeight,
                                                     fps: video.fps, server: platform === "kick" && server === ""
                                                                             ? "rtmps://kick.com" : server }) : null
    readonly property var recommended: suggestion && suggestion.profiles.length > 0 ? suggestion.profiles[0] : null
    onRecommendedChanged: if (recommended && !encodingPicked) encoding = recommended.id
    readonly property var encodings: {
        const portrait = video.videoHeight > video.videoWidth
        return [{ id: "", label: qsTr("As the output has it"), icon: "encode" }].concat(
            EncodingProfiles.profiles.filter(p => !p.recording && (p.platform === "" || p.platform === platform)
                                                  && (portrait || p.height <= p.width))
                .map(p => ({ id: p.id, icon: "encode",
                             label: recommended && recommended.id === p.id ? qsTr("%1 (recommended)").arg(p.name) : p.name })))
    }
    onEncodingsChanged: if (!encodings.some(e => e.id === encoding)) { encoding = ""; encodingPicked = false }

    function output() { return OutputController.outputs.find(o => o.kind === "stream") || null }
    /* Empty, or (fromCurrent) as the profile's first stream output is. */
    function load(fromCurrent) {
        const now = fromCurrent ? output() : null
        platform = "none"
        key = ""
        encoding = ""
        encodingPicked = false
        testing = false
        hasKey = now !== null && now.hasKey === true
        server = now ? now.server || "" : ""
        upload = SpeedTest.last.uploadKbps || -1
        if (server !== "") {
            encodingPicked = true
            platform = /youtube\.com/.test(server) ? "youtube" : /twitch\.tv/.test(server) ? "twitch"
                     : /facebook\.com/.test(server) ? "facebook" : /kick\.com|fa723fc1b171/.test(server) ? "kick" : "other"
        }
    }
    function pick(value) {
        if (value === platform)
            return
        platform = value
        server = chosen.server || ""
        key = ""
        hasKey = false
        encodingPicked = false
        encoding = recommended ? recommended.id : ""
    }
    function stop() {
        if (testing)
            SpeedTest.cancel()
        testing = false
        key = ""
    }
    function apply() {
        if (!streams)
            return
        const now = output()
        const id = now ? now.id : OutputController.addOutput("stream")
        const address = server.trim()
        const set = (name, value) => OutputController.setOutputSetting(id, name, value)
        /* An output not set up yet takes the platform's name. */
        if (!now || !now.server)
            if (platform !== "other")
                set("name", chosen.label)
        set("protocol", /^srt:/i.test(address) ? "srt" : /^rist:/i.test(address) ? "rist"
                      : /^https?:/i.test(address) ? "whip" : "rtmp")
        /* Another server's key is of no use to this one. */
        if (key.trim() !== "")
            OutputController.setOutputSecret(id, key.trim())
        else if (now && now.hasKey && now.server !== address)
            OutputController.setOutputSecret(id, "")
        set("server", address)
        if (encoding !== "")
            OutputController.applyProfile(id, encoding)
    }

    Connections {
        target: SpeedTest
        function onChanged() {
            if (!page.testing || SpeedTest.running)
                return
            page.testing = false
            if (SpeedTest.phase === "done") {
                page.encodingPicked = false
                page.upload = SpeedTest.uploadKbps
                if (page.recommended)
                    page.encoding = page.recommended.id
            }
        }
    }

    WizardHeading {
        title: qsTr("Stream")
        text: qsTr("Where Go Live sends the program. More outputs, to several platforms at once, are added in the Outputs dock.")
    }
    WizardChoices {
        options: page.platforms
        current: page.platform
        onChosen: (value) => page.pick(value)
    }
    ColumnLayout {
        visible: page.streams
        Layout.fillWidth: true
        spacing: 8
        FormLabel { text: qsTr("Server") }
        FormField {
            Layout.fillWidth: true
            text: page.server
            placeholderText: page.platform === "kick" ? qsTr("The “Stream URL” of your Kick dashboard")
                                                      : "rtmp://  rtmps://  srt://  rist://  https:// (WHIP)"
            onTextEdited: page.server = text
        }
        FormLabel { text: qsTr("Stream key") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            FormField {
                Layout.fillWidth: true
                echoMode: TextInput.Password
                text: page.key
                placeholderText: page.hasKey ? qsTr("Saved (encrypted): type to replace") : qsTr("From your platform's dashboard")
                onTextEdited: page.key = text
            }
            FluxButton {
                visible: !!page.chosen.keyUrl
                text: qsTr("Find the key")
                iconName: "link"
                compact: true
                onClicked: Qt.openUrlExternally(page.chosen.keyUrl)
            }
        }
        FormHint {
            Layout.fillWidth: true
            text: qsTr("The key is kept encrypted for this Windows user. It can be left empty now: Settings → Accounts can fill it in with a sign-in, where the platform has one.")
        }

        FormLabel { Layout.topMargin: 6; text: qsTr("Encoding") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            SettingChoice {
                Layout.fillWidth: true
                iconName: "encode"
                options: page.encodings
                value: page.encoding
                onChosen: (id) => { page.encodingPicked = true; page.encoding = id }
            }
            FluxButton {
                text: page.testing ? qsTr("Stop") : qsTr("Test my connection")
                iconName: page.testing ? "remove" : "stopwatch"
                compact: true
                enabled: page.testing || (!SpeedTest.running && !OutputController.streaming)
                onClicked: {
                    if (page.testing) {
                        page.testing = false
                        SpeedTest.cancel()
                    } else {
                        page.testing = true
                        SpeedTest.start()
                    }
                }
            }
        }
        ProgressBar {
            id: bar
            Layout.fillWidth: true
            visible: page.testing
            value: SpeedTest.progress
            background: Rectangle { implicitHeight: 6; radius: 3; color: Theme.input }
            contentItem: Item {
                Rectangle { width: bar.visualPosition * parent.width; height: parent.height; radius: 3; color: Theme.accent }
            }
        }
        FormHint {
            Layout.fillWidth: true
            visible: !page.testing && page.upload > 0
            color: page.suggestion && !page.recommended ? Theme.warning : Theme.muted
            text: page.suggestion && !page.recommended ? qsTr("The upload is too slow for any stream profile.")
                                                       : qsTr("Upload: %1 Mb/s.").arg((page.upload / 1000).toFixed(1))
        }
        FormHint {
            Layout.fillWidth: true
            visible: page.recommended !== null && page.recommended.id === page.encoding && page.recommended.needsFps > 0
            color: Theme.warning
            text: page.recommended ? qsTr("Your upload needs the canvas at %1 fps for this one.").arg(page.recommended.needsFps) : ""
        }
        FormHint {
            Layout.fillWidth: true
            visible: SpeedTest.phase === "failed"
            color: Theme.warning
            text: SpeedTest.error
        }
        FormHint {
            Layout.fillWidth: true
            text: qsTr("The test takes about 20 seconds against speed.cloudflare.com, can transfer a few GB on a fast connection, and picks the encoding that fits.")
        }
    }
    Item { Layout.fillHeight: true }
}
