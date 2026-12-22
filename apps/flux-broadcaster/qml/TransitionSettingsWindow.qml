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
    width: 460
    height: 720
    minimumWidth: 420
    minimumHeight: 520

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
    function preview() { previewAnimation.restart() }
    SequentialAnimation {
        id: previewAnimation
        PauseAnimation { duration: 250 }
        NumberAnimation { target: win; property: "progress"; from: 0; to: 1; duration: Math.max(300, win.info.hasDuration ? EngineController.transitionMs : 700); easing.type: Easing.Linear }
        PauseAnimation { duration: 500 }
        onStopped: win.progress = 0
    }
    onKindChanged: progress = 0
    onVisibleChanged: if (visible) preview()
    function edit(id) {
        transitionId = id
        open()
    }
    function set(key, value) { EngineController.setTransitionSetting(transitionId, key, value) }
    function get(key, fallback) { return settings[key] === undefined ? fallback : settings[key] }
    onInfoChanged: if (visible && info.name === undefined) close()

    FileDialog {
        id: videoDialog
        title: qsTr("Stinger video")
        nameFilters: [qsTr("Video (*.mov *.webm *.mp4 *.mkv *.avi)"), qsTr("All files (*)")]
        onAccepted: win.set("path", selectedFile.toString())
    }
    FluxColorPopup { id: colorPopup }

    component Choice: RowLayout {
        id: choice
        property string label
        property string key
        property var options: []
        property string fallback
        property string iconName: "transition"
        property var icons: []
        spacing: 8
        Text { text: choice.label; Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
        FormChoice {
            Layout.preferredWidth: 200
            model: choice.options
            iconName: choice.iconName
            icons: choice.icons
            textRole: "label"
            currentIndex: choice.options.findIndex(o => o.id === win.get(choice.key, choice.fallback))
            onActivated: (i) => win.set(choice.key, choice.options[i].id)
        }
    }
    component Number: NumberField {
        property string key
        property real fallback
        value: win.get(key, fallback)
        onCommitted: (v) => win.set(key, v)
    }

    windowContent: ColumnLayout {
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            spacing: 10
            /* The preview: A (blue) to B (orange) with these settings. */
            Rectangle {
                id: previewFrame
                Layout.fillWidth: true
                Layout.preferredHeight: width * 9 / 16
                Layout.maximumHeight: 240
                color: "#000"
                border.color: Theme.border
                visible: win.kind !== "stinger" && win.kind !== "cut" && win.kind !== ""
                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    fillMode: Image.Stretch
                    cache: false
                    sourceSize: Qt.size(320, 180)
                    source: win.previewSource
                }
            }
            Text {
                visible: win.kind === "stinger"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("A stinger plays its own video, so it has no preview here: use Transition in the studio.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            RowLayout {
                spacing: 8
                Text { text: qsTr("Name"); Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
                FormField {
                    Layout.preferredWidth: 200
                    text: win.info.name || ""
                    onEditingFinished: if (text !== win.info.name) EngineController.renameTransition(win.transitionId, text)
                }
            }

            /* Fade to Color: Color, Peak Color Point */
            RowLayout {
                visible: win.kind === "fade_color"
                spacing: 8
                Text { text: qsTr("Color"); Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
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
                Text { text: qsTr("Peak Color Point"); Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
                FluxSlider {
                    id: pointSlider
                    Layout.preferredWidth: 150
                    from: 0; to: 100; stepSize: 1
                    value: win.get("colorPoint", 50)
                    onMoved: win.set("colorPoint", Math.round(value))
                }
                Number { compact: true; suffix: "%"; key: "colorPoint"; fallback: 50; from: 0; to: 100 }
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
            NumberField {
                visible: win.kind === "luma_wipe"
                label: qsTr("Softness")
                decimals: 2; step: 0.05; from: 0; to: 1
                value: win.get("softness", 3) / 100
                onCommitted: (v) => win.set("softness", Math.round(v * 100 * 1000) / 1000)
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
            /* OBS's order: Transition Point Type, hardware decoding, Preload
             * Video to RAM, Transition Point, the track matte, Audio
             * Monitoring, Audio Fade Style. */
            Choice {
                visible: win.kind === "stinger"
                icons: ["clock", "photo"]
                label: win.get("trackMatte", false) === true ? qsTr("Audio Transition Point Type") : qsTr("Transition Point Type")
                key: "pointType"; fallback: "ms"
                options: [{ id: "ms", label: qsTr("Time") }, { id: "frame", label: qsTr("Frame") }]
            }
            FormCheck {
                visible: win.kind === "stinger"
                text: qsTr("Use hardware decoding when available")
                checked: win.get("hardware", true) === true
                onToggled: win.set("hardware", checked)
            }
            FormCheck {
                id: preloadCheck
                visible: win.kind === "stinger"
                text: qsTr("Preload Video to RAM")
                checked: win.get("preload", false) === true
                onToggled: win.set("preload", checked)
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Load the entire Stinger to RAM, avoiding real-time decoding during playback.\nRequires a lot of RAM (a typical 5 second 1080p60 video takes ~1 GB).")
            }
            Number {
                visible: win.kind === "stinger"
                label: win.get("pointType", "ms") === "frame" ? qsTr("Transition Point (frame)") : qsTr("Transition Point")
                suffix: win.get("pointType", "ms") === "frame" ? "" : "ms"
                key: "point"; fallback: 500; from: 0; to: 120000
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
            Choice {
                visible: win.kind === "stinger"
                iconName: "volume"
                label: qsTr("Audio Fade Style"); key: "audioFade"; fallback: "fade_out_in"
                options: [{ id: "fade_out_in", label: qsTr("Fade out to transition point then fade in") },
                          { id: "crossfade", label: qsTr("Crossfade") }]
            }
            Number { visible: win.kind === "stinger"; label: qsTr("Volume"); suffix: "dB"; key: "volumeDb"; fallback: 0 }
            Item { Layout.fillHeight: true }
        }
        WindowFooter {
            onCloseClicked: win.close()
            FluxButton { text: qsTr("Defaults"); compact: true; onClicked: EngineController.resetTransitionSettings(win.transitionId) }
            FluxButton { text: qsTr("Preview Transition"); compact: true; iconName: "transition"; visible: win.kind !== "stinger"; onClicked: win.preview() }
        }
    }
}
