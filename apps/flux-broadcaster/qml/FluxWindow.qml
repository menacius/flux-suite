import QtQuick
import QtQuick.Controls.Basic

/* A window of its own for settings (Settings, an output's, a source's,
 * hotkeys): not modal, so the program keeps working behind it, and it
 * stays above the main window. Opens centred on it the first time; Esc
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
    flags: Qt.Dialog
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
        show()
        raise()
        requestActivate()
        opened()
    }
    onVisibleChanged: if (!visible) closed()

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
