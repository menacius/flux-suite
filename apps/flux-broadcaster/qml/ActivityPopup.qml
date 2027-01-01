import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* All that the program is busy with, over the status bar like a start menu:
 * what each is at, how long it has taken and has left, and a way to stop it.
 * jobs: [{ key, title, progress (0 to 1; below 0: no telling), detail, hint,
 * files: [{ name, progress }], more, seconds, left (below 0: not known), stop
 * (it can be), stopping }]. Flux Vision has the same. */
Popup {
    id: popup
    property var jobs: []
    signal stopRequested(var key)
    width: 400
    padding: 14
    margins: 8
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
    transformOrigin: Popup.Bottom
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120 }
        NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: 140; easing.type: Easing.OutCubic }
    }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 90 } }

    function clock(seconds) {
        const s = Math.max(0, Math.round(seconds)), two = (n) => String(n).padStart(2, "0")
        return s >= 3600 ? Math.floor(s / 3600) + ":" + two(Math.floor(s / 60) % 60) + ":" + two(s % 60) : Math.floor(s / 60) + ":" + two(s % 60)
    }
    component Words: Text { Layout.fillWidth: true; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; elide: Text.ElideRight }
    component Small: Words { color: Theme.muted; font.pixelSize: Theme.smallFontSize; elide: Text.ElideMiddle }

    contentItem: ColumnLayout {
        spacing: 12
        Text {
            text: Theme.capitals(qsTr("In progress"))
            color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold; font.capitalization: Font.AllUppercase
        }
        Words { visible: popup.jobs.length === 0; wrapMode: Text.WordWrap; text: qsTr("All done: nothing is running now.") }

        /* By its place: the list is a new one at every step. */
        Repeater {
            model: popup.jobs.length
            delegate: ColumnLayout {
                id: job
                required property int index
                readonly property var of: popup.jobs[index] || ({ title: "", progress: -1 })
                readonly property var files: of.files || []
                Layout.fillWidth: true
                spacing: 5
                Rectangle { visible: job.index > 0; Layout.fillWidth: true; Layout.bottomMargin: 7; implicitHeight: 1; color: Theme.border }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Words { text: job.of.title; color: Theme.bright; font.weight: Font.DemiBold }
                    Text { visible: job.of.progress >= 0; text: Math.floor(job.of.progress * 100) + "%"; color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.fontSize }
                }
                ProgressLine { Layout.fillWidth: true; progress: job.of.progress }
                Small { visible: !!job.of.hint; wrapMode: Text.WordWrap; elide: Text.ElideNone; text: job.of.hint || "" }
                Small { visible: !!job.of.detail; text: job.of.detail || "" }
                Repeater {
                    model: job.files.length
                    delegate: RowLayout {
                        id: file
                        required property int index
                        readonly property var of: job.files[index] || ({ name: "", progress: 0 })
                        Layout.fillWidth: true
                        spacing: 8
                        Small { text: file.of.name; color: Theme.text }
                        ProgressLine { Layout.preferredWidth: 90; progress: file.of.progress }
                        Text { Layout.preferredWidth: 34; horizontalAlignment: Text.AlignRight; text: Math.floor(file.of.progress * 100) + "%"; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
                    }
                }
                Small { visible: !!job.of.more; text: job.of.more || ""; elide: Text.ElideRight }
                RowLayout {
                    visible: job.of.seconds !== undefined || job.of.stop === true
                    Layout.fillWidth: true
                    Small {
                        text: job.of.seconds === undefined ? ""
                              : qsTr("Running for %1").arg(popup.clock(job.of.seconds)) + (job.of.left >= 0 ? "  ·  " + qsTr("about %1 left").arg(popup.clock(job.of.left)) : "")
                    }
                    FluxButton {
                        visible: job.of.stop === true
                        compact: true
                        iconName: "close"
                        enabled: !job.of.stopping
                        text: job.of.stopping ? qsTr("Stopping…") : qsTr("Stop")
                        onClicked: popup.stopRequested(job.of.key)
                    }
                }
            }
        }
    }
}
