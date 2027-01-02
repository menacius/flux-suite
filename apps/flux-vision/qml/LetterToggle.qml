import QtQuick
import QtQuick.Controls.Basic

/* A small on/off button with a letter (mute, solo, target). */
Rectangle {
    id: toggle
    property string letter
    property bool on: false
    property color tone: Theme.accent
    property string tip
    signal clicked()
    implicitWidth: Math.max(20, text.implicitWidth + 8)
    implicitHeight: 20
    radius: Theme.r(3)
    color: on ? tone : hover.hovered ? Theme.hover : Theme.button
    Text { id: text; anchors.centerIn: parent; text: toggle.letter; color: toggle.on ? (Qt.colorEqual(toggle.tone, Theme.live) ? "#ffffff" : Theme.onAccent) : Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.DemiBold }
    HoverHandler { id: hover }
    TapHandler { onTapped: toggle.clicked() }
    ToolTip.visible: hover.hovered && tip !== ""
    ToolTip.delay: 600
    ToolTip.text: tip
}
