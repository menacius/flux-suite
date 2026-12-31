import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Scene collections and profiles of OBS Studio, brought in as new ones here
 * (ObsImporter): pick them, import, and read what could not come as it was. */
FluxWindow {
    id: window
    title: qsTr("Import from OBS Studio")
    width: 720
    height: 640
    minimumWidth: 560
    minimumHeight: 420

    /* file or folder -> true */
    property var picked: ({})
    property var result: null
    property bool busy: false
    readonly property int count: Object.keys(picked).length

    onAboutToShow: { picked = {}; result = null; ObsImporter.scan() }

    function pick(key, on) {
        const next = Object.assign({}, picked)
        if (on) next[key] = true
        else delete next[key]
        picked = next
    }
    function run() {
        const collections = ObsImporter.collections.map(c => c.file).filter(f => picked[f])
        const profiles = ObsImporter.profiles.map(p => p.folder).filter(f => picked[f])
        busy = true
        /* A frame to say so before the work. */
        Qt.callLater(() => { result = ObsImporter.run(collections, profiles); busy = false })
    }
    readonly property string firstCollection: {
        const found = result ? result.imported.find(i => i.kind === "collection") : undefined
        return found ? found.name : ""
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("OBS Studio's settings folder")
        onAccepted: { window.picked = {}; ObsImporter.chooseFolder(selectedFolder) }
    }

    component Note: Text {
        Layout.fillWidth: true
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
    }
    component Line: Text {
        Layout.fillWidth: true
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
    }

    windowContent: ColumnLayout {
        spacing: 0

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            clip: true
            contentWidth: availableWidth

            ColumnLayout {
                width: scroll.availableWidth
                spacing: 6

                /* What to bring. */
                ColumnLayout {
                    visible: window.result === null
                    Layout.fillWidth: true
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        Note { text: ObsImporter.folder }
                        FluxButton { text: qsTr("Choose folder…"); compact: true; onClicked: folderDialog.open() }
                    }
                    Line {
                        visible: ObsImporter.collections.length === 0 && ObsImporter.profiles.length === 0
                        text: qsTr("No OBS Studio scene collections or profiles are in this folder.")
                    }
                    FormHeading {
                        visible: ObsImporter.collections.length > 0
                        text: Theme.capitals(qsTr("Scene collections"))
                    }
                    Note {
                        visible: ObsImporter.collections.length > 0
                        text: qsTr("Scenes, sources, filters and transitions, with their graphics, variables and data sources.")
                    }
                    Repeater {
                        model: ObsImporter.collections
                        delegate: FormCheck {
                            required property var modelData
                            text: qsTr("%1 · %n scene(s)", "", modelData.scenes).arg(modelData.name)
                            checked: window.picked[modelData.file] === true
                            onToggled: window.pick(modelData.file, checked)
                        }
                    }
                    FormHeading {
                        visible: ObsImporter.profiles.length > 0
                        topPadding: 8
                        text: Theme.capitals(qsTr("Profiles"))
                    }
                    Note {
                        visible: ObsImporter.profiles.length > 0
                        text: qsTr("Canvas, frame rate, monitoring device and the stream, recording and replay outputs, with the stream key.")
                    }
                    Repeater {
                        model: ObsImporter.profiles
                        delegate: FormCheck {
                            required property var modelData
                            text: qsTr("%1 · %2×%3, %4 fps").arg(modelData.name).arg(modelData.width)
                                      .arg(modelData.height).arg(modelData.fps)
                            checked: window.picked[modelData.folder] === true
                            onToggled: window.pick(modelData.folder, checked)
                        }
                    }
                }

                /* What came. */
                ColumnLayout {
                    visible: window.result !== null
                    Layout.fillWidth: true
                    spacing: 6
                    FormHeading { text: Theme.capitals(qsTr("Imported")) }
                    Repeater {
                        model: window.result ? window.result.imported : []
                        delegate: Line {
                            required property var modelData
                            text: modelData.kind === "profile"
                                  ? qsTr("Profile “%1”").arg(modelData.name)
                                  : qsTr("Scene collection “%1” · %n graphic(s)", "", modelData.graphics).arg(modelData.name)
                        }
                    }
                    Line {
                        visible: window.result !== null && window.result.imported.length === 0
                        text: qsTr("Nothing was imported.")
                    }
                    FormHeading {
                        visible: window.result !== null && window.result.notes.length > 0
                        topPadding: 8
                        text: Theme.capitals(qsTr("To check"))
                    }
                    Repeater {
                        model: window.result ? window.result.notes : []
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 2
                            Line { text: modelData.name; font.weight: Font.Bold }
                            Repeater {
                                model: modelData.lines
                                delegate: Note {
                                    required property string modelData
                                    text: "• " + modelData
                                }
                            }
                        }
                    }
                }
            }
        }

        WindowFooter {
            calm: true
            message: window.busy ? qsTr("Importing…")
                     : window.result ? "" : qsTr("Nothing you have here is changed or replaced.")
            onCloseClicked: window.close()

            FluxButton {
                visible: window.result === null
                text: qsTr("Import")
                tone: Theme.accent
                enabled: window.count > 0 && !window.busy
                onClicked: window.run()
            }
            FluxButton {
                visible: window.firstCollection !== "" && !Workspace.collectionFixed
                text: qsTr("Open “%1”").arg(window.firstCollection)
                onClicked: { Workspace.switchTo("collection", window.firstCollection); window.close() }
            }
        }
    }
}
