import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* A window of docks, for another screen (DockManager makes one for each of
 * the layout's). It draws only when something in it changes, with a graphics
 * device of its own: nothing here waits on the engine or on the main window.
 * Closing it takes its docks back to the main window. */
ApplicationWindow {
    id: win
    property var manager // DockManager
    property string area
    property alias split: docks
    /* Hotkeys that need the main window work here too. */
    property bool dockWindow: true

    visible: false
    transientParent: null
    flags: Qt.Window
    minimumWidth: 260
    minimumHeight: 200
    color: Theme.gutter
    title: (manager.revision, manager.windowTitle(area)) + " — " + manager.programName

    property bool wantsMaximized: false
    /* Where the layout puts it; on a screen that is gone, on the first one. */
    function place(w) {
        if (visible)
            return
        const inside = Qt.application.screens.some(s => w.x + w.width / 2 >= s.virtualX
            && w.x + w.width / 2 < s.virtualX + s.width && w.y >= s.virtualY - 10 && w.y < s.virtualY + s.height - 40)
        const first = Qt.application.screens[0]
        width = w.width
        height = w.height
        x = inside ? w.x : first.virtualX + 60
        y = inside ? w.y : first.virtualY + 60
        wantsMaximized = w.maximized
    }
    /* Shown while any of its docks is. */
    function reveal(wanted) {
        if (!wanted)
            hide()
        else if (!visible && manager.ready) {
            if (manager.windowsFullScreen)
                showFullScreen()
            else if (wantsMaximized)
                showMaximized()
            else
                show()
        }
    }
    readonly property bool followFullScreen: manager.windowsFullScreen
    onFollowFullScreenChanged: {
        if (!visible)
            return
        if (followFullScreen)
            showFullScreen()
        else if (visibility === Window.FullScreen) {
            if (wantsMaximized)
                showMaximized()
            else
                showNormal()
        }
    }
    /* Writes its place into the layout's entry. */
    function remember(w) {
        if (visibility === Window.Maximized) {
            w.maximized = true
        } else if (visibility === Window.Windowed) {
            w.maximized = false
            w.x = x; w.y = y; w.width = width; w.height = height
        }
        wantsMaximized = w.maximized
    }

    onXChanged: if (visible) manager.sizesChanged()
    onYChanged: if (visible) manager.sizesChanged()
    onWidthChanged: if (visible) manager.sizesChanged()
    onHeightChanged: if (visible) manager.sizesChanged()
    onClosing: (close) => {
        if (manager.shuttingDown)
            return
        close.accepted = false
        /* Later: this window goes with it. */
        Qt.callLater(manager.closeWindow, area)
    }

    DockArea {
        id: docks
        anchors.fill: parent
        anchors.margins: 8
        orientation: Qt.Horizontal
        onResizingChanged: if (!resizing) win.manager.sizesChanged()
    }

    /* The interface's shortcuts, as in the main window. */
    Instantiator {
        model: win.manager.shortcutCommands
        delegate: Shortcut {
            required property var modelData
            sequences: (win.manager.shortcutKeys[modelData.id] || {}).keys || []
            autoRepeat: modelData.repeats !== false
            enabled: !win.manager.shortcutsPaused
            onActivated: {
                if (modelData.id === "undo" || modelData.id === "redo") {
                    win.manager.shortcutUndoRedo(modelData.id === "redo", win.activeFocusItem)
                    return
                }
                /* What opens on the main window brings it forward. */
                if (modelData.id !== "addScene" && !modelData.stays)
                    win.manager.mainWindow.requestActivate()
                modelData.run()
            }
        }
    }
}
