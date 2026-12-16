import QtQuick
import QtQuick.Layouts

/* A dock: title bar with optional actions, then content. A dock of the
 * window's layout (dockId set) also has a menu button, and its title bar
 * drags it to another place (DockManager.qml). */
Rectangle {
    id: panel
    property string title
    property string dockId
    property alias actions: actionRow.data
    default property alias content: body.data

    signal menuRequested(Item anchor)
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
                enabled: panel.dockId !== ""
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
                    id: menuButton
                    visible: panel.dockId !== ""
                    iconName: "dots"
                    compact: true
                    tone: "transparent"
                    textColor: Theme.muted
                    onClicked: panel.menuRequested(menuButton)
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }
}
