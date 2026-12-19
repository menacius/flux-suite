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

    /* The glyph's coverage as a texture at the screen's pixel density, so
     * the anti-aliased edges of the SVG survive. */
    Image {
        id: glyph
        anchors.fill: parent
        source: root.name ? "qrc:/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio) * 2,
                            Math.ceil(root.size * Screen.devicePixelRatio) * 2)
        smooth: true
        mipmap: true
        visible: false
        layer.enabled: true
        layer.smooth: true
        layer.textureSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio),
                                   Math.ceil(root.size * Screen.devicePixelRatio))
    }
    Rectangle {
        id: fill
        anchors.fill: parent
        color: root.color
        visible: false
        layer.enabled: true
    }
    /* MultiEffect's mask is a hard threshold by default, which made the
     * edges jagged. Its lower edge is smoothstep(t(1 + s) - s, t(1 + s), alpha):
     * t = 0.5 and s = 1 give smoothstep(0, 1, alpha), the glyph's own coverage. */
    MultiEffect {
        anchors.fill: parent
        source: fill
        maskEnabled: true
        maskSource: glyph
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1.0
    }
}
