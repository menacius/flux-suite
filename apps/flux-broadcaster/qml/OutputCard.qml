import QtQuick
import QtQuick.Layouts

/* One stream or recording: what it is, its state, and its own start button. */
Rectangle {
    id: card
    property string kind: "stream"   /* stream | record */
    property string name
    property string target
    property string format
    property bool armed: true
    property bool running: false
    property int seconds: 0
    signal toggled()
    signal armToggled()

    implicitWidth: 236
    implicitHeight: 92
    radius: Theme.radius
    color: running ? Qt.rgba(0.85, 0.18, 0.13, 0.10) : Theme.raised
    border.color: running ? Theme.live : armed ? Theme.borderStrong : Theme.border

    function clock(total) {
        const h = Math.floor(total / 3600), m = Math.floor(total / 60) % 60, s = total % 60
        return (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            FluxIcon {
                name: card.kind === "stream" ? "stream" : "record"
                size: 18
                color: card.running ? Theme.live : Theme.muted
            }
            Text {
                text: card.name
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            /* Included in Go Live / Record All. */
            Rectangle {
                width: 30; height: 16; radius: 8
                color: card.armed ? Theme.accent : Theme.button
                Rectangle {
                    width: 12; height: 12; radius: 6
                    y: 2; x: card.armed ? 16 : 2
                    color: Theme.bright
                    Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                }
                MouseArea { anchors.fill: parent; onClicked: card.armToggled() }
            }
        }
        Text {
            text: card.target
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Item { Layout.fillHeight: true }
        RowLayout {
            Layout.fillWidth: true
            Text {
                text: card.format
                color: Theme.text
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Text {
                text: card.running ? card.clock(card.seconds) : qsTr("Ready")
                color: card.running ? Theme.live : Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
            }
            Rectangle {
                width: 22; height: 22; radius: 11
                color: card.running ? Theme.live : startMouse.containsMouse ? Theme.hover : Theme.button
                Rectangle {
                    anchors.centerIn: parent
                    width: card.running ? 8 : 10; height: width
                    radius: card.running ? 1 : 5
                    color: card.running ? Theme.bright : Theme.live
                }
                MouseArea { id: startMouse; anchors.fill: parent; hoverEnabled: true; onClicked: card.toggled() }
            }
        }
    }
}
