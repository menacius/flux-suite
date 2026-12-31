import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's page: the main canvas and the frame rate, kept with the profile. */
ColumnLayout {
    id: page
    property int videoWidth: 1920
    property int videoHeight: 1080
    property int fps: 60
    readonly property string summary: qsTr("%1 × %2, %3 fps").arg(videoWidth).arg(videoHeight).arg(fps)
    spacing: 14

    function load() {
        const v = EngineController.video
        videoWidth = v.width; videoHeight = v.height; fps = v.fps
    }
    /* "" or what went wrong. */
    function apply() { return EngineController.setVideo(videoWidth, videoHeight, fps) }

    readonly property var sizes: {
        const list = [[1280, 720], [1920, 1080], [2560, 1440], [3840, 2160], [1080, 1920]]
        const now = EngineController.video
        if (!list.some(s => s[0] === now.width && s[1] === now.height))
            list.push([now.width, now.height])
        return list.map(s => ({ value: s[0] + "x" + s[1], label: s[0] + " × " + s[1],
                                icon: s[1] > s[0] ? "canvas-vertical" : "canvas-main" }))
    }
    readonly property var rates: {
        const list = [24, 25, 30, 50, 60, 120]
        if (list.indexOf(EngineController.video.fps) < 0)
            list.push(EngineController.video.fps)
        return list.map(f => ({ value: f, label: f + " fps" }))
    }

    WizardHeading {
        title: qsTr("Video")
        text: qsTr("The picture everything is made at. It can be changed later in Settings → Video.")
    }
    FormLabel { text: qsTr("Canvas size") }
    WizardChoices {
        options: page.sizes
        current: page.videoWidth + "x" + page.videoHeight
        onChosen: (value) => {
            const parts = value.split("x")
            page.videoWidth = parseInt(parts[0])
            page.videoHeight = parseInt(parts[1])
        }
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("1920 × 1080 suits most broadcasts. 1080 × 1920 is for vertical ones only; a vertical canvas beside the main one can be added at any time, above the monitors.")
    }
    FormLabel { text: qsTr("Frame rate") }
    WizardChoices {
        options: page.rates
        current: page.fps
        onChosen: (value) => page.fps = value
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("60 for games and fast movement, 30 for talk. 25 or 50 when your cameras or your lights run at 50 Hz, as in Europe.")
    }
    Item { Layout.fillHeight: true }
}
