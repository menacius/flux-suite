import QtQuick
import QtQuick.Layouts

/* A marker's name, note and colour. */
FluxDialog {
    id: dialog
    property var marker: ({})
    property string tone
    title: qsTr("Marker at %1").arg(marker.time || "")
    function show(m) { if (!m) return; marker = m; nameField.text = m.name; note.text = m.comment; tone = m.color; open(); nameField.forceActiveFocus() }
    onAccepted: Editor.setMarker(marker.id, nameField.text, note.text, tone)
    contentItem: ColumnLayout {
        spacing: 10
        FormField { id: nameField; Layout.fillWidth: true; placeholderText: qsTr("Name"); onAccepted: dialog.accept() }
        FormField { id: note; Layout.fillWidth: true; placeholderText: qsTr("Note"); onAccepted: dialog.accept() }
        Row {
            spacing: 5
            Repeater {
                model: TimelineHelper.labels
                delegate: Rectangle {
                    required property var modelData
                    width: 22; height: 22; radius: Theme.r(4)
                    color: modelData.color
                    border.width: dialog.tone === modelData.id ? 2 : 0
                    border.color: Theme.bright
                    TapHandler { onTapped: dialog.tone = modelData.id }
                }
            }
        }
        FluxButton { compact: true; iconName: "remove"; text: qsTr("Remove the marker"); onClicked: { Editor.removeMarker(dialog.marker.id); dialog.close() } }
    }
}
