import QtQuick
import QtQuick.Controls.Basic

/* A window of its own for settings (Settings, an output's, a source's,
 * hotkeys): not modal, so the program keeps working behind it, and it
 * stays above the main window. It can be maximised, and opens again as it was
 * closed. Opens centred on the main window the first time; Esc
 * closes it. Put the content in windowContent; open() and the aboutToShow,
 * opened and closed signals are as a Popup's. */
ApplicationWindow {
    id: win
    property Item windowContent
    property int padding: 0
    property bool escapeCloses: true
    /* Popups that use Esc themselves (the colour selector cancels with it)
     * count here while open: Esc is theirs then. */
    property int escapeHolds: 0
    property bool placed: false
    signal aboutToShow()
    signal opened()
    signal closed()

    visible: false
    /* A dialog has no maximise button unless it is asked for. */
    flags: Qt.Dialog | Qt.WindowTitleHint | Qt.WindowSystemMenuHint | Qt.WindowMaximizeButtonHint | Qt.WindowCloseButtonHint
    property bool maximized: false
    /* Its place and size when not maximised. A window opened maximised has
     * none of its own to go back to. */
    property rect normal
    property bool reopened: false
    function restoreNormal() {
        if (visibility !== Window.Windowed)
            return
        x = normal.x; y = normal.y
        width = normal.width; height = normal.height
    }
    Timer {
        id: settled
        interval: 250
        onTriggered: if (win.visibility === Window.Windowed) win.normal = Qt.rect(win.x, win.y, win.width, win.height)
    }
    onXChanged: settled.restart()
    onYChanged: settled.restart()
    onWidthChanged: settled.restart()
    onHeightChanged: settled.restart()
    modality: Qt.NonModal
    color: Theme.window
    palette.window: Theme.window
    palette.windowText: Theme.text

    function open() {
        aboutToShow()
        if (!placed && transientParent) {
            x = transientParent.x + Math.max(0, (transientParent.width - width) / 2)
            y = transientParent.y + Math.max(0, (transientParent.height - height) / 2)
            placed = true
        }
        if (maximized && !visible) {
            if (normal.width <= 0)
                normal = Qt.rect(x, y, width, height)
            reopened = true
            showMaximized()
        } else {
            show()
        }
        raise()
        requestActivate()
        opened()
    }
    onVisibleChanged: if (!visible) closed()
    onVisibilityChanged: () => {
        if (visibility === Window.Maximized)
            maximized = true
        else if (visibility === Window.Windowed) {
            maximized = false
            if (reopened) {
                reopened = false
                Qt.callLater(restoreNormal)
            }
        }
    }

    Item {
        id: frame
        anchors.fill: parent
        anchors.margins: win.padding
    }
    onWindowContentChanged: {
        if (!windowContent)
            return
        windowContent.parent = frame
        windowContent.anchors.fill = frame
    }
    Shortcut {
        sequence: "Esc"
        enabled: win.escapeCloses && win.escapeHolds === 0
        onActivated: win.close()
    }
}
