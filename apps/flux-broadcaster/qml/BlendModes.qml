pragma Singleton
import QtQuick

/* The blending modes of a source in a scene (scene.h kLayerBlendIds). */
QtObject {
    readonly property var list: [
        { id: "normal", label: qsTr("Normal") }, { id: "additive", label: qsTr("Additive") },
        { id: "subtract", label: qsTr("Subtract") }, { id: "screen", label: qsTr("Screen") },
        { id: "multiply", label: qsTr("Multiply") }, { id: "lighten", label: qsTr("Lighten") },
        { id: "darken", label: qsTr("Darken") }
    ]
}
