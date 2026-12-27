import QtQuick

/* A connection's quality as four bars: 4 excellent, 3 good, 2 fair, 1 poor,
 * 0 no connection, -1 not known yet (still connecting). */
Item {
    id: root
    property int level: -1
    property color empty: Qt.rgba(Theme.muted.r, Theme.muted.g, Theme.muted.b, 0.35)
    readonly property color tone: level >= 3 ? Theme.success : level === 2 ? Theme.warning : Theme.live
    readonly property string label: level >= 4 ? qsTr("Excellent") : level === 3 ? qsTr("Good")
                                    : level === 2 ? qsTr("Fair") : level === 1 ? qsTr("Poor")
                                    : level === 0 ? qsTr("No connection") : qsTr("Connecting")
    implicitWidth: 18
    implicitHeight: 14

    Row {
        id: bars
        anchors.fill: parent
        spacing: 2
        Repeater {
            model: 4
            delegate: Rectangle {
                required property int index
                width: (bars.width - 3 * bars.spacing) / 4
                height: Math.round(bars.height * (0.4 + 0.2 * index))
                y: bars.height - height
                radius: 1
                /* Without a connection the first bar stays, and blinks. */
                color: index < Math.max(root.level, root.level === 0 ? 1 : 0) ? root.tone : root.empty
                Behavior on color { ColorAnimation { duration: 250 } }
            }
        }
    }
    SequentialAnimation on opacity {
        running: root.level <= 0 && root.visible
        loops: Animation.Infinite
        alwaysRunToEnd: true
        NumberAnimation { to: 0.35; duration: 500 }
        NumberAnimation { to: 1; duration: 500 }
    }
}
