import QtQuick

/* The broadcast icon in one colour, showing a connection's quality (as
 * SignalBars): good and better light all of it, fair loses the outer ring,
 * poor keeps the dot; without a connection it is dim and blinks. */
Item {
    id: root
    property int level: -1
    property color color: Theme.text
    property int size: 18
    implicitWidth: size
    implicitHeight: size

    component Part: FluxIcon {
        property bool lit: true
        anchors.fill: parent
        size: root.size
        color: root.color
        opacity: lit ? 1 : 0.3
        Behavior on opacity { NumberAnimation { duration: 250 } }
    }
    Part { name: "signal-dot"; lit: root.level !== 0 }
    Part { name: "signal-inner"; lit: root.level >= 2 || root.level < 0 }
    Part { name: "signal-outer"; lit: root.level >= 3 || root.level < 0 }
    SequentialAnimation on opacity {
        running: root.level <= 0 && root.visible
        loops: Animation.Infinite
        alwaysRunToEnd: true
        NumberAnimation { to: 0.4; duration: 500 }
        NumberAnimation { to: 1; duration: 500 }
    }
}
