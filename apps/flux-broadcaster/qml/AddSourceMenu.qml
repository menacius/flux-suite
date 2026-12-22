import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Adding a source, as OBS 33 does: the + button opens a menu of the kinds of
 * source; the kind chosen opens "Create/Select Source", where a new source is
 * named (or one the collection already has is added again) and made visible
 * or not; then the new source's properties open, where its device, file or
 * page is set. open(item) shows the menu at a button; the signal added()
 * says a source was created that wants its properties. */
Item {
    id: root
    property string kind: ""
    property var choices: []
    property var existing: []
    signal added()

    /* Alphabetical by the name shown, as OBS lists them. */
    readonly property var kinds: kindList.slice().sort((a, b) => a.label.localeCompare(b.label))
    readonly property var kindList: [
        { k: "audio_app", icon: "audio-app", label: qsTr("Application Audio Capture"), name: qsTr("Application Audio") },
        { k: "audio_input", icon: "audio-input", label: qsTr("Audio Input Capture"), name: qsTr("Audio Input Capture") },
        { k: "audio_output", icon: "audio-desktop", label: qsTr("Audio Output Capture"), name: qsTr("Audio Output Capture") },
        { k: "browser", icon: "source-browser", label: qsTr("Browser"), name: qsTr("Browser") },
        { k: "color", icon: "source-color", label: qsTr("Color Source"), name: qsTr("Color Source") },
        { k: "display", icon: "source-display", label: qsTr("Display Capture"), name: qsTr("Display Capture") },
        { k: "title", icon: "source-title", label: qsTr("Graphic"), name: qsTr("Graphic") },
        { k: "image", icon: "source-image", label: qsTr("Image"), name: qsTr("Image") },
        { k: "media", icon: "source-media", label: qsTr("Media Source"), name: qsTr("Media Source") },
        { k: "ndi", icon: "source-ndi", label: qsTr("NDI Source"), name: qsTr("NDI Source") },
        { k: "plugin", icon: "plugin", label: qsTr("Plugin Source"), name: qsTr("Plugin Source") },
        { k: "scene", icon: "scene", label: qsTr("Scene"), name: qsTr("Scene") },
        { k: "slideshow", icon: "source-slideshow", label: qsTr("Image Slideshow"), name: qsTr("Image Slideshow") },
        { k: "test_pattern", icon: "source-test-pattern", label: qsTr("Test Pattern"), name: qsTr("Test Pattern") },
        { k: "camera", icon: "source-camera", label: qsTr("Video Capture Device"), name: qsTr("Video Capture Device") },
        { k: "whip", icon: "source-whip", label: qsTr("WHIP Input"), name: qsTr("WHIP Input") },
        { k: "window", icon: "source-window", label: qsTr("Window Capture"), name: qsTr("Window Capture") }
    ]
    readonly property var current: kinds.find(k => k.k === kind) || ({})
    /* A kind that is given a file or an address in the dialog. */
    readonly property bool pathKind: kind === "image" || kind === "media" || kind === "browser"
    /* A kind that is given one of a list. */
    readonly property bool listKind: !pathKind && kind !== "color" && kind !== "test_pattern" && kind !== "whip" && kind !== "slideshow"
    readonly property bool adding: dialog.visible && tabs.current === 0

    function open(anchor) {
        if (anchor)
            typeMenu.popup(anchor, 0, anchor.height)
        else
            typeMenu.popup()
    }
    function begin(k) {
        kind = k
        existing = EngineController.existingSources(k)
        choices = []
        if (k === "title")
            EngineController.refreshMotionTitles()
        else if (listKind)
            choices = EngineController.targets(k)
        nameField.text = current.name
        pathField.text = ""
        visibleCheck.checked = true
        tabs.current = 0
        existingChoice.currentIndex = existing.length > 0 ? 0 : -1
        listChoice.currentIndex = 0
        dialog.open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    readonly property var options: kind === "title" ? EngineController.motionTitles : choices
    function localPath(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/{3}/, "").replace(/^file:/, ""))
    }
    function create() {
        const typed = nameField.text.trim()
        let target = ""
        let label = ""
        if (kind === "color") {
            target = "#202a44"
        } else if (pathKind) {
            target = pathField.text.trim()
            if (kind === "browser")
                target = target === "" ? "about:blank" : /^[a-z][a-z0-9+.-]*:/i.test(target) ? target : "https://" + target
        } else if (listKind) {
            const choice = options[listChoice.currentIndex]
            if (choice) {
                target = choice.id
                /* The default device keeps the usual name. */
                label = choice.id === "" && kind === "audio_input" ? qsTr("Mic/Aux")
                      : choice.id === "" && kind === "audio_output" ? qsTr("Desktop audio") : choice.label
            }
        }
        EngineController.addSource(kind, target, label, typed === current.name ? "" : typed, visibleCheck.checked)
        const done = !(kind === "image" || kind === "title" || (kind === "media" && target !== ""))
        if (done)
            added()
    }

    FluxMenu {
        id: typeMenu
        Repeater {
            model: root.kinds
            delegate: FluxMenuItem {
                required property var modelData
                iconName: modelData.icon
                text: modelData.label
                onTriggered: root.begin(modelData.k)
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: root.kind === "image" ? qsTr("Choose an image") : root.kind === "browser" ? qsTr("Choose a page") : qsTr("Choose a media file")
        nameFilters: root.kind === "image" ? [qsTr("Images (*.png *.jpg *.jpeg *.jfif *.bmp *.tif *.tiff *.ico *.heic *.avif *.gif *.webp *.exr)")]
                   : root.kind === "browser" ? [qsTr("Web pages (*.html *.htm)"), qsTr("All files (*)")]
                   : [qsTr("Media (*.mp4 *.m4v *.mkv *.mov *.webm *.avi *.ts *.m2ts *.mts *.mxf *.flv *.wmv *.mpg *.mpeg *.ogv *.3gp *.gif *.webp *.mp3 *.wav *.flac *.ogg *.opus *.m4a *.aac *.wma *.aiff *.ac3)"),
                      qsTr("All files (*)")]
        onAccepted: pathField.text = root.localPath(selectedFile)
    }

    FluxDialog {
        id: dialog
        title: qsTr("Create/Select Source")
        width: 420
        acceptText: qsTr("OK")
        /* An image needs its file; the rest are set in their properties. */
        acceptEnabled: tabs.current === 1 ? root.existing.length > 0 : root.kind !== "image" || pathField.text.trim() !== ""
        onAccepted: tabs.current === 0 ? root.create() : existingChoice.currentIndex >= 0
                    ? EngineController.addExistingSource(root.existing[existingChoice.currentIndex].source, visibleCheck.checked) : 0

        ColumnLayout {
            width: dialog.availableWidth
            spacing: 8
            FormTabs {
                id: tabs
                visible: root.existing.length > 0
                labels: [qsTr("Create new"), qsTr("Add existing")]
                controlled: true
                onPicked: (index) => current = index
            }
            Text {
                visible: root.existing.length === 0
                text: qsTr("Create new")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.capitalization: Font.AllUppercase
            }

            /* Create new */
            FormField {
                id: nameField
                visible: tabs.current === 0
                Layout.fillWidth: true
                placeholderText: qsTr("Name")
                onAccepted: dialog.accept()
            }
            RowLayout {
                visible: tabs.current === 0 && root.pathKind
                Layout.fillWidth: true
                spacing: 6
                FormField {
                    id: pathField
                    Layout.fillWidth: true
                    placeholderText: root.kind === "browser" ? "https://" : root.kind === "media" ? qsTr("File, or srt://host:9000") : qsTr("Image file")
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize
                }
                FluxButton {
                    text: qsTr("Browse…")
                    compact: true
                    onClicked: fileDialog.open()
                }
            }
            FormChoice {
                id: listChoice
                visible: tabs.current === 0 && root.listKind && root.options.length > 0
                Layout.fillWidth: true
                model: root.options
                textRole: "label"
                iconName: root.current.icon || "dots"
            }
            Text {
                visible: tabs.current === 0 && root.listKind && root.options.length === 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: root.kind === "title" ? (EngineController.motionState === "loading" ? qsTr("Starting Graphics…")
                                              : EngineController.motionState !== "" ? EngineController.motionState : qsTr("No graphics yet"))
                    : root.kind === "camera" ? qsTr("No cameras found")
                    : root.kind === "ndi" ? qsTr("No NDI sources found yet. They appear as they answer.")
                    : root.kind === "plugin" ? qsTr("No plugin offers a source. Plugins go in the plugins folder of the data folder (Settings → Plugins).")
                    : qsTr("Nothing to capture")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }

            /* Add existing */
            FormChoice {
                id: existingChoice
                visible: tabs.current === 1
                Layout.fillWidth: true
                model: root.existing
                textRole: "name"
                iconName: "copy"
            }

            FormCheck {
                id: visibleCheck
                Layout.fillWidth: true
                text: qsTr("Make source visible")
                checked: true
            }
        }
    }
}
