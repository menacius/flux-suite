import QtQuick
import Flux.Broadcaster

/* The sign-in page of Facebook and Instagram, which Meta wants in a window of
 * the program: it opens when AccountLink has a page to show, and the address
 * at which the page ends goes back to it. Closing it cancels the sign-in. The
 * browser is the account's own, so its docks are signed in with it. */
FluxWindow {
    id: win
    property string account
    readonly property var link: AccountLink.status[account] || ({})
    readonly property bool wanted: link.state === "connecting" && !!link.stopAt
    title: qsTr("Sign in")
    width: 620
    height: 760
    minimumWidth: 420
    minimumHeight: 480

    function begin(accountId) {
        account = accountId
        open()
    }
    onWantedChanged: if (!wanted && visible) close()
    onClosed: if (wanted) AccountLink.cancel(account)

    property Connections accounts: Connections {
        target: AccountLink
        function onStatusChanged() {
            if (win.visible)
                return
            const all = AccountLink.status
            for (const id in all)
                if (all[id].state === "connecting" && all[id].stopAt)
                    return win.begin(id)
        }
    }

    windowContent: Item {
        Loader {
            anchors.fill: parent
            active: win.visible && win.wanted
            sourceComponent: Item {
                WebDockItem {
                    id: web
                    anchors.fill: parent
                    profile: win.account
                    stopAt: win.link.stopAt || ""
                    url: win.link.url || ""
                    onArrived: (address) => AccountLink.windowAnswer(win.account, address)
                }
                Text {
                    visible: web.problem !== ""
                    anchors.fill: parent
                    anchors.margins: 20
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: web.problem
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
