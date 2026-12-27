import QtQuick

/* A Tabler icon from resources/icons (or the theme's own icon of that name,
 * with the theme's line width: ThemeIconProvider) in any colour: the glyph's coverage
 * (its alpha) times the colour, in one small shader (shaders/icon.frag), so
 * the colour is exact. No layers: the Image is sampled as it is, shared by
 * every icon of the same name and size (the image cache). */
Item {
    id: root
    property string name
    property color color: Theme.text
    property int size: 18
    implicitWidth: size
    implicitHeight: size

    /* Rasterised at twice the screen's pixel density and mipmapped, so the
     * anti-aliased edges of the SVG survive at any scale. */
    Image {
        id: glyph
        anchors.fill: parent
        source: Theme.iconSource(root.name)
        sourceSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio) * 2,
                            Math.ceil(root.size * Screen.devicePixelRatio) * 2)
        smooth: true
        mipmap: true
        visible: false
    }
    ShaderEffect {
        anchors.fill: parent
        visible: glyph.status === Image.Ready
        property var source: glyph
        property color color: root.color
        fragmentShader: "qrc:/shaders/icon.frag.qsb"
    }
}
