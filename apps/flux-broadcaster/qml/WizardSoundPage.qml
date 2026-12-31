import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's page: the sound heard in every scene, kept with the scene
 * collection (capture), and where the user listens, kept with the profile
 * (monitoring). */
ColumnLayout {
    id: page
    property bool capture: true
    property bool monitoring: true
    /* A device's id, "" for Windows' default, or "none". */
    property string desktop: "none"
    property string microphone: "none"
    property string monitor
    property var outputs: []
    property var inputs: []
    readonly property var none: ({ id: "none", label: qsTr("None"), icon: "none" })
    readonly property string captureSummary: qsTr("Desktop: %1 · Microphone: %2").arg(nameOf(outputs, desktop)).arg(nameOf(inputs, microphone))
    readonly property string monitorSummary: nameOf(outputs, monitor)
    spacing: 12

    function nameOf(list, id) {
        if (id === "none")
            return none.label
        const device = list.find(d => d.id === id)
        return device ? device.label : qsTr("Device not found")
    }
    function first(kind) { return EngineController.globalAudio.find(a => a.kind === kind) || null }
    function read() {
        outputs = EngineController.targets("audio_output")
        inputs = EngineController.targets("audio_input")
    }
    /* As the collection and the profile in use have them. */
    function load() {
        read()
        const out = first("audio_output"), mic = first("audio_input")
        desktop = out ? out.device : "none"
        microphone = mic ? mic.device : "none"
        monitor = OutputController.monitors.length > 0 ? OutputController.monitors[0].device : ""
    }
    function applyOne(kind, device) {
        const now = first(kind)
        if (device === "none") {
            if (now)
                EngineController.removeGlobalAudio(now.source)
        } else if (now) {
            EngineController.setSourceSettings(now.source, { device: device })
        } else {
            EngineController.addGlobalAudio(kind, device, "")
        }
    }
    function apply() {
        if (capture) {
            applyOne("audio_output", desktop)
            applyOne("audio_input", microphone)
        }
        if (monitoring && OutputController.monitors.length > 0)
            OutputController.setMonitorOutput(OutputController.monitors[0].id, monitor)
    }

    WizardHeading {
        title: qsTr("Sound")
        text: page.capture ? qsTr("Heard in every scene. A camera's or a file's own sound comes with its source.") : ""
    }
    ColumnLayout {
        visible: page.capture
        Layout.fillWidth: true
        spacing: 8
        FormLabel { text: qsTr("Computer sound (desktop audio)") }
        SettingChoice {
            Layout.fillWidth: true
            iconName: "audio-desktop"
            options: [page.none].concat(page.outputs)
            value: page.desktop
            missing: qsTr("Device not found")
            onChosen: (id) => page.desktop = id
        }
        FormLabel { Layout.topMargin: 6; text: qsTr("Microphone") }
        SettingChoice {
            Layout.fillWidth: true
            iconName: "audio-input"
            options: [page.none].concat(page.inputs)
            value: page.microphone
            missing: qsTr("Device not found")
            onChosen: (id) => page.microphone = id
        }
    }
    ColumnLayout {
        visible: page.monitoring
        Layout.fillWidth: true
        Layout.topMargin: page.capture ? 6 : 0
        spacing: 8
        FormLabel { text: qsTr("Where you listen (monitoring)") }
        SettingChoice {
            Layout.fillWidth: true
            iconName: "headphones"
            options: page.outputs
            value: page.monitor
            missing: qsTr("Device not found")
            onChosen: (id) => page.monitor = id
        }
        FormHint {
            Layout.fillWidth: true
            text: qsTr("What you turn monitoring on for in the audio mixer plays there. Headphones keep it out of the microphone.")
        }
    }
    FluxButton { text: qsTr("Look for devices again"); iconName: "refresh"; compact: true; onClicked: page.read() }
    Item { Layout.fillHeight: true }
}
