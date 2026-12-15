import QtQuick
import QtQuick.Effects

/* A Tabler icon from resources/icons in any colour: the glyph's alpha masks
 * a solid fill, so the colour is exact. */
Item {
    id: root
    property string name
    property color color: Theme.text
    property int size: 18
    implicitWidth: size
    implicitHeight: size

    Image {
        id: glyph
        anchors.fill: parent
        source: root.name ? "qrc:/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(root.size * 2, root.size * 2)
        visible: false
        layer.enabled: true
    }
    Rectangle {
        id: fill
        anchors.fill: parent
        color: root.color
        visible: false
        layer.enabled: true
    }
    MultiEffect {
        anchors.fill: parent
        source: fill
        maskEnabled: true
        maskSource: glyph
    }
}
