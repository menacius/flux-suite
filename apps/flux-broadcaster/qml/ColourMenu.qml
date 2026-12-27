import QtQuick

/* The colours that mark a scene or a source in its list. */
FluxMenu {
    id: menu
    signal picked(string color)
    title: qsTr("Colour"); iconName: "palette"
    Repeater {
        model: [{ value: "", label: qsTr("None") }, { value: "#c0392b", label: qsTr("Red") },
                { value: "#d68910", label: qsTr("Orange") }, { value: "#b7950b", label: qsTr("Yellow") },
                { value: "#1e8449", label: qsTr("Green") }, { value: "#1f618d", label: qsTr("Blue") },
                { value: "#7d3c98", label: qsTr("Purple") }]
        delegate: FluxMenuItem {
            required property var modelData
            iconName: modelData.value ? "palette" : "none"
            iconColor: modelData.value || Theme.muted
            text: modelData.label
            onTriggered: menu.picked(modelData.value)
        }
    }
}
