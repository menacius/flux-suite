import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A transition's properties: its name and what its kind has to set. */
FluxWindow {
    id: win
    property int transitionId: 0
    readonly property var info: EngineController.transitions.find(t => t.id === transitionId) || ({})
    readonly property var settings: info.settings || ({})
    readonly property string kind: info.kind || ""

    title: qsTr("Transition: %1").arg(info.name || "")
    width: 460
    height: 640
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
            + "&pat=" + EngineController.wipePatternIndex(get("pattern", "left_to_right"))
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

            /* Fade to Color */
            RowLayout {
                visible: win.kind === "fade_color"
                spacing: 8
                Text { text: qsTr("Color"); Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
                Repeater {
                    model: ["#000000", "#ffffff", "#c0392b", "#1f618d"]
                    delegate: Rectangle {
                        required property string modelData
                        width: 24; height: 24; radius: Theme.r(4)
                        color: modelData
                        border.width: win.get("color", "#000000") === modelData ? 2 : 1
                        border.color: win.get("color", "#000000") === modelData ? Theme.accent : Theme.borderStrong
                        TapHandler { onTapped: win.set("color", parent.modelData) }
                    }
                }
                FormField {
                    Layout.preferredWidth: 80
                    text: win.get("color", "#000000")
                    onEditingFinished: if (/^#[0-9a-fA-F]{6}$/.test(text)) win.set("color", text.toLowerCase())
                }
            }
            Number { visible: win.kind === "fade_color"; label: qsTr("Point at which it is all color"); suffix: "%"; key: "colorPoint"; fallback: 50 }

            /* Swipe and Slide */
            Choice {
                visible: win.kind === "swipe" || win.kind === "slide"
                icons: ["arrow-left", "arrow-right", "arrow-up", "arrow-down"]
                label: qsTr("Direction"); key: "direction"; fallback: "left"
                options: [{ id: "left", label: qsTr("Left") }, { id: "right", label: qsTr("Right") },
                          { id: "up", label: qsTr("Up") }, { id: "down", label: qsTr("Down") }]
            }
            FormCheck {
                visible: win.kind === "swipe"
                text: qsTr("Swipe in: the new scene comes over the old one")
                checked: win.get("swipeIn", false) === true
                onToggled: win.set("swipeIn", checked)
            }

            /* Luma Wipe */
            Choice {
                visible: win.kind === "luma_wipe"
                label: qsTr("Pattern"); key: "pattern"; fallback: "left_to_right"
                options: EngineController.wipePatterns.filter(o => !o.legacy || o.id === win.get("pattern", "left_to_right"))
            }
            Number { visible: win.kind === "luma_wipe"; label: qsTr("Softness"); suffix: "%"; key: "softness"; fallback: 3 }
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
                    placeholderText: qsTr("No video chosen")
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
            Choice {
                visible: win.kind === "stinger"
                icons: ["clock", "photo"]
                label: qsTr("Transition point in"); key: "pointType"; fallback: "ms"
                options: [{ id: "ms", label: qsTr("Time (ms)") }, { id: "frame", label: qsTr("Frames") }]
            }
            Number {
                visible: win.kind === "stinger"
                label: qsTr("Transition point")
                suffix: win.get("pointType", "ms") === "frame" ? qsTr("frame") : "ms"
                key: "point"; fallback: 500
            }
            Choice {
                visible: win.kind === "stinger"
                iconName: "volume"
                label: qsTr("Audio fade style"); key: "audioFade"; fallback: "fade_out_in"
                options: [{ id: "fade_out_in", label: qsTr("Fade out, then fade in") }, { id: "crossfade", label: qsTr("Crossfade") }]
            }
            Choice {
                visible: win.kind === "stinger"
                icons: ["volume-muted", "headphones", "volume"]
                label: qsTr("Audio monitoring"); key: "monitor"; fallback: "off"
                options: [{ id: "off", label: qsTr("Off") }, { id: "only", label: qsTr("Monitor only") },
                          { id: "both", label: qsTr("Monitor and output") }]
            }
            Number { visible: win.kind === "stinger"; label: qsTr("Volume"); suffix: "dB"; key: "volumeDb"; fallback: 0 }
            FormCheck {
                visible: win.kind === "stinger"
                text: qsTr("Hardware decoding")
                checked: win.get("hardware", true) === true
                onToggled: win.set("hardware", checked)
            }
            Item { Layout.fillHeight: true }
        }
        WindowFooter {
            onCloseClicked: win.close()
            FluxButton { text: qsTr("Defaults"); compact: true; onClicked: EngineController.resetTransitionSettings(win.transitionId) }
            FluxButton { text: qsTr("Preview Transition"); compact: true; iconName: "transition"; visible: win.kind !== "stinger"; onClicked: win.preview() }
        }
    }
}
