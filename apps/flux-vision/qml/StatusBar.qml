import QtQuick
import QtQuick.Layouts

/* As the Broadcaster's: what it runs on at the left, what it is busy with and
 * how far that is, and the version at the right. */
Rectangle {
    id: bar
    readonly property var now: Editor.activity
    readonly property var sound: now.sound || null
    readonly property var task: Editor.task
    implicitHeight: 26
    color: Theme.window

    component Say: VisionLabel { font.pixelSize: Theme.smallFontSize; color: Theme.muted }
    component Figures: Text { color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
    /* progress below 0: there is no telling how far. */
    component Progress: Rectangle {
        id: groove
        property real progress: -1
        Layout.preferredWidth: 110
        Layout.preferredHeight: 4
        radius: 2
        color: Theme.border
        clip: true
        Rectangle {
            visible: groove.progress >= 0
            width: parent.width * Math.min(1, Math.max(0, groove.progress)); height: parent.height; radius: 2
            color: Theme.accentText
        }
        Rectangle {
            visible: groove.progress < 0
            width: 30; height: parent.height; radius: 2
            color: Theme.accentText
            NumberAnimation on x { running: groove.visible && groove.progress < 0; loops: Animation.Infinite; from: -30; to: 110; duration: 1200 }
        }
    }

    Rectangle { width: parent.width; height: 1; color: Theme.border }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 16
        Text { text: "Direct3D 12"; color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold }
        Say { text: Editor.adapterName }
        Figures {
            text: Number(Editor.sequence.fps || 0).toFixed(Number.isInteger(Editor.sequence.fps) ? 0 : 2) + " fps" + (bar.now.ms > 0 ? " · " + qsTr("%1 ms a picture").arg(Number(bar.now.ms).toFixed(1)) : "")
        }
        Figures {
            visible: bar.now.dropped > 0
            text: qsTr("%n picture(s) lost", "", bar.now.dropped || 0)
            color: Theme.warning
        }

        /* Work that was asked for, and can be stopped */
        RowLayout {
            visible: !!bar.task.title
            spacing: 8
            Say { text: (bar.task.title || "") + (bar.task.progress >= 0 ? "  " + Math.floor(bar.task.progress * 100) + "%" : ""); color: Theme.accentText; Layout.maximumWidth: 360 }
            Progress { progress: bar.task.progress !== undefined ? bar.task.progress : -1 }
            IconToggle { name: "close"; size: 12; onClicked: Editor.cancelTask() }
        }
        RowLayout {
            visible: !!bar.sound
            spacing: 8
            Say {
                Layout.maximumWidth: 420
                color: Theme.accentText
                text: !bar.sound ? "" : (bar.sound.all > 1 ? qsTr("Loading sound %1 of %2: %3").arg(bar.sound.at).arg(bar.sound.all).arg(bar.sound.name)
                                                           : qsTr("Loading sound: %1").arg(bar.sound.name)) + "  " + Math.round(bar.sound.progress * 100) + "%"
            }
            Progress { progress: bar.sound ? bar.sound.progress : 0 }
        }
        RowLayout {
            visible: bar.now.graphics === true
            spacing: 8
            Say { text: qsTr("Starting Flux Motion…"); color: Theme.accentText }
            Progress {}
        }
        Say { visible: bar.now.pictures > 0; text: qsTr("%n small picture(s) left", "", bar.now.pictures || 0) }
        Item { Layout.fillWidth: true }
        Say { visible: Editor.selectedCount > 0; text: qsTr("%n clip(s) chosen", "", Editor.selectedCount) }
        Say { text: "v" + fluxVersion }
    }
}
