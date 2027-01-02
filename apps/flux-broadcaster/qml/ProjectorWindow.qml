import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window
import Flux.Broadcaster

/* A projector: the program, the preview or a scene alone on a screen or in a
 * window. The engine composites it at the projectors' size and rate
 * (Settings). Double-click: full screen and back; Esc closes it. */
ApplicationWindow {
    id: win
    required property int number    /* the engine's projector id */
    required property string kind   /* program, preview, scene, multiview */
    required property int sceneId
    required property int canvas
    required property int screenIndex /* full screen there; -1: a window */
    signal closeRequested()
    signal fullScreenRequested(int screenIndex)
    signal menuRequested()

    readonly property bool fullScreen: screenIndex >= 0 && screenIndex < Qt.application.screens.length
    readonly property var values: AppSettings.values
    readonly property string sceneName: {
        const found = EngineController.scenes.find(s => Number(s.id) === sceneId)
        return found ? found.name : ""
    }
    /* `canvases` is used, not just read: the QML compiler drops a read whose
     * value goes nowhere, and the binding would not follow the canvases. */
    readonly property real aspect: EngineController.canvases.length > 0 ? EngineController.canvasAspectOf(canvas) : 16 / 9
    readonly property size box: {
        const parts = String(values.projectorResolution || "").split("x")
        return parts.length === 2 ? Qt.size(parseInt(parts[0]), parseInt(parts[1])) : Qt.size(0, 0)
    }

    /* A window of its own: it does not stay above the main one. */
    transientParent: null
    color: "black"
    readonly property bool multi: kind === "multiview"
    title: qsTr("Projector — %1").arg(kind === "scene" ? sceneName
                                      : multi ? qsTr("Multiview")
                                      : kind === "preview" ? qsTr("Preview") : qsTr("Program"))
    flags: Qt.Window | (values.projectorOnTop === true ? Qt.WindowStaysOnTopHint : 0)
           | (values.projectorBorderless === true && !fullScreen ? Qt.FramelessWindowHint : 0)
    minimumWidth: 240
    minimumHeight: 135

    function push() {
        if (multi) return /* its cells have their own projectors */
        EngineController.setProjector(number, kind, sceneId, canvas, box.width, box.height,
                                      Number(values.projectorFps || 0))
    }
    onValuesChanged: push()

    Component.onCompleted: {
        push()
        /* Before the window is first shown. */
        EngineController.adoptWindow(win)
        if (fullScreen) {
            const s = Qt.application.screens[screenIndex]
            win.screen = s
            x = s.virtualX
            y = s.virtualY
            width = s.width
            height = s.height
            showFullScreen()
        } else {
            width = Math.min(960, Screen.desktopAvailableWidth * 0.8)
            height = Math.round(width / aspect)
            show()
        }
    }
    Component.onDestruction: EngineController.removeProjector(number)
    onClosing: (close) => { close.accepted = false; Qt.callLater(win.closeRequested) }

    readonly property string timersTarget: fullScreen ? Screens.key(Qt.application.screens[screenIndex]) : "windows"

    VideoMonitorItem {
        id: video
        anchors.centerIn: parent
        width: Math.min(parent.width, parent.height * win.aspect)
        height: width / win.aspect
        projector: win.number
        visible: !win.multi
    }
    FrameAnimation {
        running: win.visible
        onTriggered: win.multi ? (multiview.item && multiview.item.refresh()) : video.update()
    }
    TimersOverlay {
        anchors.fill: parent
        visible: Screens.timersOn(win.timersTarget)
    }
    function toggleFullScreen() {
        /* Back to a window, or full screen on the screen it is on. */
        const at = Qt.application.screens.findIndex(s => s.name === win.screen.name)
        win.fullScreenRequested(win.fullScreen ? -1 : Math.max(0, at))
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        cursorShape: win.fullScreen && win.values.projectorHideCursor === true ? Qt.BlankCursor : Qt.ArrowCursor
        onPressed: (mouse) => {
            if (mouse.button === Qt.LeftButton && !win.fullScreen && win.values.projectorBorderless === true)
                win.startSystemMove()
        }
        onClicked: (mouse) => { if (mouse.button === Qt.RightButton) menu.popup() }
        onDoubleClicked: (mouse) => { if (mouse.button === Qt.LeftButton) win.toggleFullScreen() }
    }
    /* Over the mouse area: a click on a scene is its own, a right click goes
     * through to the menu. */
    Loader {
        id: multiview
        active: win.multi
        anchors.fill: video
        sourceComponent: MultiviewView {
            baseNumber: 200100 + win.number * 40
            canvas: win.canvas
            onOtherDoubleClicked: win.toggleFullScreen()
            onOtherPressed: if (!win.fullScreen && win.values.projectorBorderless === true) win.startSystemMove()
        }
    }
    FluxMenu {
        id: menu
        FluxMenuItem {
            iconName: "to-top"; text: qsTr("Always on top"); checkable: true; checked: win.values.projectorOnTop === true
            onTriggered: AppSettings.setValue("projectorOnTop", checked)
        }
        FluxMenuItem {
            iconName: win.fullScreen ? "minimize" : "maximize"
            text: win.fullScreen ? qsTr("In a window") : qsTr("Full screen")
            onTriggered: win.fullScreenRequested(win.fullScreen ? -1 : Math.max(0,
                             Qt.application.screens.findIndex(s => s.name === win.screen.name)))
        }
        FluxMenuItem { iconName: "close"; text: qsTr("Close projector"); onTriggered: win.closeRequested() }
    }
    Shortcut { sequence: "Esc"; onActivated: win.closeRequested() }
}
