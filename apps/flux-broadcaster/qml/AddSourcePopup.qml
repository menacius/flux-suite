import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Choose a kind of source, then (for capture and cameras) which one. */
Popup {
    id: popup
    width: 300
    height: Math.min(contentColumn.implicitHeight + 16, 480)
    padding: 8
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string kind: ""
    property var choices: []

    function choose(k) {
        if (k === "image") {
            close()
            imageDialog.open()
        } else if (k === "test_pattern" || k === "color") {
            EngineController.addSource(k, k === "color" ? "#202a44" : "", "")
            close()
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
                      popup.kind === "title" ? qsTr("Choose a Flux Motion title") : qsTr("Choose a camera")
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
                    { k: "title", icon: "source-title", label: qsTr("Flux Motion title") },
                    { k: "image", icon: "source-image", label: qsTr("Image…") },
                    { k: "color", icon: "source-color", label: qsTr("Colour") },
                    { k: "test_pattern", icon: "source-test-pattern", label: qsTr("Test pattern") }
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
                              popup.kind === "title" ? "source-title" : "source-display"
                    detail: popup.kind === "title" ? modelData.width + "×" + modelData.height : ""
                    label: modelData.label
                    onClicked: {
                        EngineController.addSource(popup.kind, modelData.id, modelData.label)
                        popup.close()
                    }
                }
            }
            Text {
                visible: popup.kind === "title" ? (EngineController.motionState !== "" || EngineController.motionTitles.length === 0)
                                                : popup.kind !== "" && popup.choices.length === 0
                wrapMode: Text.Wrap
                width: contentColumn.width
                text: popup.kind === "title" ? (EngineController.motionState === "loading" ? qsTr("Starting Flux Motion…")
                                                : EngineController.motionState !== "" ? EngineController.motionState
                                                : qsTr("No titles in Flux Motion yet"))
                      : popup.kind === "camera" ? qsTr("No cameras found") : qsTr("Nothing to capture")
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
