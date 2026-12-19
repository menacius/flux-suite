import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Choose a kind of source, then (for capture, cameras, devices, NDI and
 * applications) which one; media takes a file or a URL. */
Popup {
    id: popup
    width: 300
    height: Math.min(contentColumn.implicitHeight + 16, 620)
    padding: 8
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string kind: ""
    /* A source was added that is of use only after a look at its settings. */
    signal added()
    property var choices: []

    function choose(k) {
        if (k === "image") {
            close()
            imageDialog.open()
        } else if (k === "test_pattern" || k === "color") {
            EngineController.addSource(k, k === "color" ? "#202a44" : "", "")
            close()
        } else if (k === "whip") {
            EngineController.addSource(k, "", "")
            close()
            added()
        } else if (k === "media" || k === "browser") {
            kind = k
            choices = []
        } else if (k === "title") {
            kind = k
            choices = []
            EngineController.refreshMotionTitles()
        } else {
            kind = k
            choices = EngineController.targets(k)
        }
    }

    onAboutToShow: { kind = ""; choices = [] }

    background: Rectangle {
        color: Theme.raised
        radius: Theme.radius
        border.color: Theme.borderStrong
    }

    FileDialog {
        id: imageDialog
        title: qsTr("Add an image")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff *.webp)")]
        onAccepted: EngineController.addImage(selectedFile)
    }
    FileDialog {
        id: pageDialog
        title: qsTr("Add a page")
        nameFilters: [qsTr("Web pages (*.html *.htm)"), qsTr("All files (*)")]
        onAccepted: {
            EngineController.addSource("browser", decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")), "")
            popup.close()
        }
    }
    FileDialog {
        id: mediaDialog
        title: qsTr("Add a media file")
        nameFilters: [qsTr("Media (*.mp4 *.mkv *.mov *.webm *.avi *.ts *.m2ts *.flv *.mxf *.gif *.mp3 *.wav *.flac *.ogg *.m4a *.aac)"),
                      qsTr("All files (*)")]
        onAccepted: { EngineController.addMedia(selectedFile); popup.close() }
    }

    contentItem: Flickable {
        contentHeight: contentColumn.implicitHeight
        clip: true
        Column {
            id: contentColumn
            width: parent.width
            spacing: 2

            Text {
                text: popup.kind === "" ? qsTr("Add a source") :
                      popup.kind === "display" ? qsTr("Choose a display") :
                      popup.kind === "window" ? qsTr("Choose a window") :
                      popup.kind === "title" ? qsTr("Choose a Flux Motion title") :
                      popup.kind === "audio_input" ? qsTr("Choose an input device") :
                      popup.kind === "audio_output" ? qsTr("Choose an output device") :
                      popup.kind === "audio_app" ? qsTr("Choose an application") :
                      popup.kind === "ndi" ? qsTr("Choose an NDI source") :
                      popup.kind === "plugin" ? qsTr("Choose a plugin source") :
                      popup.kind === "media" ? qsTr("A file or a stream") :
                      popup.kind === "browser" ? qsTr("A web page") : qsTr("Choose a camera")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.capitalization: Font.AllUppercase
                leftPadding: 8
                bottomPadding: 4
                topPadding: 4
            }

            Repeater {
                model: popup.kind === "" ? [
                    { k: "display", icon: "source-display", label: qsTr("Display capture") },
                    { k: "window", icon: "source-window", label: qsTr("Window capture") },
                    { k: "camera", icon: "source-camera", label: qsTr("Camera / capture card") },
                    { k: "audio_input", icon: "audio-input", label: qsTr("Audio input (microphone, line in)") },
                    { k: "audio_output", icon: "audio-desktop", label: qsTr("Audio output capture (desktop sound)") },
                    { k: "audio_app", icon: "audio-app", label: qsTr("Application audio") },
                    { k: "media", icon: "source-media", label: qsTr("Media file or stream (SRT, RTMP, RTSP…)") },
                    { k: "browser", icon: "source-browser", label: qsTr("Browser (web page, alerts, chat)…") },
                    { k: "ndi", icon: "source-ndi", label: qsTr("NDI source") },
                    { k: "whip", icon: "source-whip", label: qsTr("WHIP input (WebRTC publisher)") },
                    { k: "title", icon: "source-title", label: qsTr("Flux Motion title") },
                    { k: "image", icon: "source-image", label: qsTr("Image…") },
                    { k: "color", icon: "source-color", label: qsTr("Colour") },
                    { k: "test_pattern", icon: "source-test-pattern", label: qsTr("Test pattern") },
                    { k: "plugin", icon: "plugin", label: qsTr("Plugin source…") }
                ] : []
                delegate: SelectableRow {
                    required property var modelData
                    width: contentColumn.width
                    iconName: modelData.icon
                    label: modelData.label
                    onClicked: popup.choose(modelData.k)
                }
            }

            Repeater {
                model: popup.kind === "title" ? EngineController.motionTitles : popup.choices
                delegate: SelectableRow {
                    required property var modelData
                    width: contentColumn.width
                    iconName: popup.kind === "camera" ? "source-camera" : popup.kind === "window" ? "source-window" :
                              popup.kind === "audio_input" ? "audio-input" : popup.kind === "audio_output" ? "audio-desktop" :
                              popup.kind === "audio_app" ? "audio-app" : popup.kind === "ndi" ? "source-ndi" :
                              popup.kind === "plugin" ? "plugin" :
                              popup.kind === "title" ? "source-title" : "source-display"
                    detail: popup.kind === "title" ? modelData.width + "×" + modelData.height : ""
                    label: modelData.label
                    onClicked: {
                        /* The default device: the source has the usual name. */
                        const name = modelData.id === "" && popup.kind === "audio_input" ? qsTr("Mic/Aux")
                                   : modelData.id === "" && popup.kind === "audio_output" ? qsTr("Desktop audio") : modelData.label
                        EngineController.addSource(popup.kind, modelData.id, name)
                        popup.close()
                    }
                }
            }
            /* Browser: a page's address, or an HTML file. */
            Column {
                visible: popup.kind === "browser"
                width: contentColumn.width
                spacing: 6
                leftPadding: 6
                SelectableRow {
                    width: contentColumn.width - 6
                    iconName: "folder"
                    label: qsTr("Choose an HTML file…")
                    onClicked: pageDialog.open()
                }
                Row {
                    spacing: 6
                    FormField {
                        id: pageField
                        width: contentColumn.width - addPage.width - 18
                        placeholderText: "https://"
                        onAccepted: if (addPage.enabled) addPage.clicked()
                    }
                    FluxButton {
                        id: addPage
                        text: qsTr("Add")
                        compact: true
                        enabled: pageField.text.trim() !== ""
                        onClicked: {
                            const typed = pageField.text.trim()
                            EngineController.addSource("browser", /^[a-z][a-z0-9+.-]*:/i.test(typed) ? typed : "https://" + typed, "")
                            pageField.text = ""
                            popup.close()
                        }
                    }
                }
                Text {
                    width: contentColumn.width - 12
                    wrapMode: Text.WordWrap
                    text: qsTr("It is as large as the canvas, with what the page leaves transparent transparent. Its settings change the size, the CSS and the sound.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
            /* Media: a file, or a stream's URL. */
            Column {
                visible: popup.kind === "media"
                width: contentColumn.width
                spacing: 6
                leftPadding: 6
                SelectableRow {
                    width: contentColumn.width - 6
                    iconName: "folder"
                    label: qsTr("Choose a file…")
                    onClicked: mediaDialog.open()
                }
                Row {
                    spacing: 6
                    TextField {
                        id: urlField
                        width: contentColumn.width - addUrl.width - 18
                        implicitHeight: 28
                        placeholderText: "srt://host:9000?mode=caller"
                        placeholderTextColor: Theme.muted
                        color: Theme.text
                        selectByMouse: true
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        leftPadding: 8
                        background: Rectangle { color: Theme.input; radius: 4; border.color: urlField.activeFocus ? Theme.accent : Theme.border }
                        onAccepted: addUrl.clicked()
                    }
                    FluxButton {
                        id: addUrl
                        text: qsTr("Add")
                        compact: true
                        enabled: /^[a-z][a-z0-9+.-]*:\/\//i.test(urlField.text.trim())
                        onClicked: { EngineController.addMedia(urlField.text.trim()); urlField.text = ""; popup.close() }
                    }
                }
                Text {
                    width: contentColumn.width - 12
                    wrapMode: Text.WordWrap
                    text: qsTr("SRT, RTMP, RTSP, UDP/RTP, HLS or HTTP. A stream shows a buffer's length after it arrives and opens again when it drops.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
            Text {
                visible: popup.kind === "title" ? (EngineController.motionState !== "" || EngineController.motionTitles.length === 0)
                                                : popup.kind !== "" && popup.kind !== "media" && popup.kind !== "browser" && popup.choices.length === 0
                wrapMode: Text.Wrap
                width: contentColumn.width
                text: popup.kind === "title" ? (EngineController.motionState === "loading" ? qsTr("Starting Flux Motion…")
                                                : EngineController.motionState !== "" ? EngineController.motionState
                                                : qsTr("No titles in Flux Motion yet"))
                      : popup.kind === "camera" ? qsTr("No cameras found")
                      : popup.kind === "ndi" ? qsTr("No NDI sources found yet. They appear as they answer: go back and look again in a moment.")
                      : popup.kind === "plugin" ? qsTr("No plugin offers a source. Plugins go in the plugins folder of the data folder (Settings → Plugins).")
                      : qsTr("Nothing to capture")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                leftPadding: 10
                topPadding: 6
                bottomPadding: 6
            }
            FluxButton {
                visible: popup.kind !== ""
                text: qsTr("Back")
                compact: true
                tone: "transparent"
                onClicked: { popup.kind = ""; popup.choices = [] }
            }
        }
    }
}
