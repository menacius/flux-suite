import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A transition's properties: its name and what its kind has to set, as the
 * properties of OBS's transitions (plugins/obs-transitions): the same
 * settings, ranges, defaults and order. */
FluxWindow {
    id: win
    property int transitionId: 0
    readonly property var info: EngineController.transitions.find(t => t.id === transitionId) || ({})
    readonly property var settings: info.settings || ({})
    readonly property string kind: info.kind || ""

    title: qsTr("Transition: %1").arg(info.name || "")
    width: 500
    height: 840
    minimumWidth: 460
    minimumHeight: 560

    readonly property bool stinger: kind === "stinger"
    property real progress: 0
    readonly property string previewSource: {
        const dirs = { left: 0, right: 1, up: 2, down: 3 }
        return "image://transition/" + kind + "?p=" + Math.round(progress * 1000)
            + "&dir=" + (dirs[get("direction", "left")] || 0)
            + "&in=" + (get("swipeIn", false) === true ? 1 : 0)
            + "&c=" + String(get("color", "#000000")).replace("#", "")
            + "&cp=" + get("colorPoint", 50)
            + "&pat=" + EngineController.wipePatternIndex(get("pattern", "linear_h"))
            + "&soft=" + get("softness", 3)
            + "&inv=" + (get("invert", false) === true ? 1 : 0)
    }
    /* A stinger's preview: its own video over A (before the point) or B. */
    property var media: ({})
    readonly property int mediaId: stinger ? (info.media || 0) : 0
    readonly property real duration: media.duration || 0
    readonly property real fps: media.fps > 0 ? media.fps : 30
    readonly property bool byFrame: get("pointType", "ms") === "frame"
    readonly property real pointSeconds: byFrame ? get("point", 500) / fps : get("point", 500) / 1000
    /* Where the preview stands, seconds into the video. */
    property real scrub: 0
    property bool playing: false
    /* The video is ready and stands where the bar says. */
    property bool placed_: false
    function look(seconds) {
        playing = false
        scrub = Math.max(0, Math.min(seconds, Math.max(0, duration - 1 / fps)))
        if (mediaId && !EngineController.transitioning)
            EngineController.mediaControl(mediaId, "hold", scrub)
    }
    function setPointHere() { set("point", Math.round(byFrame ? scrub * fps : scrub * 1000)) }
    onMediaIdChanged: { media = {}; placed_ = false; playing = false }
    Timer {
        interval: 40
        repeat: true
        triggeredOnStart: true
        running: win.visible && win.mediaId > 0
        onTriggered: {
            win.media = EngineController.mediaState(win.mediaId)
            if (!(win.duration > 0) || EngineController.transitioning) {
                win.placed_ = false
                win.playing = false
            } else if (!win.placed_) {
                win.placed_ = true
                win.look(win.pointSeconds)
            } else if (win.playing) {
                if (!win.media.waiting && !win.media.paused)
                    win.scrub = win.media.position
                if (win.media.ended)
                    win.look(win.pointSeconds)
            }
        }
    }

    function preview() {
        if (!stinger) {
            previewAnimation.restart()
        } else if (mediaId && duration > 0 && !EngineController.transitioning) {
            scrub = 0
            playing = true
            EngineController.mediaControl(mediaId, "seek", 0)
        }
    }
    SequentialAnimation {
        id: previewAnimation
        PauseAnimation { duration: 250 }
        NumberAnimation { target: win; property: "progress"; from: 0; to: 1; duration: Math.max(300, win.info.hasDuration ? EngineController.transitionMs : 700); easing.type: Easing.Linear }
        PauseAnimation { duration: 500 }
        onStopped: win.progress = 0
    }
    onKindChanged: progress = 0
    onVisibleChanged: {
        if (visible) {
            placed_ = false
            if (!stinger)
                preview()
        } else if (mediaId) {
            playing = false
            EngineController.mediaControl(mediaId, "rest")
        }
    }
    function edit(id) {
        transitionId = id
        open()
    }
    function set(key, value) { EngineController.setTransitionSetting(transitionId, key, value) }
    function get(key, fallback) { return settings[key] === undefined ? fallback : settings[key] }
    function seconds(s) { return s.toFixed(2) + " s" }
    onInfoChanged: if (visible && info.name === undefined) close()

    FileDialog {
        id: videoDialog
        title: qsTr("Stinger video")
        nameFilters: [qsTr("Video (*.mov *.webm *.mp4 *.mkv *.avi)"), qsTr("All files (*)")]
        onAccepted: win.set("path", selectedFile.toString())
    }
    FluxColorPopup { id: colorPopup }

    /* Every row: its name on the left, its control in one column. */
    component Label: Text {
        Layout.fillWidth: true
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        elide: Text.ElideRight
    }
    component Choice: RowLayout {
        id: choice
        property string label
        property string key
        property var options: []
        property string fallback
        property string iconName: "transition"
        property var icons: []
        /* What choosing does, if not just storing the id. */
        property var choose: (id) => win.set(choice.key, id)
        spacing: 8
        Label { text: choice.label }
        FormChoice {
            Layout.preferredWidth: 220
            model: choice.options
            iconName: choice.iconName
            icons: choice.icons
            textRole: "label"
            currentIndex: choice.options.findIndex(o => o.id === win.get(choice.key, choice.fallback))
            onActivated: (i) => choice.choose(choice.options[i].id)
        }
    }
    component Number: RowLayout {
        id: number
        property string label
        property string key
        property real fallback
        property string suffix
        property real from: -Infinity
        property real to: Infinity
        spacing: 8
        Label { text: number.label }
        NumberField {
            compact: true
            Layout.preferredWidth: 220
            suffix: number.suffix
            from: number.from
            to: number.to
            value: win.get(number.key, number.fallback)
            onCommitted: (v) => win.set(number.key, v)
        }
    }

    windowContent: ColumnLayout {
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            Layout.bottomMargin: 8
            spacing: 8
            /* The preview: A (blue) to B (orange) with these settings. */
            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: 250
                Layout.preferredWidth: 250 * 16 / 9
                color: "#000"
                border.color: Theme.border
                visible: win.kind !== "cut" && win.kind !== ""
                Item {
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    Image {
                        anchors.fill: parent
                        fillMode: Image.Stretch
                        cache: false
                        sourceSize: Qt.size(448, 252)
                        source: !win.stinger ? win.previewSource
                                             : "image://transition/cut?p=" + (win.scrub < win.pointSeconds ? 0 : 1000)
                    }
                    /* With a track matte only the stinger's half shows. */
                    SourcePreviewItem {
                        readonly property bool matte: win.get("trackMatte", false) === true
                        width: parent.width * (matte && win.get("matteLayout", "horizontal") === "horizontal" ? 2 : 1)
                        height: parent.height * (matte && win.get("matteLayout", "horizontal") === "vertical" ? 2 : 1)
                        visible: win.stinger
                        source: win.visible ? win.mediaId : 0
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: win.stinger && !(win.duration > 0)
                    text: win.get("path", "") === "" ? qsTr("Choose a video file") : qsTr("Loading the video…")
                    color: "white"
                    style: Text.Outline
                    styleColor: "black"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
            /* The stinger's time line: drag to the frame where the new scene
             * should take over, then set the point there. */
            FluxSlider {
                id: timeline
                Layout.fillWidth: true
                visible: win.stinger
                enabled: win.duration > 0 && !EngineController.transitioning
                from: 0
                to: Math.max(0.001, win.duration)
                value: win.scrub
                onMoved: win.look(value)
                Rectangle {
                    visible: win.duration > 0
                    x: timeline.leftPadding + Math.min(1, win.pointSeconds / timeline.to) * (timeline.availableWidth - 12) + 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: 2; height: 18
                    color: Theme.accentText
                }
            }
            RowLayout {
                visible: win.stinger
                spacing: 6
                FluxButton {
                    iconName: "previous"; compact: true; enabled: timeline.enabled
                    onClicked: win.look(win.scrub - 1 / win.fps)
                    ToolTip.visible: hovered; ToolTip.text: qsTr("One frame back")
                }
                FluxButton {
                    iconName: "next"; compact: true; enabled: timeline.enabled
                    onClicked: win.look(win.scrub + 1 / win.fps)
                    ToolTip.visible: hovered; ToolTip.text: qsTr("One frame forward")
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("%1 / %2  ·  frame %3").arg(win.seconds(win.scrub)).arg(win.seconds(win.duration))
                              .arg(Math.round(win.scrub * win.fps))
                    color: Theme.muted
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize
                }
                FluxButton {
                    text: qsTr("Set Transition Point Here"); compact: true; enabled: timeline.enabled
                    tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent
                    onClicked: win.setPointHere()
                }
            }
        }
        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: form.implicitHeight + 16
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
            id: form
            x: 14; y: 4
            width: scroller.width - 28
            spacing: 10
            RowLayout {
                spacing: 8
                Label { text: qsTr("Name") }
                FormField {
                    Layout.preferredWidth: 220
                    enabled: win.info.fixed !== true
                    text: win.info.name || ""
                    onEditingFinished: if (text !== win.info.name) EngineController.renameTransition(win.transitionId, text)
                }
            }

            /* Fade to Color: Color, Peak Color Point */
            RowLayout {
                visible: win.kind === "fade_color"
                spacing: 8
                Label { text: qsTr("Color") }
                Rectangle {
                    width: 24; height: 24; radius: Theme.r(4)
                    color: win.get("color", "#000000")
                    border.color: Theme.borderStrong
                }
                FormField {
                    Layout.preferredWidth: 80
                    text: win.get("color", "#000000")
                    onEditingFinished: if (/^#[0-9a-fA-F]{6}$/.test(text)) win.set("color", text.toLowerCase())
                }
                FluxButton {
                    id: colorButton
                    text: qsTr("Select Color"); compact: true
                    onClicked: colorPopup.choose(colorButton, win.get("color", "#000000"),
                                                 (c) => win.set("color", String(c).slice(0, 7).toLowerCase()), false, qsTr("Color"))
                }
            }
            RowLayout {
                visible: win.kind === "fade_color"
                spacing: 8
                Label { text: qsTr("Peak Color Point") }
                FluxSlider {
                    id: pointSlider
                    Layout.preferredWidth: 150
                    from: 0; to: 100; stepSize: 1
                    value: win.get("colorPoint", 50)
                    onMoved: win.set("colorPoint", Math.round(value))
                }
                NumberField { compact: true; Layout.preferredWidth: 62; suffix: "%"; from: 0; to: 100
                              value: win.get("colorPoint", 50); onCommitted: (v) => win.set("colorPoint", v) }
            }

            /* Swipe: Direction, Swipe In. Slide: Direction. */
            Choice {
                visible: win.kind === "swipe" || win.kind === "slide"
                icons: ["arrow-left", "arrow-right", "arrow-up", "arrow-down"]
                label: qsTr("Direction"); key: "direction"; fallback: "left"
                options: [{ id: "left", label: qsTr("Left") }, { id: "right", label: qsTr("Right") },
                          { id: "up", label: qsTr("Up") }, { id: "down", label: qsTr("Down") }]
            }
            FormCheck {
                visible: win.kind === "swipe"
                text: qsTr("Swipe In")
                checked: win.get("swipeIn", false) === true
                onToggled: win.set("swipeIn", checked)
            }

            /* Luma Wipe: Image, Softness (0 to 1, step 0.05, 0.03), Invert.
             * Softness is kept in hundredths. */
            Choice {
                visible: win.kind === "luma_wipe"
                label: qsTr("Image"); key: "pattern"; fallback: "linear_h"
                options: EngineController.wipePatterns.filter(o => !o.legacy || o.id === win.get("pattern", "linear_h"))
            }
            RowLayout {
                visible: win.kind === "luma_wipe"
                spacing: 8
                Label { text: qsTr("Softness") }
                NumberField {
                    compact: true
                    Layout.preferredWidth: 220
                    decimals: 2; step: 0.05; from: 0; to: 1
                    value: win.get("softness", 3) / 100
                    onCommitted: (v) => win.set("softness", Math.round(v * 100 * 1000) / 1000)
                }
            }
            FormCheck {
                visible: win.kind === "luma_wipe"
                text: qsTr("Invert")
                checked: win.get("invert", false) === true
                onToggled: win.set("invert", checked)
            }

            /* Stinger */
            RowLayout {
                visible: win.kind === "stinger"
                spacing: 8
                FormField {
                    Layout.fillWidth: true
                    readOnly: true
                    text: win.get("path", "")
                    placeholderText: qsTr("Video File")
                }
                FluxButton { text: qsTr("Browse…"); compact: true; onClicked: videoDialog.open() }
            }
            Text {
                visible: win.kind === "stinger"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Transparency works with ProRes 4444, QuickTime Animation and PNG in a .mov. A .webm shows without it.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            /* The point, under the time line that sets it. */
            Number {
                visible: win.stinger
                label: win.get("trackMatte", false) === true ? qsTr("Audio Transition Point") : qsTr("Transition Point")
                suffix: win.byFrame ? qsTr("frame") : "ms"
                key: "point"; fallback: 500; from: 0; to: 120000
            }
            Choice {
                visible: win.stinger
                icons: ["clock", "photo"]
                label: qsTr("Point measured in")
                key: "pointType"; fallback: "ms"
                /* The same moment in the other unit. */
                choose: (id) => {
                    const at = win.pointSeconds
                    if (id === win.get("pointType", "ms"))
                        return
                    win.set("pointType", id)
                    win.set("point", Math.round(id === "frame" ? at * win.fps : at * 1000))
                }
                options: [{ id: "ms", label: qsTr("Time") }, { id: "frame", label: qsTr("Frame") }]
            }
            FormCheck {
                visible: win.stinger
                text: qsTr("Use hardware decoding when available")
                checked: win.get("hardware", true) === true
                onToggled: win.set("hardware", checked)
            }
            FormCheck {
                id: preloadCheck
                visible: win.stinger
                text: qsTr("Preload Video to RAM")
                checked: win.get("preload", false) === true
                onToggled: win.set("preload", checked)
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Load the entire Stinger to RAM, avoiding real-time decoding during playback.\nRequires a lot of RAM (a typical 5 second 1080p60 video takes ~1 GB).")
            }
            /* Use a Track Matte: OBS's checkable group. */
            FormCheck {
                visible: win.kind === "stinger"
                text: qsTr("Use a Track Matte")
                checked: win.get("trackMatte", false) === true
                onToggled: win.set("trackMatte", checked)
            }
            ColumnLayout {
                visible: win.kind === "stinger" && win.get("trackMatte", false) === true
                Layout.fillWidth: true
                Layout.leftMargin: 18
                spacing: 10
                Choice {
                    Layout.fillWidth: true
                    iconName: "stack-2"
                    label: qsTr("Matte Layout"); key: "matteLayout"; fallback: "horizontal"
                    options: [{ id: "horizontal", label: qsTr("Same file, side-by-side (stinger on the left, track matte on the right)") },
                              { id: "vertical", label: qsTr("Same file, stacked (stinger on top, track matte at the bottom)") },
                              { id: "mask", label: qsTr("Mask only") }]
                }
                FormCheck {
                    text: qsTr("Invert Matte Colors")
                    checked: win.get("invertMatte", false) === true
                    onToggled: win.set("invertMatte", checked)
                }
            }
            Choice {
                visible: win.kind === "stinger"
                icons: ["volume-muted", "headphones", "volume"]
                label: qsTr("Audio Monitoring"); key: "monitor"; fallback: "off"
                options: [{ id: "off", label: qsTr("Monitor Off") }, { id: "only", label: qsTr("Monitor Only (mute output)") },
                          { id: "both", label: qsTr("Monitor and Output") }]
            }
            /* With more than one monitoring device, which of them hear it.
             * Nothing stored: the first; "-": none. */
            RowLayout {
                id: monitoredOn
                visible: win.kind === "stinger" && OutputController.monitors.length > 1
                enabled: win.get("monitor", "off") !== "off"
                opacity: enabled ? 1 : 0.5
                spacing: 8
                readonly property var chosen: {
                    const asked = String(win.get("monitorOn", "")).split(",").filter(id => id !== "")
                    return OutputController.monitors.map(m => m.id)
                        .filter((id, i) => asked.length ? asked.includes(id) : i === 0)
                }
                function choose(id, on) {
                    const ids = chosen.filter(other => other !== id)
                    if (on)
                        ids.push(id)
                    win.set("monitorOn", ids.length ? ids.join(",") : "-")
                }
                Label { text: qsTr("Monitored on"); Layout.alignment: Qt.AlignTop; Layout.topMargin: 4 }
                ColumnLayout {
                    Layout.preferredWidth: 220
                    Layout.maximumWidth: 220
                    spacing: 6
                    Repeater {
                        model: OutputController.monitors
                        delegate: FormCheck {
                            required property var modelData
                            Layout.fillWidth: true
                            text: modelData.name
                            checked: monitoredOn.chosen.indexOf(modelData.id) >= 0
                            onToggled: monitoredOn.choose(modelData.id, checked)
                        }
                    }
                }
            }
            Choice {
                visible: win.kind !== "cut" && win.kind !== ""
                iconName: "volume"
                label: qsTr("Audio Fade Style"); key: "audioFade"
                /* What each kind does by itself (ActiveTransition::AudioFade::Own). */
                fallback: win.stinger || win.kind === "fade_color" ? "fade_out_in" : "crossfade"
                options: [{ id: "fade_out_in", label: qsTr("Fade out → fade in") },
                          { id: "fade_cut", label: qsTr("Fade out → cut") },
                          { id: "cut_fade", label: qsTr("Cut → fade in") },
                          { id: "crossfade", label: qsTr("Crossfade") }]
            }
            Number {
                visible: win.stinger
                label: qsTr("Audio Transition In"); suffix: "ms"
                key: "audioInMs"; fallback: 0; from: 0; to: 120000
            }
            Number {
                visible: win.stinger
                label: qsTr("Audio Transition Out"); suffix: "ms"
                key: "audioOutMs"; fallback: 0; from: 0; to: 120000
            }
            Text {
                visible: win.stinger
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("In: how long after the stinger's start the sound of the scene that leaves is silent. Out: how long before the stinger's end the sound of the new scene starts to come in. With a cut in the Audio Fade Style, the sound cuts at that moment; a crossfade runs between the two. 0: that side follows the transition point. With either set, sounds that both scenes have go out and in too.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            Number { visible: win.stinger; label: qsTr("Volume"); suffix: "dB"; key: "volumeDb"; fallback: 0 }
            }
        }
        WindowFooter {
            onCloseClicked: win.close()
            FluxButton { text: qsTr("Defaults"); compact: true; onClicked: EngineController.resetTransitionSettings(win.transitionId) }
            FluxButton { text: qsTr("Preview Transition"); compact: true; iconName: "transition"; visible: win.kind !== "cut"; onClicked: win.preview() }
        }
    }
}
