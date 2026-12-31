import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The themes, plugins or connectors of the online list (ContentStore), to download,
 * update and remove. */
ColumnLayout {
    id: list
    property string type: "theme"   // or "plugin", "connector"
    readonly property var items: ContentStore.items.filter(i => i.type === type)
    readonly property bool plugins: type === "plugin"
    readonly property bool connectors: type === "connector"
    function sizeText(bytes) {
        return bytes <= 0 ? "" : bytes < 1048576 ? qsTr("%1 KB").arg(Math.ceil(bytes / 1024))
                                                 : qsTr("%1 MB").arg((bytes / 1048576).toFixed(1))
    }
    /* Asked the first time the list is seen. */
    onVisibleChanged: if (visible && ContentStore.state === "") ContentStore.refresh()
    spacing: 8

    component Note: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Note {
            text: list.plugins
                  ? qsTr("Plugins published for Flux Suite. A plugin is a program that runs inside Flux Broadcaster; only the signed list is offered.")
                  : list.connectors ? qsTr("Connectors published for Flux Suite. A downloaded connector is under Installed, ready for an account.")
                  : qsTr("Themes published for Flux Suite. A downloaded theme is with the others, ready to be chosen.")
        }
        FluxButton {
            text: qsTr("Refresh")
            iconName: "refresh"
            compact: true
            enabled: ContentStore.state !== "loading"
            onClicked: ContentStore.refresh()
        }
    }
    Note {
        visible: ContentStore.error !== "" && (ContentStore.errorType === "" || ContentStore.errorType === list.type)
        color: Theme.warning
        text: ContentStore.error
    }
    Note {
        visible: list.items.some(i => i.waiting)
        color: Theme.warning
        text: qsTr("Restart Flux Broadcaster for the changes to take effect.")
    }
    Note {
        visible: list.items.length === 0
        text: ContentStore.state === "loading" ? qsTr("Getting the list…")
            : ContentStore.state === "error" ? ""
            : list.plugins ? qsTr("No plugins are offered yet.")
            : list.connectors ? qsTr("No connectors are offered yet.") : qsTr("No themes are offered yet.")
    }

    Repeater {
        model: list.items
        delegate: Rectangle {
            id: row
            required property var modelData
            Layout.fillWidth: true
            implicitHeight: line.implicitHeight + 20
            radius: Theme.r(6)
            color: Theme.raised
            border.color: Theme.border
            RowLayout {
                id: line
                anchors.fill: parent
                anchors.margins: 10
                spacing: 12
                FluxIcon {
                    Layout.alignment: Qt.AlignTop
                    name: list.plugins ? "plugin" : list.connectors ? Accounts.icon(row.modelData.key.split(":")[1]) || "link" : "palette"
                    size: 24
                    color: Theme.bright
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: row.modelData.name
                            color: Theme.bright
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.DemiBold
                        }
                        Note {
                            wrapMode: Text.NoWrap
                            elide: Text.ElideRight
                            text: [row.modelData.version, row.modelData.author,
                                   list.sizeText(row.modelData.size)]
                                  .filter(t => t !== "").join(" · ")
                        }
                    }
                    Note { visible: text !== ""; text: row.modelData.description }
                    Note {
                        visible: text !== ""
                        color: row.modelData.waiting || row.modelData.update ? Theme.warning : Theme.success
                        text: row.modelData.removing ? qsTr("Removed when Flux Broadcaster restarts")
                            : row.modelData.waiting ? qsTr("Installed when Flux Broadcaster restarts")
                            : row.modelData.update ? qsTr("Installed: %1. A newer one is offered.").arg(row.modelData.installedVersion)
                            : row.modelData.installed ? qsTr("Installed") : ""
                    }
                    ProgressBar {
                        visible: row.modelData.busy
                        Layout.fillWidth: true
                        Layout.preferredHeight: 4
                        value: ContentStore.progress
                        background: Rectangle { color: Theme.input; radius: Theme.r(2) }
                        contentItem: Item {
                            Rectangle {
                                width: parent.width * ContentStore.progress
                                height: parent.height
                                radius: Theme.r(2)
                                color: Theme.accent
                            }
                        }
                    }
                }
                FluxButton {
                    visible: row.modelData.size > 0 && (!row.modelData.installed || row.modelData.update)
                    text: row.modelData.update ? qsTr("Update") : qsTr("Download")
                    compact: true
                    enabled: !ContentStore.items.some(i => i.busy)
                    onClicked: {
                        if (!list.plugins) { // themes and connectors are not programs
                            ContentStore.install(row.modelData.key)
                            return
                        }
                        confirm.key = row.modelData.key
                        confirm.name = row.modelData.name
                        confirm.open()
                    }
                }
                FluxButton {
                    visible: row.modelData.installed
                    iconName: "remove"
                    compact: true
                    tone: "transparent"
                    enabled: !row.modelData.busy
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Remove")
                    onClicked: ContentStore.remove(row.modelData.key)
                }
            }
        }
    }

    FluxDialog {
        id: confirm
        property string key
        property string name
        title: qsTr("Download plugin")
        acceptText: qsTr("Download")
        onAccepted: ContentStore.install(key)
        Text {
            width: confirm.availableWidth
            wrapMode: Text.WordWrap
            text: qsTr("“%1” will run inside Flux Broadcaster with the same access to this computer. Download it?").arg(confirm.name)
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
    }
}
