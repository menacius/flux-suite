import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* In the status bar: what the program is busy with and how far that is. A
 * click opens all of it (ActivityPopup, whose `jobs` these are; `text` is what
 * the bar says of one, its title when there is none). Flux Vision has the same. */
Rectangle {
    id: work
    property var jobs: []
    readonly property bool busy: jobs.length > 0
    readonly property var first: busy ? jobs[0] : ({ title: "", progress: -1 })
    signal stopRequested(var key)
    implicitWidth: busy ? line.implicitWidth + 16 : 0
    implicitHeight: 20
    radius: Theme.r(4)
    color: details.visible && busy ? Theme.selection : hover.hovered ? Theme.hover : "transparent"
    activeFocusOnTab: busy
    Accessible.role: Accessible.Button
    Accessible.name: says.text
    Keys.onSpacePressed: toggle()
    function toggle() { if (details.visible) details.close(); else if (busy) details.open() }
    HoverHandler { id: hover; enabled: work.busy; cursorShape: Qt.PointingHandCursor }
    TapHandler { enabled: work.busy; onTapped: work.toggle() }
    ToolTip.visible: hover.hovered && !details.visible
    ToolTip.delay: 500
    ToolTip.text: qsTr("More about it")
    ActivityPopup {
        id: details
        jobs: work.jobs
        x: work.width - width
        y: -height - 8
        onStopRequested: (key) => work.stopRequested(key)
    }
    RowLayout {
        id: line
        visible: work.busy
        anchors.centerIn: parent
        spacing: 8
        Text {
            id: says
            Layout.maximumWidth: 420
            text: (work.first.text || work.first.title) + (work.first.progress >= 0 ? "  " + Math.floor(work.first.progress * 100) + "%" : "")
            color: Theme.accentText; elide: Text.ElideRight
            font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize
        }
        ProgressLine { Layout.preferredWidth: 110; progress: work.first.progress }
        Text { visible: work.jobs.length > 1; text: "+" + (work.jobs.length - 1); color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
        Text { text: "▾"; rotation: details.visible ? 0 : 180; color: Theme.muted; font.pixelSize: Theme.fontSize }
    }
}
