import QtQuick

/* A stereo peak meter from +6 to -60 dB; the levels are given in dB. */
Item {
    id: meter
    property var level: [-100, -100]
    readonly property real floorDb: -60
    readonly property real topDb: 6
    property var shown: [-100, -100]
    function fraction(db) { return Math.max(0, Math.min(1, (db - floorDb) / (topDb - floorDb))) }
    /* It falls slower than it rises. */
    function push(now) {
        const next = [0, 1].map(i => Math.max(now ? now[i] : -100, shown[i] - 1.6))
        if (next[0] !== shown[0] || next[1] !== shown[1]) shown = next
    }
    Row {
        anchors.fill: parent
        spacing: 1
        Repeater {
            model: 2
            delegate: Rectangle {
                id: bar
                required property int index
                width: (meter.width - 1) / 2
                height: meter.height
                color: Theme.input
                Item {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: parent.height * meter.fraction(meter.shown[bar.index])
                    clip: true
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: bar.height
                        gradient: Gradient {
                            GradientStop { position: 0; color: "#e5484d" }
                            GradientStop { position: 1 - meter.fraction(-3); color: "#e5484d" }
                            GradientStop { position: 1 - meter.fraction(-3) + 0.001; color: Theme.warning }
                            GradientStop { position: 1 - meter.fraction(-12); color: Theme.warning }
                            GradientStop { position: 1 - meter.fraction(-12) + 0.001; color: Theme.success }
                            GradientStop { position: 1; color: Theme.success }
                        }
                    }
                }
            }
        }
    }
}
