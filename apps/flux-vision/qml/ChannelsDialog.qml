import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* What is heard of a recording: one of a few usual answers, or for each of its
 * channels from which side. Of media in the project, or of the chosen clips. */
FluxDialog {
    id: dialog
    property var media: []   // empty: the chosen clips
    property var info: ({})
    readonly property var channels: info.channels || []
    property string map: ""  // empty: as it comes
    property bool each: false
    /* Of a sequence, "0.0" and "0.1" are the left and right of all its tracks. */
    readonly property var sides: (map || info.usual || ";").split(";").map(s => s ? s.split("+") : [])
        .map(side => !info.tracks ? side : side.reduce((all, id) => all.concat(id.startsWith("0.") ? channels.map(c => c.id).filter(c => c.endsWith(id.slice(1))) : [id]), []))
    readonly property var answers: {
        const list = [{ id: "", name: info.clip ? qsTr("As in the media") : qsTr("As it was recorded"), hint: "" }]
        const ids = info.tracks ? ["0.0", "0.1"] : channels.map(c => c.id), all = ids.join("+")
        if (info.tracks || (ids.length === 2 && info.streams === 1 && !(info.cameras > 1))) {
            if (!info.clip || (info.usual || "") === ids.join(";")) list[0].hint = qsTr("The left channel from the left, the right one from the right.")
            list.push({ id: ids[0] + ";" + ids[0], name: qsTr("Only the left channel"), hint: qsTr("From both sides. For a microphone that was recorded on the left.") })
            list.push({ id: ids[1] + ";" + ids[1], name: qsTr("Only the right channel"), hint: qsTr("From both sides. For a microphone that was recorded on the right.") })
        }
        if (info.cameras > 1)
            list.push({ id: [1, 2].map(side => channels.filter(c => c.sides & side).map(c => c.id).join("+")).join(";"), name: qsTr("All the cameras together"), hint: qsTr("Each as it was recorded, from its own side.") })
        else if (!info.tracks && ids.length > 2)
            list.push({ id: ids.filter((c, i) => i % 2 === 0).join("+") + ";" + ids.filter((c, i) => i % 2 === 1).join("+"), name: qsTr("All: odd on the left, even on the right"), hint: qsTr("Every channel of the recording is heard.") })
        if (ids.length > 1)
            list.push({ id: all + ";" + all, name: ids.length === 2 && !(info.cameras > 1) ? qsTr("Both together (mono)") : qsTr("All of them together (mono)"), hint: qsTr("Mixed into one, from both sides.") })
        if (map !== "" && !list.some(a => a.id === map)) list.push({ id: map, name: qsTr("My own choice"), hint: qsTr("As set below for each channel.") })
        return list
    }
    readonly property var places: [
        { id: "off", name: qsTr("Nowhere") }, { id: "left", name: qsTr("Left") },
        { id: "both", name: qsTr("Both sides") }, { id: "right", name: qsTr("Right") }
    ]
    function placeOf(id) {
        const l = sides[0].includes(id), r = sides[1].includes(id)
        return l && r ? "both" : l ? "left" : r ? "right" : "off"
    }
    function put(id, place) {
        const at = (c, side) => c.id === id ? place === side || place === "both" : sides[side === "left" ? 0 : 1].includes(c.id)
        map = ["left", "right"].map(side => channels.filter(c => at(c, side)).map(c => c.id).join("+")).join(";")
    }
    function show(what) {
        media = what || []
        info = Editor.audioChannels(media.length ? media[0] : "")
        if (!channels.length) { Editor.complainOf(qsTr("There is no sound in what is chosen.")); return }
        map = info.map || ""
        each = !!info.each
        open()
    }
    title: qsTr("What is heard")
    width: 560
    acceptEnabled: sides[0].length + sides[1].length > 0
    onAccepted: {
        const heard = channels.map(c => c.id).filter(id => placeOf(id) !== "off")
        Editor.setAudioChannels(media, map, each && info.file && heard.length > 1 ? heard : [])
    }
    component Small: VisionLabel { color: Theme.muted; font.pixelSize: Theme.smallFontSize; wrapMode: Text.WordWrap }
    contentItem: ColumnLayout {
        spacing: 12
        VisionLabel {
            Layout.fillWidth: true
            color: Theme.muted
            text: dialog.info.clip ? (dialog.info.count > 1 ? qsTr("%n chosen clip(s) with sound", "", dialog.info.count) : dialog.info.name || "")
                                   : dialog.media.length > 1 ? qsTr("%n file(s) of the project", "", dialog.media.length) : dialog.info.name || ""
        }
        ColumnLayout {
            visible: dialog.answers.length > 1
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: dialog.answers
                delegate: Rectangle {
                    id: answer
                    required property var modelData
                    readonly property bool on: dialog.map === modelData.id
                    Layout.fillWidth: true
                    implicitHeight: words.implicitHeight + 14
                    radius: Theme.r(5)
                    color: on ? Theme.selection : answerHover.hovered ? Theme.hover : Theme.raised
                    border.color: activeFocus ? Theme.bright : on ? Theme.accent : Theme.border
                    activeFocusOnTab: true
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.name
                    Accessible.checked: on
                    Keys.onSpacePressed: dialog.map = modelData.id
                    HoverHandler { id: answerHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: dialog.map = answer.modelData.id }
                    Rectangle {
                        id: dot
                        anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                        width: 14; height: 14; radius: 7
                        color: "transparent"
                        border.color: answer.on ? Theme.accentText : Theme.borderStrong
                        border.width: 1.5
                        Rectangle { visible: answer.on; anchors.centerIn: parent; width: 6; height: 6; radius: 3; color: Theme.accentText }
                    }
                    Column {
                        id: words
                        anchors { left: dot.right; right: parent.right; leftMargin: 12; rightMargin: 12; verticalCenter: parent.verticalCenter }
                        spacing: 1
                        VisionLabel { width: parent.width; text: answer.modelData.name; color: answer.on ? Theme.bright : Theme.text }
                        Small { visible: text !== ""; width: parent.width; text: answer.modelData.hint }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            VisionLabel { text: dialog.channels.length > 1 ? qsTr("From where each channel is heard") : qsTr("From where it is heard"); font.weight: Font.DemiBold; color: Theme.bright }
            ListView {
                id: table
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 236)
                clip: true
                spacing: 4
                boundsBehavior: Flickable.StopAtBounds
                model: dialog.channels
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    id: line
                    required property var modelData
                    required property int index
                    readonly property string place: dialog.placeOf(modelData.id)
                    width: table.width - (table.contentHeight > table.height ? 12 : 0)
                    height: 36
                    spacing: 10
                    Column {
                        Layout.preferredWidth: 120
                        VisionLabel { width: parent.width; text: qsTr("Channel %1").arg(line.index + 1) }
                        Small { width: parent.width; wrapMode: Text.NoWrap; text: (dialog.info.streams > 1 ? line.modelData.streamName + ", " : "") + line.modelData.name }
                    }
                    ChannelWave {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        media: dialog.visible ? line.modelData.media : ""
                        channel: line.modelData.wave
                        color: line.place === "off" ? Theme.borderStrong : Theme.accentText
                    }
                    Rectangle {
                        Layout.preferredWidth: segments.implicitWidth + 4
                        Layout.preferredHeight: 28
                        radius: Theme.r(5)
                        color: Theme.input
                        border.color: Theme.border
                        Row {
                            id: segments
                            anchors.centerIn: parent
                            Repeater {
                                model: dialog.places
                                delegate: Rectangle {
                                    id: segment
                                    required property var modelData
                                    readonly property bool on: line.place === modelData.id
                                    width: name.implicitWidth + 16; height: 24
                                    radius: Theme.r(4)
                                    color: on ? (modelData.id === "off" ? Theme.borderStrong : Theme.accent) : segmentHover.hovered ? Theme.hover : "transparent"
                                    border.width: activeFocus ? 1 : 0
                                    border.color: Theme.bright
                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.RadioButton
                                    Accessible.name: line.modelData.name + ": " + modelData.name
                                    Accessible.checked: on
                                    Keys.onSpacePressed: dialog.put(line.modelData.id, modelData.id)
                                    VisionLabel { id: name; anchors.centerIn: parent; text: segment.modelData.name; font.pixelSize: Theme.smallFontSize; color: segment.on ? (segment.modelData.id === "off" ? Theme.bright : Theme.onAccent) : Theme.muted }
                                    HoverHandler { id: segmentHover; cursorShape: Qt.PointingHandCursor }
                                    TapHandler { onTapped: dialog.put(line.modelData.id, segment.modelData.id) }
                                }
                            }
                        }
                    }
                }
            }
        }
        FluxSwitch {
            visible: !dialog.info.clip && !!dialog.info.file && dialog.channels.length > 1
            text: qsTr("A clip for each channel in the timeline")
            hint: qsTr("Each microphone on a track of its own, for its own volume and effects.")
            checked: dialog.each
            onToggled: (on) => dialog.each = on
        }
        FluxButton {
            visible: !!dialog.info.clip && dialog.channels.length > 1
            compact: true
            iconName: "scissors"
            text: qsTr("Split into a clip for each channel")
            onClicked: { dialog.reject(); Editor.splitChannels() }
        }
        Small {
            Layout.fillWidth: true
            visible: !dialog.info.clip
            text: qsTr("The clips already in the timeline follow, except those that have a choice of their own.")
        }
    }
}
