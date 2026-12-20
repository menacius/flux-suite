import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A dock: title bar with optional actions (the dock's own options: view,
 * settings), the content, and, as in OBS, a toolbar along the bottom for
 * what changes the list: add, remove, properties, order, in that order,
 * from the left. A dock of the
 * window's layout (dockId set) also has a close button, and its title bar
 * drags it to another place (DockManager.qml); a locked layout has neither. */
Rectangle {
    id: panel
    property string title
    property string dockId
    property bool locked
    property alias actions: actionRow.data
    property alias toolbar: toolbarRow.data
    readonly property alias actionItem: actionRow
    default property alias content: body.data
    readonly property alias bodyItem: body

    signal closeRequested()
    signal dragMoved(point scenePosition)
    signal dragFinished(point scenePosition)

    color: Theme.window
    radius: Theme.radius
    border.color: Theme.border
    clip: true

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 34

            DragHandler {
                id: titleDrag
                enabled: panel.dockId !== "" && !panel.locked
                target: null
                cursorShape: active ? Qt.ClosedHandCursor : Qt.ArrowCursor
                onCentroidChanged: if (active) panel.dragMoved(centroid.scenePosition)
                onActiveChanged: if (!active) panel.dragFinished(centroid.scenePosition)
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 6
                Text {
                    text: panel.title
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                    font.weight: Font.Bold
                    font.letterSpacing: 0.8
                    font.capitalization: Font.AllUppercase
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Row { id: actionRow; spacing: 2 }
                FluxButton {
                    visible: panel.dockId !== "" && !panel.locked
                    iconName: "close"
                    compact: true
                    tone: "transparent"
                    textColor: Theme.muted
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Close")
                    onClicked: panel.closeRequested()
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        Rectangle {
            visible: toolbarRow.children.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }
        Row {
            id: toolbarRow
            visible: children.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.topMargin: 3
            Layout.bottomMargin: 3
            spacing: 2
        }
    }
}
