import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The section of a media file that plays, from In to Out, chosen by eye and
 * ear. The file is opened a second time for it, outside the scenes and the
 * mixer: what is on air goes on as it was, and hears of the section only
 * when it is saved. */
FluxWindow {
    id: win
    property string path
    property bool hardware: true
    /* Said at the bottom: when the section takes effect. */
    property string note
    /* Saved: seconds from the file's start; both 0: the whole file. */
    signal saved(real from, real to)

    /* The section, seconds; its end is a place, never "to the end". */
    property real from: 0
    property real to: 0
    property real savedFrom: 0
    property real savedTo: 0

    /* The file, opened for looking at. */
    property int looked: 0
    property var media: ({})
    readonly property real duration: media.duration || 0
    readonly property real frame: 1 / (media.fps > 0 ? media.fps : 25)
    readonly property bool ready: duration > 0
    property bool placed: false
    /* Where it stands or plays. */
    property real place: 0
    property bool playing: false
    /* Playing the section: stops at its end. */
    property bool toEnd: false
    property bool sound: true
    /* What the timeline shows, seconds. */
    property real viewFrom: 0
    property real viewTo: 1
    readonly property real viewSpan: Math.max(0.001, viewTo - viewFrom)

    title: qsTr("Section: %1").arg(path.replace(/\\/g, "/").split("/").pop())
    width: 940
    height: 700
    minimumWidth: 680
    minimumHeight: 480

    function edit(file, start, end) {
        release()
        path = file
        savedFrom = start
        savedTo = end
        from = start
        to = end
        place = start
        media = {}
        placed = false
        looked = EngineController.openMediaPreview(file, hardware)
        open()
    }
    function release() {
        playing = false
        if (looked > 0)
            EngineController.closeMediaPreview(looked)
        looked = 0
    }
    onClosed: release()
    Component.onDestruction: release()
    onSoundChanged: if (looked > 0 && placed) EngineController.hearMediaPreview(looked, sound)

    /* Stands on the picture there. */
    function look(seconds) {
        playing = false
        place = Math.max(0, Math.min(seconds, Math.max(0, duration - frame)))
        EngineController.mediaControl(looked, "hold", place)
        reveal(place)
    }
    function play(section) {
        if (!ready)
            return
        toEnd = section
        const start = section ? from : place >= duration - 2 * frame ? 0 : place
        EngineController.mediaControl(looked, "hold", start)
        EngineController.mediaControl(looked, "play")
        place = start
        started.restart()
        playing = true
    }
    function toggle() { playing ? look(snap(place)) : play(false) }
    /* The picture nearest to a place. */
    function snap(seconds) { return Math.max(0, Math.min(duration, Math.round(seconds / frame) * frame)) }
    function setFrom(seconds) {
        from = Math.max(0, Math.min(seconds, duration - frame))
        if (to < from + frame)
            to = duration
    }
    function setTo(seconds) {
        to = Math.max(frame, Math.min(seconds, duration))
        if (from > to - frame)
            from = 0
    }
    /* The timeline follows the place. */
    function reveal(seconds) {
        if (seconds < viewFrom || seconds > viewTo) {
            const start = Math.max(0, Math.min(duration - viewSpan, seconds - viewSpan * 0.1))
            const span = viewSpan
            viewFrom = start
            viewTo = start + span
        }
    }
    function view(start, end) {
        const span = Math.min(duration, Math.max(20 * frame, end - start))
        const at = Math.max(0, Math.min(duration - span, start))
        viewFrom = at
        viewTo = at + span
    }
    function zoom(factor, about) {
        const part = (about - viewFrom) / viewSpan
        const span = Math.min(duration, Math.max(20 * frame, viewSpan * factor))
        view(about - part * span, about - part * span + span)
    }
    readonly property bool whole: from <= 0.0005 && to >= duration - 0.0005
    readonly property bool changed: Math.abs(from - savedFrom) > 0.0005
                                    || Math.abs(to - (savedTo > 0 ? savedTo : duration)) > 0.0005
    function save() {
        saved(whole ? 0 : Number(from.toFixed(3)), to >= duration - 0.0005 ? 0 : Number(to.toFixed(3)))
        close()
    }

    Timer { id: started; interval: 200 } /* on its way from where it stood */
    Timer {
        interval: 33
        repeat: true
        running: win.visible && win.looked > 0
        onTriggered: {
            win.media = EngineController.mediaState(win.looked)
            if (!win.ready)
                return
            if (!win.placed) {
                win.placed = true
                if (win.to <= 0 || win.to > win.duration)
                    win.to = win.duration
                win.from = Math.min(win.from, Math.max(0, win.to - win.frame))
                win.view(0, win.duration)
                EngineController.hearMediaPreview(win.looked, win.sound)
                win.look(win.from)
            } else if (win.playing && !started.running && !win.media.waiting) {
                win.place = win.media.position
                win.reveal(win.place)
                if (win.toEnd && win.place >= win.to - 0.01)
                    win.look(win.to - win.frame)
                else if (win.media.ended)
                    win.look(win.duration)
            }
        }
    }

    /* Not while a time is typed. */
    readonly property bool typing: fromField.editing || toField.editing
    component Key: Shortcut { enabled: win.ready && !win.typing }
    Key { sequence: "Space"; onActivated: win.toggle() }
    Key { sequence: "I"; onActivated: win.setFrom(win.snap(win.place)) }
    Key { sequence: "O"; onActivated: win.setTo(win.snap(win.place)) }
    Key { sequence: "Left"; onActivated: win.look(win.snap(win.place) - win.frame) }
    Key { sequence: "Right"; onActivated: win.look(win.snap(win.place) + win.frame) }
    Key { sequence: "Shift+Left"; onActivated: win.look(win.place - 1) }
    Key { sequence: "Shift+Right"; onActivated: win.look(win.place + 1) }
    Key { sequence: "Home"; onActivated: win.look(win.from) }
    Key { sequence: "End"; onActivated: win.look(win.to - win.frame) }
    Shortcut { sequence: "Ctrl+S"; enabled: win.ready; onActivated: win.save() }

    component Tool: FluxButton {
        property string tip
        compact: true
        focusPolicy: Qt.NoFocus
        enabled: win.ready
        ToolTip.visible: hovered && tip !== ""
        ToolTip.delay: 400
        ToolTip.text: tip
    }
    component TimeField: TextField {
        id: field
        property real value
        readonly property bool editing: activeFocus
        signal committed(real seconds)
        implicitWidth: 118
        implicitHeight: 28
        enabled: win.ready
        horizontalAlignment: Text.AlignHCenter
        color: Theme.text
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        selectByMouse: true
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontSize
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: field.activeFocus ? Theme.accent : Theme.border }
        Binding { target: field; property: "text"; value: MediaTime.code(field.value); when: !field.activeFocus }
        onActiveFocusChanged: if (activeFocus) selectAll()
        onAccepted: { commit(); focus = false }
        onEditingFinished: commit()
        function commit() {
            const seconds = MediaTime.parse(text)
            if (seconds >= 0 && Math.abs(seconds - value) > 0.0005)
                committed(seconds)
        }
    }

    windowContent: ColumnLayout {
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: "#000000"
            SourcePreviewItem {
                id: picture
                anchors.fill: parent
                source: win.visible ? win.looked : 0
            }
            Text {
                anchors.centerIn: parent
                width: parent.width - 60
                visible: text !== ""
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: win.looked === 0 ? qsTr("The file could not be opened.")
                    : !win.ready ? qsTr("Opening…") : !win.media.hasVideo && !picture.hasPicture ? qsTr("Sound only") : ""
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize + 2
            }
            TapHandler { onTapped: if (win.ready) win.toggle() }
        }

        /* The timeline: click or drag for the place, the handles for the
         * section; the wheel zooms. */
        Item {
            id: line
            Layout.fillWidth: true
            Layout.preferredHeight: 62
            Layout.leftMargin: 18
            Layout.rightMargin: 18
            Layout.topMargin: 8
            enabled: win.ready
            function xOf(seconds) { return (seconds - win.viewFrom) / win.viewSpan * width }
            function pictureAt(x) { return win.snap(secondsAt(x)) }
            function secondsAt(x) { return win.viewFrom + Math.max(0, Math.min(1, x / width)) * win.viewSpan }

            /* Times, as many as fit. */
            Repeater {
                id: ticks
                readonly property real step: {
                    const least = win.viewSpan / Math.max(1, line.width / 90)
                    const steps = [0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200]
                    return steps.find(s => s >= least) || 14400
                }
                readonly property int first: Math.ceil(win.viewFrom / step)
                model: win.ready ? Math.max(0, Math.min(60, Math.floor(win.viewTo / step) - first + 1)) : 0
                delegate: Item {
                    required property int index
                    readonly property real seconds: (ticks.first + index) * ticks.step
                    x: line.xOf(seconds)
                    Rectangle { y: 12; width: 1; height: 5; color: Theme.borderStrong }
                    Text {
                        x: Math.max(-parent.x, Math.min(line.width - parent.x - width, -width / 2))
                        y: -2
                        text: ticks.step < 1 ? MediaTime.brief(parent.seconds) : MediaTime.clock(parent.seconds)
                        color: Theme.muted
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize - 1
                    }
                }
            }
            Rectangle {
                id: track
                y: 18
                width: parent.width
                height: 30
                radius: Theme.r(4)
                color: Theme.input
                border.color: Theme.border
                clip: true
                Rectangle {
                    x: line.xOf(win.from)
                    width: Math.max(1, line.xOf(win.to) - x)
                    height: parent.height
                    visible: win.ready
                    color: Theme.selection
                    border.color: Theme.accent
                }
            }
            MouseArea {
                anchors.fill: track
                hoverEnabled: true
                function go(x) { win.look(line.pictureAt(x)) }
                onPressed: (mouse) => go(mouse.x)
                onPositionChanged: (mouse) => { if (pressed) go(mouse.x) }
                onWheel: (wheel) => {
                    if (wheel.modifiers & Qt.ShiftModifier || wheel.angleDelta.x !== 0) {
                        const by = -(wheel.angleDelta.x || wheel.angleDelta.y) / 1200 * win.viewSpan
                        win.view(win.viewFrom + by, win.viewTo + by)
                    } else {
                        win.zoom(wheel.angleDelta.y > 0 ? 0.8 : 1.25, line.secondsAt(wheel.x))
                    }
                }
            }
            /* In and Out: dragging shows the first and the last picture. */
            component Handle: Rectangle {
                id: handle
                property bool end: false
                readonly property real at: end ? win.to : win.from
                readonly property bool grabbed: drag.pressed
                visible: win.ready && at >= win.viewFrom - 0.001 && at <= win.viewTo + 0.001
                x: line.xOf(at) - (end ? 0 : width)
                y: track.y - 3
                width: 11
                height: track.height + 6
                radius: Theme.r(3)
                color: drag.containsMouse || grabbed ? Theme.accentHover : Theme.accent
                Rectangle { anchors.centerIn: parent; width: 1; height: 12; color: Theme.onAccent }
                MouseArea {
                    id: drag
                    anchors.fill: parent
                    anchors.margins: -3
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    property real offset: 0
                    onPressed: (mouse) => offset = mapToItem(line, mouse.x, 0).x - line.xOf(handle.at)
                    onPositionChanged: (mouse) => {
                        if (!pressed)
                            return
                        const seconds = line.pictureAt(mapToItem(line, mouse.x, 0).x - offset)
                        if (handle.end) {
                            win.to = Math.max(win.from + win.frame, Math.min(win.duration, seconds))
                            win.look(win.to - win.frame)
                        } else {
                            win.from = Math.max(0, Math.min(win.to - win.frame, seconds))
                            win.look(win.from)
                        }
                    }
                }
                ToolTip.visible: drag.containsMouse && !grabbed
                ToolTip.delay: 400
                ToolTip.text: end ? qsTr("Out: where the section ends") : qsTr("In: where the section starts")
            }
            Handle {}
            Handle { end: true }
            Rectangle {
                visible: win.ready && win.place >= win.viewFrom && win.place <= win.viewTo
                x: line.xOf(win.place) - 1
                y: track.y - 5
                width: 2
                height: track.height + 10
                color: Theme.bright
                Rectangle { anchors.horizontalCenter: parent.horizontalCenter; y: -3; width: 8; height: 8; radius: 4; color: Theme.bright }
            }
            /* Zoomed in: which part of the file is shown. */
            Rectangle {
                visible: win.ready && win.viewSpan < win.duration - 0.001
                y: track.y + track.height + 6
                width: parent.width
                height: 6
                radius: 3
                color: Theme.input
                Rectangle {
                    x: win.viewFrom / win.duration * parent.width
                    width: Math.max(12, win.viewSpan / win.duration * parent.width)
                    height: parent.height
                    radius: 3
                    color: pan.pressed || pan.containsMouse ? Theme.handle : Theme.borderStrong
                }
                MouseArea {
                    id: pan
                    anchors.fill: parent
                    anchors.margins: -3
                    hoverEnabled: true
                    function go(x) {
                        const middle = x / width * win.duration
                        win.view(middle - win.viewSpan / 2, middle + win.viewSpan / 2)
                    }
                    onPressed: (mouse) => go(mouse.x)
                    onPositionChanged: (mouse) => { if (pressed) go(mouse.x) }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 4
            spacing: 4
            Tool { iconName: "previous"; tip: qsTr("To the start of the section (Home)"); onClicked: win.look(win.from) }
            Tool { iconName: "arrow-left"; tip: qsTr("One picture back (Left; Shift: one second)"); onClicked: win.look(win.snap(win.place) - win.frame) }
            Tool {
                iconName: win.playing ? "pause" : "play"
                tip: win.playing ? qsTr("Pause (Space)") : qsTr("Play from here (Space)")
                onClicked: win.toggle()
            }
            Tool { iconName: "arrow-right"; tip: qsTr("One picture on (Right; Shift: one second)"); onClicked: win.look(win.snap(win.place) + win.frame) }
            Tool { iconName: "next"; tip: qsTr("To the end of the section (End)"); onClicked: win.look(win.to - win.frame) }
            Tool { iconName: "scissors"; text: qsTr("Play the section"); tip: qsTr("From In to Out"); onClicked: win.play(true) }
            Text {
                Layout.leftMargin: 10
                text: MediaTime.code(win.place)
                color: Theme.bright
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSize + 2
            }
            Text {
                text: "/ " + MediaTime.code(win.duration)
                color: Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSize
            }
            Item { Layout.fillWidth: true }
            Tool {
                iconName: win.sound ? "volume" : "volume-muted"
                checked: win.sound
                visible: win.media.hasAudio !== false
                tip: qsTr("The sound of this window, on the monitoring device only: never on air")
                onClicked: win.sound = !win.sound
            }
            Tool { text: qsTr("Zoom to section"); tip: qsTr("The mouse wheel zooms the timeline too"); onClicked: { const room = (win.to - win.from) * 0.1; win.view(win.from - room, win.to + room) } }
            Tool { text: qsTr("Whole file"); onClicked: win.view(0, win.duration) }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            Layout.topMargin: 10
            spacing: 6
            Tool { text: qsTr("Set In here"); tip: qsTr("The section starts at the picture shown (I)"); onClicked: win.setFrom(win.snap(win.place)) }
            TimeField { id: fromField; value: win.from; onCommitted: (s) => { win.setFrom(s); win.look(win.from) } }
            Item { Layout.preferredWidth: 10 }
            Tool { text: qsTr("Set Out here"); tip: qsTr("The section ends before the picture shown (O)"); onClicked: win.setTo(win.snap(win.place)) }
            TimeField { id: toField; value: win.to; onCommitted: (s) => { win.setTo(s); win.look(win.to - win.frame) } }
            Text {
                Layout.leftMargin: 10
                text: qsTr("Length %1").arg(MediaTime.code(win.to - win.from))
                color: win.whole ? Theme.muted : Theme.accentText
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
            Item { Layout.fillWidth: true }
            Tool {
                iconName: "restart"
                text: qsTr("Clear the section")
                enabled: win.ready && !win.whole
                tip: qsTr("The whole file plays")
                onClicked: { win.from = 0; win.to = win.duration; win.view(0, win.duration) }
            }
        }
        WindowFooter {
            message: win.note
            calm: true
            saveText: qsTr("Save")
            saveEnabled: win.ready && win.changed
            onCloseClicked: win.close()
            onSaveClicked: win.save()
        }
    }
}
