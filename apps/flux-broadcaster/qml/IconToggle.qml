import QtQuick

/* A small clickable icon (visibility, lock, ...). */
Item {
    id: root
    property string name
    property bool on: true
    property int size: 15
    signal clicked()
    readonly property alias hovered: mouse.containsMouse
    implicitWidth: size + 6
    implicitHeight: size + 6

    Rectangle {
        anchors.fill: parent
        radius: Theme.r(4)
        color: mouse.containsMouse ? Theme.hover : "transparent"
    }
    FluxIcon {
        anchors.centerIn: parent
        name: root.name
        size: root.size
        color: root.on ? Theme.text : Theme.disabled
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: root.clicked()
    }
}
