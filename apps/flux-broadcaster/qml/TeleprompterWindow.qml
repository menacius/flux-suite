import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* The teleprompter full screen on its display (Settings → Projectors).
 * Space plays and pauses, Up and Down change the speed, Page Up and Down go
 * between markers, Home to the top, the wheel moves the text, Esc closes. */
ApplicationWindow {
    id: win
    required property int screenIndex
    signal closeRequested()

    transientParent: null
    color: "black"
    title: qsTr("Teleprompter")
    flags: Qt.Window

    Component.onCompleted: {
        const s = Qt.application.screens[screenIndex]
        win.screen = s
        x = s.virtualX
        y = s.virtualY
        width = s.width
        height = s.height
        showFullScreen()
    }
    onClosing: (close) => { close.accepted = false; Qt.callLater(win.closeRequested) }

    PrompterView { anchors.fill: parent }
    FrameAnimation {
        running: win.visible && Teleprompter.playing
        onTriggered: Teleprompter.advance()
    }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.BlankCursor
        onWheel: (wheel) => Teleprompter.scrollBy(-wheel.angleDelta.y)
    }
    Shortcut { sequence: "Esc"; onActivated: win.closeRequested() }
    Shortcut { sequence: "Space"; onActivated: Teleprompter.playPause() }
    Shortcut { sequence: "Up"; onActivated: Teleprompter.changeSpeed(5) }
    Shortcut { sequence: "Down"; onActivated: Teleprompter.changeSpeed(-5) }
    Shortcut { sequence: "PgUp"; onActivated: Teleprompter.previousMarker() }
    Shortcut { sequence: "PgDown"; onActivated: Teleprompter.nextMarker() }
    Shortcut { sequence: "Home"; onActivated: Teleprompter.top() }
}
