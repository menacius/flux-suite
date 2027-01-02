import QtQuick
import QtQuick.Layouts

/* Finds where the shots change in a clip that is already edited. */
FluxDialog {
    id: dialog
    title: qsTr("Find the cuts in the clip")
    acceptText: qsTr("Find")
    property string what: "cut"
    property real sense: 0.5
    width: 440
    onAccepted: Editor.findShots(what, sense)
    contentItem: ColumnLayout {
        spacing: 12
        SettingChoice {
            Layout.fillWidth: true
            iconName: "scissors"
            value: dialog.what
            options: [{ id: "cut", label: qsTr("Cut the clip there") }, { id: "markers", label: qsTr("Put markers there") }]
            onChosen: (id) => dialog.what = id
        }
        SettingRow { label: qsTr("Sensitivity"); FluxSlider { Layout.fillWidth: true; from: 0; to: 1; value: dialog.sense; onMoved: dialog.sense = value } VisionLabel { text: Math.round(dialog.sense * 100) + "%" } }
    }
}
