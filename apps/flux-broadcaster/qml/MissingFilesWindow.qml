import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* The files of the collection that are not where it says (moved, renamed,
 * another computer), to point at again: one by one, or all of them by looking
 * through a folder. */
FluxWindow {
    id: win
    title: qsTr("Missing files")
    width: 760
    height: 460
    minimumWidth: 520
    minimumHeight: 280
    padding: 14

    property var files: []
    property string chosen: ""

    function refresh() { files = EngineController.missingFiles() }
    /* asked: from the menu, so it opens also with nothing to show. */
    function check(asked) {
        refresh()
        if (asked || files.length > 0)
            open()
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Find the file")
        onAccepted: {
            EngineController.replaceMissingFile(win.chosen, selectedFile)
            win.refresh()
        }
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("Look for the files in a folder")
        onAccepted: {
            EngineController.findMissingFiles(selectedFolder)
            win.refresh()
        }
    }

    FluxDialog {
        id: confirmAll
        title: qsTr("Remove all missing files?")
        acceptText: qsTr("Remove all")
        destructive: true
        contentItem: Text {
            text: qsTr("The collection will no longer name these %1 files. Sources, filters and transitions stay, without them. No file on the disk is deleted.").arg(win.files.length)
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            wrapMode: Text.WordWrap
        }
        onAccepted: {
            EngineController.removeAllMissingFiles()
            win.refresh()
        }
    }

    windowContent: ColumnLayout {
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: win.files.length === 0 ? qsTr("Every file of the collection is where it should be.")
                                         : qsTr("These files of the collection were not found. Files that lie beside the one you choose are found with it.")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WordWrap
        }
        ListView {
            id: rows
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: win.files
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                required property var modelData
                width: rows.width
                height: 48
                radius: Theme.r(4)
                color: Theme.input
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 8
                    spacing: 8
                    Column {
                        Layout.fillWidth: true
                        Text {
                            width: parent.width
                            text: modelData.name + "  ·  " + modelData.usedBy
                            elide: Text.ElideRight
                            color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize
                        }
                        Text {
                            width: parent.width
                            text: modelData.path
                            elide: Text.ElideMiddle
                            color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize
                        }
                    }
                    FluxButton {
                        iconName: "search"; compact: true
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Find the file")
                        onClicked: { win.chosen = modelData.path; fileDialog.open() }
                    }
                    FluxButton {
                        iconName: "remove"; compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Remove: take it out of the collection (no file is deleted)")
                        onClicked: { EngineController.removeMissingFile(modelData.path); win.refresh() }
                    }
                }
            }
        }
        RowLayout {
            spacing: 8
            FluxButton {
                text: qsTr("Look in a folder…"); iconName: "folders"; compact: true
                enabled: win.files.length > 0
                onClicked: folderDialog.open()
            }
            FluxButton {
                text: qsTr("Remove all"); iconName: "remove"; compact: true
                enabled: win.files.length > 0
                onClicked: confirmAll.open()
            }
            Item { Layout.fillWidth: true }
            FluxButton { text: qsTr("Close"); compact: true; onClicked: win.close() }
        }
    }
}
