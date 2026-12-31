import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* The first setup: opens by itself on a new install (settings.json
 * "setupPending"), and from Settings → General. It sets up the scene
 * collection and the profile in use, starting from what they have.
 * Skipping it, or closing it, leaves them as they are; only the language and
 * the theme are set as they are chosen. */
WizardWindow {
    id: wizard
    title: qsTr("Setup wizard")
    signal obsImportRequested()
    signal restartRequested()
    /* The program closes: the wizard is not over, and comes back. */
    property bool leaving: false
    property bool applying: false
    property string failure

    steps: [{ icon: "star", label: qsTr("Welcome") }, { icon: "canvas-main", label: qsTr("Video") },
            { icon: "stream", label: qsTr("Stream") }, { icon: "record", label: qsTr("Recording") },
            { icon: "headphones", label: qsTr("Sound") }, { icon: "scene", label: qsTr("Scenes") },
            { icon: "check", label: qsTr("Summary") }]
    skipTip: qsTr("Your scenes, video and outputs stay as they are. You can run the wizard later from Settings → General.")
    readonly property bool busy: { void OutputController.status; return OutputController.anyActive() }
    finishEnabled: !busy
    working: scenes.preparing
    workingText: qsTr("Adding the graphics…")
    message: busy ? qsTr("Stop the outputs before changing the setup.") : failure
    readonly property bool otherLanguage: Languages.resolve(AppSettings.values.language || "") !== Languages.current

    function load() {
        failure = ""
        video.load()
        stream.load(true)
        recording.load()
        sound.load()
        scenes.load()
    }
    onAboutToShow: { load(); ObsImporter.scan() }
    onClosing: if (!leaving) AppSettings.setValue("setupPending", false)
    onClosed: stream.stop()
    onSkipped: close()
    onFinished: {
        failure = video.apply()
        if (failure !== "") {
            step = 1
            return
        }
        applying = true
        stream.apply()
        recording.apply()
        AppSettings.setValue("recordFolder", recording.folder)
        sound.apply()
        scenes.prepare(() => { wizard.applying = false; wizard.close() })
    }
    Connections {
        target: Workspace
        enabled: wizard.visible && !wizard.applying
        /* Another collection or profile, as after an import: what it has. */
        function onChanged() { wizard.load() }
    }

    pages: [
        ColumnLayout {
            spacing: 14
            WizardHeading {
                title: qsTr("Welcome to Flux Broadcaster")
                text: qsTr("A few questions set up the picture, the stream, recordings, sound and your first scenes. Every step can be left as it is. Language and theme change at once; everything else only with the last step.")
            }
            FormLabel { text: qsTr("Language") }
            WizardChoices {
                options: Languages.available
                current: AppSettings.values.language || ""
                onChosen: (value) => AppSettings.setValue("language", value)
            }
            RowLayout {
                visible: wizard.otherLanguage
                Layout.fillWidth: true
                spacing: 8
                FormHint { Layout.fillWidth: true; text: qsTr("The language changes at the next start; the wizard opens again there.") }
                FluxButton {
                    text: qsTr("Restart now")
                    iconName: "refresh"
                    compact: true
                    enabled: !wizard.busy
                    onClicked: {
                        AppSettings.setValue("setupPending", true)
                        wizard.leaving = true
                        wizard.restartRequested()
                    }
                }
            }
            FormLabel { text: qsTr("Theme") }
            WizardChoices {
                options: Themes.themes.map(t => ({ value: t.id, label: t.name }))
                current: Themes.selected
                onChosen: (value) => Themes.select(value)
            }
            ColumnLayout {
                visible: ObsImporter.collections.length > 0 || ObsImporter.profiles.length > 0
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
                FormHint {
                    Layout.fillWidth: true
                    text: qsTr("OBS Studio is set up on this computer: its scenes and profiles can come here. Nothing of OBS changes.")
                }
                FluxButton {
                    text: qsTr("Import from OBS Studio…")
                    iconName: "file-import"
                    compact: true
                    onClicked: wizard.obsImportRequested()
                }
            }
            Item { Layout.fillHeight: true }
        },
        WizardVideoPage { id: video },
        WizardStreamPage { id: stream; video: video },
        WizardRecordingPage { id: recording },
        WizardSoundPage { id: sound },
        WizardScenesPage {
            id: scenes
            existing: EngineController.scenes.length > 1
                      || (EngineController.scenes.length === 1 && EngineController.scenes[0].layerCount > 0)
        },
        ColumnLayout {
            spacing: 14
            WizardHeading {
                title: qsTr("Summary")
                text: qsTr("Finish applies these to the scene collection “%1” and the profile “%2”.").arg(Workspace.collection).arg(Workspace.profile)
            }
            WizardSummary {
                Layout.fillWidth: true
                rows: [{ icon: "canvas-main", label: qsTr("Video"), value: video.summary },
                       { icon: "stream", label: qsTr("Stream"), value: stream.summary },
                       { icon: "record", label: qsTr("Recording"), value: recording.summary },
                       { icon: "headphones", label: qsTr("Sound"), value: sound.captureSummary },
                       { icon: "headphones", label: qsTr("Monitoring"), value: sound.monitorSummary },
                       { icon: "scene", label: qsTr("Scenes"), value: scenes.summary },
                       { icon: "source-title", label: qsTr("Graphics"), value: scenes.graphicsSummary }]
            }
            Item { Layout.fillHeight: true }
        }
    ]
}
