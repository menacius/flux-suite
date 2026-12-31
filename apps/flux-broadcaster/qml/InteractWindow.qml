import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A browser source's page, as the source draws it, taking the mouse and the
 * keyboard, as OBS's Interact does. Esc goes to the page too. */
FluxWindow {
    id: win
    width: 1000
    height: 640
    minimumWidth: 420
    minimumHeight: 300
    escapeCloses: false

    property int sourceId: 0
    property var info: ({})
    readonly property real pageWidth: Number((info.settings || {}).width || 1920)
    readonly property real pageHeight: Number((info.settings || {}).height || 1080)
    title: qsTr("Interact: %1").arg(info.name || "")

    function interact(source) {
        sourceId = source
        info = EngineController.sourceInfo(source)
        open()
        area.forceActiveFocus()
    }
    function send(event) { EngineController.browserInput(sourceId, event) }

    windowContent: Item {
        id: area
        focus: true
        SourcePreviewItem {
            id: picture
            anchors.fill: parent
            source: win.visible ? win.sourceId : 0
        }
        /* The page as it lies in the item: whole and centred. */
        readonly property real scaling: Math.min(width / win.pageWidth, height / win.pageHeight)
        readonly property real pageX: (width - win.pageWidth * scaling) / 2
        readonly property real pageY: (height - win.pageHeight * scaling) / 2
        function mouse(type, m, clicks) {
            win.send({ type: type, x: (m.x - pageX) / scaling, y: (m.y - pageY) / scaling, button: m.button || 0,
                       buttons: m.buttons, modifiers: m.modifiers, clicks: clicks })
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
            property int clicks: 1
            property double pressed: 0
            onPressed: (m) => {
                area.forceActiveFocus()
                const now = Date.now()
                clicks = now - pressed < 400 ? clicks + 1 : 1
                pressed = now
                area.mouse("press", m, clicks)
            }
            onReleased: (m) => area.mouse("release", m, clicks)
            onPositionChanged: (m) => area.mouse("move", { x: m.x, y: m.y, button: (m.buttons & Qt.LeftButton) ? Qt.LeftButton : 0,
                                                          buttons: m.buttons, modifiers: m.modifiers }, 0)
            onWheel: (w) => win.send({ type: "wheel", x: (w.x - area.pageX) / area.scaling, y: (w.y - area.pageY) / area.scaling,
                                       dx: -w.angleDelta.x, dy: -w.angleDelta.y, buttons: w.buttons,
                                       modifiers: w.modifiers, button: 0, clicks: 0 })
        }
        Keys.onPressed: (e) => { win.send({ type: "keyDown", key: e.key, text: e.text, modifiers: e.modifiers }); e.accepted = true }
        Keys.onReleased: (e) => { win.send({ type: "keyUp", key: e.key, text: "", modifiers: e.modifiers }); e.accepted = true }
        Keys.onShortcutOverride: (e) => e.accepted = true
    }
}
