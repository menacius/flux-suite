import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A Facebook or Instagram account's broadcast (AccountLink.broadcasts): its
 * title and stream output before it, its state, start and end, and the
 * viewers' comments, newest first. */
Panel {
    id: dock
    required property var info // {key, title, account}
    title: info.title
    dockId: info.key

    readonly property string accountId: info.account
    readonly property var account: Accounts.list.find(a => a.id === accountId) || ({})
    readonly property var link: AccountLink.status[accountId] || ({})
    readonly property bool linked: link.state === "connected"
    readonly property var broadcast: AccountLink.broadcasts[accountId] || ({})
    readonly property bool made: !!broadcast.id && broadcast.state !== "ended"
    readonly property bool instagram: account.connector === "instagram"
    readonly property bool onAir: broadcast.state === "live" || broadcast.state === "interrupted"

    /* It asks the network only while it is seen. */
    property bool watching: false
    readonly property bool seen: visible && linked
    onSeenChanged: watch()
    Component.onCompleted: watch()
    Component.onDestruction: if (watching) AccountLink.watchBroadcast(info.account, false)
    function watch() {
        if (watching === seen) return
        watching = seen
        AccountLink.watchBroadcast(accountId, seen)
    }

    component Line: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        Line {
            visible: !dock.linked
            text: qsTr("Connect the account in Settings → Accounts.")
        }
        Line {
            visible: dock.linked && !dock.link.target
            text: qsTr("Choose where to broadcast in Settings → Accounts.")
        }
        RowLayout {
            visible: dock.linked && !!dock.link.target && !dock.made
            Layout.fillWidth: true
            spacing: 6
            TextField {
                id: titleField
                Layout.fillWidth: true
                implicitHeight: 28
                color: Theme.text
                placeholderText: qsTr("Title of the next broadcast")
                placeholderTextColor: Theme.disabled
                selectedTextColor: Theme.bright
                selectionColor: Theme.selection
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                leftPadding: 8
                text: (dock.account.fields || {}).title || ""
                onEditingFinished: Accounts.setField(dock.accountId, "title", text.trim())
                background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: titleField.activeFocus ? Theme.accent : Theme.border }
            }
            FluxButton {
                text: qsTr("Set up stream output")
                iconName: "stream"
                compact: true
                enabled: !dock.link.busy
                onClicked: {
                    Accounts.setField(dock.accountId, "title", titleField.text.trim())
                    Accounts.prepare(dock.accountId)
                }
            }
        }
        RowLayout {
            visible: dock.linked && !!dock.broadcast.id
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                Layout.preferredWidth: 8
                Layout.preferredHeight: 8
                radius: 4
                color: dock.broadcast.state === "live" ? Theme.live
                     : dock.broadcast.state === "interrupted" ? Theme.warning
                     : dock.broadcast.state === "ready" ? Theme.success : Theme.muted
            }
            Text {
                Layout.fillWidth: true
                text: {
                    const state = dock.broadcast.state
                    const said = state === "live" ? qsTr("On air")
                        : state === "interrupted" ? qsTr("On air, but no picture arrives")
                        : state === "ready" ? qsTr("The picture arrives: ready to go live")
                        : state === "ended" ? qsTr("The broadcast has ended")
                        : dock.instagram ? qsTr("Waiting for the picture: start the stream output")
                        : qsTr("Goes live when the stream output starts")
                    return dock.onAir && dock.broadcast.viewers >= 0
                        ? said + " · " + qsTr("%n viewer(s)", "", dock.broadcast.viewers) : said
                }
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                elide: Text.ElideRight
            }
            FluxButton {
                visible: dock.instagram && !!dock.broadcast.url
                iconName: "link"
                compact: true
                tone: "transparent"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Opens in your web browser")
                onClicked: Qt.openUrlExternally(dock.broadcast.url)
            }
            FluxButton {
                visible: dock.instagram && dock.made && !dock.onAir
                enabled: dock.broadcast.state === "ready" && !dock.broadcast.busy
                text: qsTr("Go live")
                compact: true
                tone: Theme.live
                toneHover: Theme.liveHover
                textColor: Theme.onAccent
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Instagram tells the followers")
                onClicked: AccountLink.startBroadcast(dock.accountId)
            }
            FluxButton {
                visible: dock.made
                enabled: !dock.broadcast.busy
                text: qsTr("End")
                compact: true
                onClicked: endQuestion.open()
            }
        }
        Line {
            visible: text !== ""
            color: Theme.warning
            text: dock.link.error || dock.broadcast.error || ""
        }
        ListView {
            id: comments
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: dock.broadcast.comments || []
            ScrollBar.vertical: ScrollBar {}
            delegate: Column {
                required property var modelData
                width: comments.width - 10
                spacing: 1
                Text {
                    width: parent.width
                    /* Facebook hides some names from applications. */
                    text: (modelData.name || qsTr("Viewer"))
                        + (modelData.time ? " · " + new Date(modelData.time).toLocaleTimeString(Qt.locale(Languages.current), Locale.ShortFormat) : "")
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: modelData.text
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    wrapMode: Text.Wrap
                }
            }
            Line {
                visible: comments.count === 0 && dock.linked && !!dock.broadcast.id
                width: comments.width
                text: qsTr("No comments yet.")
            }
        }
    }
    FluxDialog {
        id: endQuestion
        title: qsTr("End the broadcast?")
        acceptText: qsTr("End")
        destructive: true
        contentItem: Text {
            text: qsTr("It cannot be started again; the next one needs a new key.")
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            wrapMode: Text.WordWrap
        }
        onAccepted: AccountLink.endBroadcast(dock.accountId)
    }
}
