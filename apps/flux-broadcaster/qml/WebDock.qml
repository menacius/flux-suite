import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* A browser dock (Layout → Browser docks): a web page among the docks. The
 * page is a window over the interface, so it is put away while a menu or a
 * dialog is in front of it, or a dock is being dragged. */
Panel {
    id: dock
    required property var info // {key, title, url}
    property DockManager manager
    title: info.title
    dockId: info.key
    actions: FluxButton {
        iconName: "refresh"; compact: true; tone: "transparent"
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Load the page again")
        onClicked: web.reload()
    }
    WebDockItem {
        id: web
        anchors.fill: parent
        anchors.margins: 1
        profile: dock.info.profile || ""
        colorScheme: dock.info.scheme || ""
        url: dock.info.url
        function inFront() {
            if (dock.manager && dock.manager.dragging !== "")
                return true
            const layer = web.Overlay.overlay
            if (!layer || !layer.visible)
                return false
            const area = web.mapToItem(layer, 0, 0, web.width, web.height)
            for (let i = 0; i < layer.children.length; ++i) {
                const c = layer.children[i]
                if (c.visible && c.width > 0 && c.height > 0 && c.x < area.x + area.width && c.x + c.width > area.x
                        && c.y < area.y + area.height && c.y + c.height > area.y)
                    return true
            }
            return false
        }
        Timer {
            interval: 80; repeat: true; triggeredOnStart: true
            running: web.visible
            onTriggered: web.covered = web.inFront()
        }
    }
    Text {
        visible: web.problem !== "" || web.covered
        anchors.fill: parent
        anchors.margins: 12
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        text: web.problem !== "" ? web.problem : dock.info.title
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
    }
}
