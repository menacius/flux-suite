import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* What the program's picture measures. */
Item {
    id: root
    property var kinds: {
        const kept = AppSettings.values.scopes
        return kept ? String(kept).split(",") : ["waveform", "vectorscope"]
    }
    readonly property var all: [
        { id: "waveform", name: qsTr("Waveform") }, { id: "parade", name: qsTr("Colour parade") },
        { id: "vectorscope", name: qsTr("Vectorscope") }, { id: "histogram", name: qsTr("Histogram") }
    ]
    function toggle(id) {
        const next = kinds.includes(id) ? kinds.filter(k => k !== id) : all.map(k => k.id).filter(k => k === id || kinds.includes(k))
        if (next.length > 0) AppSettings.setValue("scopes", next.join(","))
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: root.all
                delegate: FluxButton {
                    required property var modelData
                    readonly property bool on: root.kinds.includes(modelData.id)
                    compact: true
                    text: modelData.name
                    tone: on ? Theme.selection : Theme.button
                    onClicked: root.toggle(modelData.id)
                }
            }
        }
        GridLayout {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: root.kinds.length > 1 && width > height * 1.2 ? 2 : 1
            rowSpacing: 6
            columnSpacing: 6
            Repeater {
                model: root.kinds
                delegate: Scope {
                    required property string modelData
                    kind: modelData
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }
            }
        }
    }
}
