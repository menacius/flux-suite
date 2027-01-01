import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The sequence's markers as a list. */
Item {
    id: root
    signal markerRequested(var marker)
    property var markers: []
    function read() { markers = Editor.markers() }
    Component.onCompleted: read()
    Connections { target: Editor; function onSequenceChanged() { root.read() } }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        SearchField { id: search; Layout.fillWidth: true; placeholderText: qsTr("Search the markers") }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.markers.filter(m => (m.name + " " + m.comment).toLowerCase().includes(search.text.trim().toLowerCase()))
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                width: list.width - 8
                height: 34
                radius: Theme.r(4)
                color: modelData.frame === Editor.position ? Theme.selection : hover.hovered ? Theme.hover : "transparent"
                HoverHandler { id: hover }
                TapHandler { onTapped: Editor.seek(row.modelData.frame); onDoubleTapped: root.markerRequested(row.modelData) }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 4
                    spacing: 8
                    Rectangle { implicitWidth: 10; implicitHeight: 10; radius: 5; color: TimelineHelper.color(row.modelData.color || "green") }
                    VisionLabel { text: row.modelData.time; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; color: Theme.muted }
                    VisionLabel { Layout.fillWidth: true; Layout.minimumWidth: 0; text: row.modelData.name || qsTr("Marker"); color: row.modelData.name ? Theme.text : Theme.muted }
                    VisionLabel { Layout.maximumWidth: 180; Layout.minimumWidth: 0; text: row.modelData.comment; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                    IconToggle { visible: hover.hovered; name: "edit"; size: 13; onClicked: root.markerRequested(row.modelData) }
                    IconToggle { visible: hover.hovered; name: "remove"; size: 13; onClicked: Editor.removeMarker(row.modelData.id) }
                }
            }
            VisionLabel {
                visible: list.count === 0
                anchors.centerIn: parent
                width: parent.width - 30
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.muted
                text: root.markers.length > 0 ? qsTr("Nothing found.") : qsTr("No markers. %1 puts one at the playhead.").arg(Commands.shown.addMarker || "M")
            }
        }
    }
}
