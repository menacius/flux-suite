import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Filters as in OBS: the video and audio filter lists on the left, and on
 * the right the source and the selected filter's values. An empty target
 * hides its list; source 0 shows no picture, and without hasPicture there
 * is no room for one (the master's sound). */
RowLayout {
    id: view
    property string videoTarget
    property string audioTarget
    property int source: 0
    property bool hasPicture: true
    property var chosen: null
    readonly property var active: chosen && chosen.visible && chosen.selected ? chosen
                                  : videoList.selected ? videoList : audioList.selected ? audioList
                                  : null
    spacing: 12

    ColumnLayout {
        Layout.preferredWidth: 220
        Layout.maximumWidth: 220
        Layout.fillHeight: true
        spacing: 10
        FilterList {
            id: videoList
            visible: view.videoTarget !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Video Filters")
            type: "video"
            target: view.videoTarget
            active: view.active === videoList
            onPicked: view.chosen = videoList
        }
        Rectangle { visible: videoList.visible && audioList.visible; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        FilterList {
            id: audioList
            visible: view.audioTarget !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Audio Filters")
            type: "audio"
            target: view.audioTarget
            active: view.active === audioList
            onPicked: view.chosen = audioList
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 8
        Rectangle {
            visible: view.hasPicture
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 120
            color: "#000000"
            radius: Theme.r(4)
            border.color: Theme.border
            SourcePreviewItem {
                id: preview
                anchors.fill: parent
                anchors.margins: 1
                /* Room for the picker's status line below the picture. */
                anchors.bottomMargin: regionPicker.visible ? 1 + regionPicker.statusHeight : 1
                source: view.source
            }
            Text {
                visible: !preview.hasPicture
                anchors.centerIn: parent
                width: parent.width - 32
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: view.videoTarget === "" ? qsTr("This source has no picture.")
                      : view.source === 0 ? qsTr("See the result in the preview and program.") : ""
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            /* A plugin filter with regions to choose takes the picture's place. */
            FilterPicker {
                id: regionPicker
                overPreview: preview.hasPicture
                anchors.fill: parent
                anchors.margins: 1
                pane: view.active
                visible: view.active !== null && view.active.selectedKind !== null
                         && view.active.selectedKind.pickable === true && view.active.selected.enabled
            }
        }
        Flickable {
            visible: view.active !== null
            Layout.fillWidth: true
            Layout.fillHeight: !view.hasPicture
            Layout.preferredHeight: Math.min(params.implicitHeight, view.height * 0.5)
            contentHeight: params.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            FilterParams {
                id: params
                width: parent.width - 8
                pane: view.active
            }
        }
        Item { visible: !view.hasPicture && view.active === null; Layout.fillHeight: true }
        FluxButton {
            text: qsTr("Defaults")
            compact: true
            enabled: view.active !== null
            opacity: enabled ? 1 : 0.4
            onClicked: view.active.reset()
        }
    }
}
