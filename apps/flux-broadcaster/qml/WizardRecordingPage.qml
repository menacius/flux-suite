import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's page: where recordings go and how they are made. The first
 * recording output of the profile takes them. */
ColumnLayout {
    id: page
    property string folder
    property string format: "mkv"
    property string encoding
    /* Something was changed here: a profile without a recording output gets one. */
    property bool touched: false
    readonly property string encodingName: (encodings.find(e => e.id === encoding) || encodings[0]).label
    readonly property string summary: [shownFolder, format.toUpperCase(), encodingName].join(" · ")
    readonly property string shownFolder: folder.replace(/\//g, "\\")
    readonly property var encodings: [{ id: "", label: qsTr("As the output has it"), icon: "encode" }].concat(
        EncodingProfiles.profiles.filter(p => p.recording).map(p => ({ id: p.id, label: p.name, icon: "encode" })))
    spacing: 12

    function output() { return OutputController.outputs.find(o => o.kind === "record") || null }
    function load() {
        const now = output()
        folder = (now ? now.folder : "") || AppSettings.values.recordFolder || ""
        format = now && now.format ? now.format : "mkv"
        encoding = ""
        touched = false
    }
    function apply() {
        const now = output()
        if (!now && !touched)
            return
        const id = now ? now.id : OutputController.addOutput("record")
        OutputController.setOutputSetting(id, "folder", folder)
        OutputController.setOutputSetting(id, "format", format)
        if (encoding !== "")
            OutputController.applyProfile(id, encoding)
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Folder for recordings")
        onAccepted: {
            page.folder = decodeURIComponent(selectedFolder.toString().replace(/^file:\/{3}/, "").replace(/^file:/, ""))
            page.touched = true
        }
    }

    WizardHeading {
        title: qsTr("Recording")
        text: qsTr("What the Record button writes to your disk, with or without a stream.")
    }
    FormLabel { text: qsTr("Folder") }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        FormField { Layout.fillWidth: true; readOnly: true; text: page.shownFolder }
        FluxButton { text: qsTr("Browse…"); compact: true; onClicked: folderDialog.open() }
    }
    FormLabel { text: qsTr("Container") }
    WizardChoices {
        options: [{ value: "mkv", label: qsTr("MKV (survives a crash)") },
                  { value: "mp4", label: qsTr("MP4 (fragmented, survives a crash)") }]
                 .concat(page.format === "hls" ? [{ value: "hls", label: "HLS" }] : [])
        current: page.format
        onChosen: (value) => { page.format = value; page.touched = true }
    }
    FormLabel { text: qsTr("Quality") }
    SettingChoice {
        Layout.fillWidth: true
        iconName: "encode"
        options: page.encodings
        value: page.encoding
        onChosen: (id) => { page.encoding = id; page.touched = true }
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("“High quality” suits editing afterwards. HEVC and AV1 make smaller files, but not every program opens them.")
    }
    Item { Layout.fillHeight: true }
}
