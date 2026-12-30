import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Accounts → Installed: the accounts of each downloaded connector
 * (Accounts.qml). */
ColumnLayout {
    id: view
    /* A new output whose settings (its stream key) are to be shown. */
    signal outputAdded(string id)
    signal getMore()
    spacing: 10

    Connections {
        target: Accounts
        function onOutputReady(id) { view.outputAdded(id) }
    }

    component Note: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    component Field: TextField {
        id: field
        implicitHeight: 28
        color: Theme.text
        placeholderTextColor: Theme.disabled
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        selectByMouse: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: field.activeFocus ? Theme.accent : Theme.border }
    }

    Note {
        text: qsTr("Connectors add a network’s chat and control pages as docks, and a stream output set for it. Where the network has an API for it, sign in with Connect (in your web browser) and the channel and stream key are filled in. The docks keep their own sign-in, on the network’s page.")
    }
    Note {
        visible: Accounts.connectors.length === 0
        text: qsTr("No connectors yet.")
    }
    FluxButton {
        visible: Accounts.connectors.length === 0
        text: qsTr("Get connectors")
        iconName: "add"
        compact: true
        onClicked: view.getMore()
    }

    Repeater {
        model: Accounts.connectors
        delegate: Rectangle {
            id: card
            required property var modelData
            /* The accounts of this one by id, so that typing in a field does
             * not make its rows anew. */
            readonly property string ids: Accounts.of(modelData.id).map(a => a.id).join(" ")
            Layout.fillWidth: true
            implicitHeight: body.implicitHeight + 20
            radius: Theme.r(6)
            color: Theme.raised
            border.color: Theme.border

            ColumnLayout {
                id: body
                x: 10
                y: 10
                width: parent.width - 20
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        radius: Theme.r(6)
                        color: card.modelData.color || Theme.button
                        readonly property string brand: Accounts.icon(card.modelData.id)
                        FluxIcon {
                            anchors.centerIn: parent
                            visible: parent.brand !== ""
                            name: parent.brand
                            color: "white"
                            size: 18
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: parent.brand === ""
                            text: card.modelData.short || card.modelData.name.substring(0, 2)
                            color: "white"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.Bold
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            Layout.fillWidth: true
                            text: card.modelData.name
                            color: Theme.bright
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.DemiBold
                        }
                        Note { visible: text !== ""; text: Accounts.text(card.modelData.note) }
                    }
                    FluxButton {
                        Layout.alignment: Qt.AlignTop
                        text: qsTr("Add account")
                        iconName: "add"
                        compact: true
                        onClicked: Accounts.add(card.modelData.id)
                    }
                }

                Repeater {
                    model: card.ids === "" ? [] : card.ids.split(" ")
                    delegate: ColumnLayout {
                        id: entry
                        required property string modelData
                        readonly property var account: Accounts.list.find(a => a.id === modelData) || ({})
                        readonly property var service: AccountLink.provider(card.modelData.id)
                        readonly property bool signsIn: service.registerUrl !== undefined
                        readonly property var link: AccountLink.status[modelData] || ({})
                        readonly property bool linked: link.state === "connected"
                        readonly property bool linking: link.state === "connecting"
                        readonly property var app: card.modelData.auth || ({})
                        readonly property bool hasApp: !!app.clientId || !!AccountLink.apps[card.modelData.id]
                        Layout.fillWidth: true
                        spacing: 6
                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Field {
                                Layout.preferredWidth: 170
                                placeholderText: qsTr("Account name")
                                text: entry.account.name || ""
                                onEditingFinished: Accounts.setName(entry.modelData, text.trim())
                            }
                            Repeater {
                                model: card.modelData.fields || []
                                delegate: Field {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    placeholderText: Accounts.text(modelData.label)
                                    text: (entry.account.fields || {})[modelData.id] || ""
                                    onEditingFinished: Accounts.setField(entry.modelData, modelData.id, text.trim())
                                }
                            }
                            Item { Layout.fillWidth: true; visible: (card.modelData.fields || []).length === 0 }
                            FluxButton {
                                iconName: "remove"
                                compact: true
                                tone: "transparent"
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Remove this account and its docks")
                                onClicked: Accounts.remove(entry.modelData)
                            }
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 14
                            Repeater {
                                model: card.modelData.docks || []
                                delegate: FormCheck {
                                    required property var modelData
                                    /* Without its field a page has no address. */
                                    readonly property bool ready: Accounts.address(card.modelData, entry.account, modelData.url) !== ""
                                    text: ready ? qsTr("Dock: %1").arg(Accounts.text(modelData.title))
                                                : qsTr("Dock: %1 (fill in the field above)").arg(Accounts.text(modelData.title))
                                    checked: (entry.account.docks || []).indexOf(modelData.id) >= 0
                                    onToggled: Accounts.setDock(entry.modelData, modelData.id, checked)
                                }
                            }
                        }
                        Note {
                            visible: !entry.signsIn
                            text: qsTr("This network gives programs no API for live streaming: sign in on its page in the dock, and paste the stream key in the output’s settings.")
                        }
                        /* The application registered with the service, once. */
                        ColumnLayout {
                            visible: entry.signsIn && !entry.linked && !entry.linking && !entry.hasApp
                            Layout.fillWidth: true
                            spacing: 6
                            Note {
                                text: entry.service.redirect
                                    ? qsTr("To connect, register an application with %1 once (redirect address: %2) and paste its client ID and secret here.").arg(card.modelData.name).arg(entry.service.redirect)
                                    : entry.service.secret
                                    ? qsTr("To connect, register an application with %1 once and paste its client ID and secret here.").arg(card.modelData.name)
                                    : qsTr("To connect, register an application with %1 once and paste its client ID here.").arg(card.modelData.name)
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Field {
                                    id: clientId
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("Client ID")
                                }
                                Field {
                                    id: clientSecret
                                    visible: !!entry.service.secret
                                    Layout.fillWidth: true
                                    echoMode: TextInput.Password
                                    placeholderText: qsTr("Client secret")
                                }
                                FluxButton {
                                    text: qsTr("Register application")
                                    iconName: "link"
                                    compact: true
                                    tone: "transparent"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Opens in your web browser")
                                    onClicked: Qt.openUrlExternally(entry.service.registerUrl)
                                }
                            }
                        }
                        Note {
                            visible: entry.linking
                            text: entry.link.code
                                ? qsTr("Confirm the code %1 on the page that opened in your web browser.").arg(entry.link.code)
                                : qsTr("Finish signing in on the page that opened in your web browser.")
                        }
                        Note {
                            visible: !!entry.link.error
                            color: Theme.warning
                            text: entry.link.error || ""
                        }
                        Flow {
                            visible: entry.signsIn
                            Layout.fillWidth: true
                            spacing: 6
                            FluxButton {
                                visible: !entry.linked && !entry.linking
                                text: qsTr("Connect")
                                iconName: "user-circle"
                                compact: true
                                onClicked: AccountLink.connectAccount(entry.modelData, card.modelData.id,
                                    entry.app.clientId || (entry.hasApp ? "" : clientId.text),
                                    entry.app.clientSecret || (entry.hasApp ? "" : clientSecret.text))
                            }
                            FluxButton {
                                visible: entry.linking && !!entry.link.url
                                text: qsTr("Open the page again")
                                iconName: "link"
                                compact: true
                                onClicked: Qt.openUrlExternally(entry.link.url)
                            }
                            FluxButton {
                                visible: entry.linking
                                text: qsTr("Cancel")
                                compact: true
                                tone: "transparent"
                                onClicked: AccountLink.cancel(entry.modelData)
                            }
                            Text {
                                visible: entry.linked
                                height: 28
                                verticalAlignment: Text.AlignVCenter
                                rightPadding: 8
                                text: qsTr("Connected as %1").arg(entry.link.name || "")
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                            }
                            FluxButton {
                                visible: entry.linked && !!card.modelData.stream
                                enabled: !entry.link.busy
                                text: qsTr("Set up stream output")
                                iconName: "stream"
                                compact: true
                                onClicked: AccountLink.fetchStream(entry.modelData)
                            }
                            FluxButton {
                                visible: entry.linked
                                text: qsTr("Disconnect")
                                compact: true
                                tone: "transparent"
                                onClicked: AccountLink.disconnectAccount(entry.modelData)
                            }
                            FluxButton {
                                visible: !entry.linked && !entry.linking && !entry.app.clientId && !!AccountLink.apps[card.modelData.id]
                                text: qsTr("Change application")
                                compact: true
                                tone: "transparent"
                                onClicked: AccountLink.forgetApp(card.modelData.id)
                            }
                        }
                        RowLayout {
                            visible: !!card.modelData.stream
                            spacing: 6
                            FluxButton {
                                visible: !entry.linked
                                text: qsTr("Add stream output")
                                iconName: "stream"
                                compact: true
                                onClicked: view.outputAdded(Accounts.addOutput(entry.modelData))
                            }
                            FluxButton {
                                readonly property string url: card.modelData.stream
                                    ? Accounts.address(card.modelData, entry.account, card.modelData.stream.keyUrl) : ""
                                visible: url !== ""
                                text: qsTr("Stream key page")
                                iconName: "link"
                                compact: true
                                tone: "transparent"
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Opens in your web browser")
                                onClicked: Qt.openUrlExternally(url)
                            }
                        }
                    }
                }
            }
        }
    }
}
