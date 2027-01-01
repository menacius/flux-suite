import QtQuick
import QtQuick.Layouts

/* The sequence once more in another shape. */
FluxDialog {
    id: dialog
    title: qsTr("Another shape of the sequence")
    acceptText: qsTr("Make")
    property string shape: "1080x1920"
    property bool follow: true
    width: 460
    onAccepted: { const s = shape.split("x"); Editor.reframe(Number(s[0]), Number(s[1]), follow) }
    contentItem: ColumnLayout {
        spacing: 12
        SettingChoice {
            Layout.fillWidth: true
            iconName: "canvas-vertical"
            value: dialog.shape
            options: [{ id: "1080x1920", label: qsTr("Vertical 9:16 (1080×1920)") }, { id: "1080x1080", label: qsTr("Square 1:1 (1080×1080)") },
                      { id: "1080x1350", label: qsTr("Portrait 4:5 (1080×1350)") }, { id: "1920x1080", label: qsTr("Wide 16:9 (1920×1080)") }]
            onChosen: (id) => dialog.shape = id
        }
        FluxSwitch { text: qsTr("Follow what goes on in each video"); hint: qsTr("The frame moves with keyframes you can change after. Otherwise the middle is kept."); checked: dialog.follow; onToggled: (on) => dialog.follow = on }
        VisionLabel { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.muted; text: qsTr("It makes a new sequence; this one stays as it is.") }
    }
}
