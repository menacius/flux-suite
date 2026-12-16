import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* One mixer channel: stereo peak meter, fader in dB, mute, name. The master
 * strip has no fader. */
Item {
    id: strip
    property string channelId
    property string name
    property string kind
    property string status
    property real volumeDb: 0
    property bool muted: false
    property var level: [-90, -90]   /* dBFS, left and right */
    property bool master: false
    signal volumeMoved(real db)
    signal muteClicked()
    signal removeRequested()

    implicitWidth: 62

    readonly property real floorDb: -60
    function fraction(db) { return Math.max(0, Math.min(1, (db - floorDb) / -floorDb)) }
    function iconFor(kind) {
        return kind === "desktop" ? "audio-desktop" : kind === "tone" ? "audio-tone" : kind === "titles" ? "source-title" : kind === "master" ? "output" : "audio-input"
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillHeight: true
            Layout.alignment: Qt.AlignHCenter
            spacing: 4

            /* Meter */
            Row {
                Layout.fillHeight: true
                spacing: 2
                Repeater {
                    model: 2
                    delegate: Rectangle {
                        required property int index
                        width: 6
                        height: parent.height
                        radius: 2
                        color: Theme.input
                        border.color: Theme.border
                        /* The bar is a window onto a full-height gradient, so
                         * colours sit at fixed levels: green to -12 dB, yellow
                         * to -3 dB, red above. */
                        Item {
                            id: bar
                            anchors.bottom: parent.bottom
                            width: parent.width
                            /* A clipped item of zero height gives the GPU an
                             * empty scissor rectangle: hide it instead. */
                            visible: height >= 1
                            clip: true
                            property real target: strip.fraction(strip.level[index] !== undefined ? strip.level[index] : -90)
                            height: parent.height * target
                            Behavior on height { NumberAnimation { duration: 90 } }
                            opacity: strip.muted ? 0.35 : 1
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: bar.parent.height
                                radius: 2
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: "#e5484d" }
                                    GradientStop { position: 0.049; color: "#e5484d" }
                                    GradientStop { position: 0.05; color: Theme.warning }
                                    GradientStop { position: 0.199; color: Theme.warning }
                                    GradientStop { position: 0.2; color: Theme.success }
                                    GradientStop { position: 1.0; color: Theme.success }
                                }
                            }
                        }
                    }
                }
            }

            Slider {
                id: fader
                visible: !strip.master
                Layout.fillHeight: true
                implicitWidth: 18
                orientation: Qt.Vertical
                from: -60
                to: 12
                stepSize: 0.5
                value: strip.volumeDb
                onMoved: strip.volumeMoved(value)
                background: Rectangle {
                    x: (fader.width - width) / 2
                    width: 3
                    height: fader.availableHeight
                    y: fader.topPadding
                    radius: 1.5
                    color: Theme.border
                    /* 0 dB mark */
                    Rectangle {
                        width: 9; height: 1
                        x: -3
                        y: (1 - (0 - fader.from) / (fader.to - fader.from)) * parent.height
                        color: Theme.muted
                    }
                }
                handle: Rectangle {
                    x: (fader.width - width) / 2
                    y: fader.topPadding + fader.visualPosition * (fader.availableHeight - height)
                    width: 16; height: 9; radius: 2
                    color: fader.pressed ? Theme.bright : Theme.text
                    border.color: Theme.gutter
                }
                /* Double-click: back to 0 dB. */
                TapHandler { acceptedButtons: Qt.LeftButton; onDoubleTapped: strip.volumeMoved(0) }
            }
        }

        Text {
            Layout.alignment: Qt.AlignHCenter
            text: strip.master ? qsTr("Master") : (strip.muted ? qsTr("Muted") : (strip.volumeDb > 0 ? "+" : "") + Number(strip.volumeDb).toFixed(1) + " dB")
            color: strip.muted ? Theme.live : Theme.muted
            font.family: Theme.monoFamily
            font.pixelSize: 9
        }
        IconToggle {
            Layout.alignment: Qt.AlignHCenter
            visible: !strip.master
            name: strip.muted ? "volume-muted" : "volume"
            on: !strip.muted
            size: 14
            onClicked: strip.muteClicked()
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: strip.width
            spacing: 3
            FluxIcon { name: strip.iconFor(strip.master ? "master" : strip.kind); size: 12; color: Theme.muted }
            Text {
                text: strip.name
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: 10
                elide: Text.ElideRight
                Layout.maximumWidth: strip.width - 15
            }
        }
    }

    /* Status and remove on right click. */
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        hoverEnabled: true
        enabled: !strip.master
        onClicked: menu.popup()
        ToolTip.visible: containsMouse && strip.status !== "" && strip.status !== "Capturing" && strip.status !== "Test tone"
        ToolTip.text: strip.status
    }
    Menu {
        id: menu
        MenuItem { text: qsTr("Remove %1").arg(strip.name); onTriggered: strip.removeRequested() }
    }
}
