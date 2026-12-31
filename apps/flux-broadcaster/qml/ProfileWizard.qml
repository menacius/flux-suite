import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A new profile: its name, the video, the stream, the recording and the
 * monitoring device. Skipping makes one with the usual outputs. */
WizardWindow {
    id: wizard
    title: qsTr("New profile")
    signal obsImportRequested()

    steps: [{ icon: "user-circle", label: qsTr("Name") }, { icon: "canvas-main", label: qsTr("Video") },
            { icon: "stream", label: qsTr("Stream") }, { icon: "record", label: qsTr("Recording") },
            { icon: "headphones", label: qsTr("Sound") }, { icon: "check", label: qsTr("Summary") }]
    skipTip: qsTr("Creates a profile with this name and the usual outputs, not set up yet")
    finishText: qsTr("Create")
    nextEnabled: name.problem === ""
    property string failure
    property bool keepAccounts: false
    readonly property bool busy: { void OutputController.status; return OutputController.anyActive() }
    skipEnabled: nextEnabled && !busy
    finishEnabled: !busy
    message: busy ? qsTr("Stop the outputs before switching the profile.") : failure

    onAboutToShow: {
        failure = ""
        keepAccounts = false
        name.load(qsTr("New profile"))
        video.load()
        stream.load(false)
        recording.load()
        sound.load()
    }
    onClosed: stream.stop()
    function create() {
        failure = ""
        const wanted = name.name.trim()
        const accounts = JSON.parse(JSON.stringify(Workspace.accounts))
        Workspace.create("profile", wanted)
        if (Workspace.profile !== wanted)
            return false
        if (keepAccounts)
            /* Their outputs are the other profile's. */
            Workspace.setAccounts(accounts.map(a => { delete a.output; return a }))
        return true
    }
    onSkipped: if (create()) close()
    onFinished: {
        if (!create())
            return
        video.apply()
        stream.apply()
        recording.apply()
        sound.apply()
        close()
    }
    Connections {
        target: Workspace
        enabled: wizard.visible
        function onError(message) { wizard.failure = message }
    }

    pages: [
        WizardNamePage {
            id: name
            kind: "profile"
            title: qsTr("New profile")
            text: qsTr("A profile is how you broadcast: the video, the outputs with their keys, the monitoring device and the accounts. The one in use now is saved and stays as it is.")
            onAccepted: wizard.step = 1
            onObsImportRequested: { wizard.close(); wizard.obsImportRequested() }
            FluxSwitch {
                visible: Workspace.accounts.length > 0
                text: qsTr("Take the accounts of “%1” along").arg(Workspace.profile)
                hint: qsTr("They stay signed in, with their chat and pages as docks.")
                checked: wizard.keepAccounts
                onToggled: (on) => wizard.keepAccounts = on
            }
        },
        WizardVideoPage { id: video },
        WizardStreamPage { id: stream; video: video },
        WizardRecordingPage { id: recording },
        WizardSoundPage { id: sound; capture: false },
        ColumnLayout {
            spacing: 14
            WizardHeading { title: qsTr("Summary"); text: qsTr("Create makes the profile and switches to it.") }
            WizardSummary {
                Layout.fillWidth: true
                rows: [{ icon: "user-circle", label: qsTr("Name"), value: name.name.trim() },
                       { icon: "canvas-main", label: qsTr("Video"), value: video.summary },
                       { icon: "stream", label: qsTr("Stream"), value: stream.summary },
                       { icon: "record", label: qsTr("Recording"), value: recording.summary },
                       { icon: "headphones", label: qsTr("Monitoring"), value: sound.monitorSummary }]
            }
            Item { Layout.fillHeight: true }
        }
    ]
}
