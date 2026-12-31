import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Several panels in one place, as tabs in a dock's title bar. */
Rectangle {
    id: panel
    property var titles: []
    property int current: 0
    property alias actions: actionRow.data
    default property alias pages: stack.data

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
            Rectangle {
                visible: Theme.relief > 0
                anchors.fill: parent
                anchors.margins: 1
                radius: Math.max(0, panel.radius - 1)
                color: Theme.raised
                Relief {}
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 6
                spacing: 0
                Repeater {
                    model: panel.titles
                    delegate: Item {
                        id: tab
                        required property int index
                        required property string modelData
                        readonly property bool active: panel.current === index
                        Layout.fillHeight: true
                        Layout.preferredWidth: title.implicitWidth + 18
                        Layout.maximumWidth: title.implicitWidth + 18
                        Layout.minimumWidth: 24
                        Layout.fillWidth: true
                        Text {
                            id: title
                            anchors.verticalCenter: parent.verticalCenter
                            x: 9
                            width: parent.width - 12
                            text: Theme.capitals(tab.modelData)
                            color: tab.active ? Theme.text : tabHover.hovered ? Theme.text : Theme.muted
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.Bold
                            font.letterSpacing: 0.8
                            font.capitalization: Font.AllUppercase
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            visible: tab.active && panel.titles.length > 1
                            anchors.bottom: parent.bottom
                            x: 9
                            width: parent.width - 18
                            height: 2
                            color: Theme.accent
                        }
                        HoverHandler { id: tabHover }
                        TapHandler { onTapped: panel.current = tab.index }
                    }
                }
                Item { Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.horizontalStretchFactor: 1000 }
                Row { id: actionRow; spacing: 2 }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        StackLayout {
            id: stack
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: panel.current
        }
    }
}
