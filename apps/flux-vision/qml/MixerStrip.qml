import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A track of the mixer. */
Item {
    id: strip
    property var track: ({})
    property var level
    property bool master: false
    signal effectsRequested()
    width: 78
    onLevelChanged: meter.push(level)
    function setVolume(db, live) {
        if (master) Editor.setMasterVolume(db, live)
        else Editor.setTrack(track.id, "volume", db, live)
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4
        FluxButton {
            Layout.fillWidth: true
            compact: true
            text: strip.track.effects > 0 ? qsTr("Effects: %1").arg(strip.track.effects) : qsTr("Effects")
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.Normal
            leftPadding: 4; rightPadding: 4
            onClicked: strip.effectsRequested()
        }
        FluxSlider {
            visible: !strip.master
            Layout.fillWidth: true
            from: -100; to: 100; stepSize: 1
            value: strip.track.pan || 0
            onMoved: Editor.setTrack(strip.track.id, "pan", value, true)
            onPressedChanged: if (!pressed) Editor.setTrack(strip.track.id, "pan", value, false)
            TapHandler { onDoubleTapped: Editor.setTrack(strip.track.id, "pan", 0) }
            ToolTip.visible: hovered || pressed
            ToolTip.delay: pressed ? 0 : 600
            ToolTip.text: qsTr("Balance: %1").arg(Math.round(value))
        }
        Item { visible: strip.master; Layout.preferredHeight: 22; Layout.fillWidth: true }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 6
            Item { Layout.fillWidth: true }
            LevelMeter { id: meter; Layout.preferredWidth: 13; Layout.fillHeight: true; Layout.topMargin: 8; Layout.bottomMargin: 8 }
            Slider {
                id: fader
                orientation: Qt.Vertical
                Layout.preferredWidth: 22
                Layout.fillHeight: true
                from: -60; to: 6; stepSize: 0.1
                value: strip.track.volume || 0
                onMoved: strip.setVolume(value, true)
                onPressedChanged: if (!pressed) strip.setVolume(value, false)
                TapHandler { onDoubleTapped: strip.setVolume(0, false) }
                background: Rectangle { x: fader.width / 2 - 1.5; y: 8; width: 3; height: fader.height - 16; radius: Theme.r(1.5); color: Theme.border
                    Rectangle { y: parent.height * (1 - 60 / 66); x: -4; width: 11; height: 1; color: Theme.borderStrong } }
                handle: Rectangle { x: fader.width / 2 - 9; y: fader.visualPosition * (fader.height - height); width: 18; height: 16; radius: Theme.r(3); color: fader.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
                    Rectangle { anchors.centerIn: parent; width: 12; height: 1; color: Theme.handleBorder } }
            }
            Item { Layout.fillWidth: true }
        }
        FormField {
            id: field
            Layout.fillWidth: true
            implicitHeight: 22
            horizontalAlignment: Text.AlignHCenter
            leftPadding: 2; rightPadding: 2
            font.family: Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
            text: (strip.track.volume || 0) <= -60 ? "-∞" : Number(strip.track.volume || 0).toFixed(1)
            onEditingFinished: { const v = parseFloat(text.replace(",", ".")); if (!isNaN(v)) strip.setVolume(Math.max(-60, Math.min(15, v)), false) }
        }
        Row {
            visible: !strip.master
            Layout.alignment: Qt.AlignHCenter
            spacing: 4
            LetterToggle { letter: "M"; on: !!strip.track.mute; tone: Theme.live; tip: qsTr("Mute"); onClicked: Editor.setTrack(strip.track.id, "mute", !strip.track.mute) }
            LetterToggle { letter: "S"; on: !!strip.track.solo; tone: Theme.warning; tip: qsTr("Solo"); onClicked: Editor.setTrack(strip.track.id, "solo", !strip.track.solo) }
        }
        Item { visible: strip.master; Layout.preferredHeight: 20; Layout.fillWidth: true }
        VisionLabel { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: strip.track.name || "" }
    }
}
