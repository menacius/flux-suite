pragma Singleton
import QtQuick

/* A source's bounding box (scene.h kLayerBoundsIds), and where in it the
 * source stands (LayerTransform::boundsAlign). */
QtObject {
    readonly property var list: [
        { id: "none", icon: "none", label: qsTr("No bounds") },
        { id: "stretch", icon: "stretch", label: qsTr("Stretch to bounds") },
        { id: "scale_inner", icon: "fit", label: qsTr("Scale to inner bounds") },
        { id: "scale_outer", icon: "maximize", label: qsTr("Scale to outer bounds") },
        { id: "scale_to_width", icon: "center-h", label: qsTr("Scale to width of bounds") },
        { id: "scale_to_height", icon: "center-v", label: qsTr("Scale to height of bounds") },
        { id: "max_only", icon: "center", label: qsTr("Maximum size only") }
    ]
    readonly property var places: [
        { id: "0", label: qsTr("Top left") }, { id: "1", label: qsTr("Top center") }, { id: "2", label: qsTr("Top right") },
        { id: "3", label: qsTr("Center left") }, { id: "4", label: qsTr("Center") }, { id: "5", label: qsTr("Center right") },
        { id: "6", label: qsTr("Bottom left") }, { id: "7", label: qsTr("Bottom center") }, { id: "8", label: qsTr("Bottom right") }
    ]
}
