import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A dock: a title bar with the dock's buttons, and the content. The buttons
 * are, from the right: add, import, up, down, remove, filters, settings,
 * view, visibility; `actions` is the left part of them, `toolbar` the right
 * part, each laid out from the left. A dock of the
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

            /* The title bar of a theme with relief. */
            Rectangle {
                visible: Theme.relief > 0
                anchors.fill: parent
                anchors.margins: 1
                radius: Math.max(0, panel.radius - 1)
                color: Theme.raised
                Relief {}
            }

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
                    text: Theme.capitals(panel.title)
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
                Row { id: toolbarRow; spacing: 2 }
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
    }
}
