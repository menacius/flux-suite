import QtQuick

/* The picture of an item of the project. The mouse over a film or a sequence
 * goes through it, from its start at the left to its end at the right; the
 * line shows where, the bar below what is between its in and out. */
Item {
    id: root
    property var entry: ({})
    /* Where the mouse is, 0 to 1 across; below 0: not on it. */
    property real over: -1
    readonly property real length: entry.seconds || 0
    readonly property bool scrubs: length > 0 && !!entry.video && !entry.missing && ["file", "sequence", "multicam"].includes(entry.kind)
    readonly property bool scrubbing: scrubs && over >= 0
    readonly property real at: scrubbing ? Math.max(0, Math.min(length * 0.999, over * length)) : 0
    Thumb {
        anchors.fill: parent
        media: root.entry.id || ""
        scrubbing: root.scrubbing
        seconds: root.scrubbing ? root.at : root.entry.poster >= 0 ? root.entry.poster : Math.min(2, root.length / 3)
    }
    Rectangle {
        visible: root.scrubs && (root.entry.in >= 0 || root.entry.out >= 0)
        readonly property real from: Math.max(0, root.entry.in) / root.length
        readonly property real to: root.entry.out >= 0 ? Math.min(1, root.entry.out / root.length) : 1
        anchors.bottom: parent.bottom
        x: from * parent.width; width: Math.max(2, (to - from) * parent.width); height: 3
        color: Theme.accent
    }
    Rectangle { visible: root.scrubbing; x: Math.round(root.over * (parent.width - 2)); width: 2; height: parent.height; color: Theme.accentBright }
}
