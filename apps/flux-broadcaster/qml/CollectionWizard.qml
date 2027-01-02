import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A new scene collection: its name, the scenes to begin with and the sound of
 * every scene. Skipping makes an empty one with the name. */
WizardWindow {
    id: wizard
    title: qsTr("New scene collection")
    signal obsImportRequested()

    steps: [{ icon: "folders", label: qsTr("Name") }, { icon: "scene", label: qsTr("Scenes") },
            { icon: "headphones", label: qsTr("Sound") }, { icon: "check", label: qsTr("Summary") }]
    skipTip: qsTr("Creates an empty scene collection with this name")
    finishText: qsTr("Create")
    nextEnabled: name.problem === ""
    property string failure
    readonly property bool busy: { void OutputController.status; return OutputController.anyActive() }
    skipEnabled: nextEnabled && !busy
    finishEnabled: !busy
    working: scenes.preparing
    workingText: qsTr("Adding the graphics…")
    message: busy ? qsTr("Stop the outputs before switching the scene collection.") : failure

    onAboutToShow: {
        failure = ""
        name.load(qsTr("New collection"))
        scenes.load()
        sound.load()
    }
    function create() {
        failure = ""
        const wanted = name.name.trim()
        Workspace.create("collection", wanted)
        return Workspace.collection === wanted
    }
    onSkipped: if (create()) close()
    onFinished: {
        if (!create())
            return
        sound.apply()
        scenes.prepare(() => wizard.close())
    }
    Connections {
        target: Workspace
        enabled: wizard.visible
        function onError(message) { wizard.failure = message }
    }

    pages: [
        WizardNamePage {
            id: name
            kind: "collection"
            title: qsTr("New scene collection")
            text: qsTr("A scene collection is your scenes and sources, with their media, sound and hotkeys: one for each show. The one open now is saved and stays as it is.")
            onAccepted: wizard.step = 1
            onObsImportRequested: { wizard.close(); wizard.obsImportRequested() }
        },
        WizardScenesPage { id: scenes },
        WizardSoundPage { id: sound; monitoring: false },
        ColumnLayout {
            spacing: 14
            WizardHeading { title: qsTr("Summary"); text: qsTr("Create makes the scene collection and opens it.") }
            WizardSummary {
                Layout.fillWidth: true
                rows: [{ icon: "folders", label: qsTr("Name"), value: name.name.trim() },
                       { icon: "scene", label: qsTr("Scenes"), value: scenes.summary },
                       { icon: "source-title", label: qsTr("Graphics"), value: scenes.graphicsSummary },
                       { icon: "headphones", label: qsTr("Sound"), value: sound.captureSummary }]
            }
            Item { Layout.fillHeight: true }
        }
    ]
}
