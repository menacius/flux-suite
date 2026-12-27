import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* The Teleprompter dock: what the reader sees, the transport, and under them
 * the reading controls or the script. The look, the microphone pause and the
 * remote control are in Settings → Teleprompter; which display shows it is in
 * Settings → Projectors. */
Panel {
    id: dock
    title: qsTr("Teleprompter")
    /* Settings at this page ("teleprompter" or "projectors"). */
    signal settingsRequested(string page)

    property int tab: 0
    /* The display it is on, or -1. */
    readonly property int display: {
        const all = Qt.application.screens
        for (let i = 0; i < all.length; ++i) {
            const a = Screens.assignment(all[i])
            if (a && a.kind === "teleprompter") return i
        }
        return -1
    }
    readonly property color stateColor: Teleprompter.playing ? Theme.success
                                        : Teleprompter.state === "paused" ? Theme.warning : Theme.muted
    readonly property string stateText: Teleprompter.playing ? qsTr("Playing")
                                        : Teleprompter.micHolding ? qsTr("Paused: microphone off")
                                        : Teleprompter.state === "paused" ? qsTr("Paused") : qsTr("Stopped")

    actions: FluxButton {
        iconName: "settings"; compact: true; tone: "transparent"; textColor: Theme.muted
        ToolTip.visible: hovered; ToolTip.text: qsTr("Teleprompter settings")
        onClicked: dock.settingsRequested("teleprompter")
    }

    component Transport: FluxButton {
        property string hint
        implicitWidth: 40
        implicitHeight: 36
        ToolTip.visible: hovered
        ToolTip.text: hint
        ToolTip.delay: 400
    }
    component Small: Text {
        color: Theme.muted
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
    }
    /* A number with a slider and its value. */
    component Level: RowLayout {
        id: level
        property string label
        property string key
        property real from
        property real to
        property real step: 1
        property string suffix
        Layout.fillWidth: true
        spacing: 8
        Text {
            text: level.label
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            Layout.preferredWidth: 68
            elide: Text.ElideRight
        }
        FluxSlider {
            Layout.fillWidth: true
            from: level.from
            to: level.to
            stepSize: level.step
            value: Number(Teleprompter.values[level.key])
            onMoved: Teleprompter.setValue(level.key, value)
        }
        Text {
            text: Math.round(Number(Teleprompter.values[level.key])) + " " + level.suffix
            color: Theme.bright
            font.family: Theme.monoFamily
            font.pixelSize: Theme.fontSize
            horizontalAlignment: Text.AlignRight
            Layout.preferredWidth: 68
        }
    }

    FileDialog {
        id: openDialog
        title: qsTr("Import a script")
        nameFilters: [qsTr("Text files (*.txt)"), qsTr("All files (*)")]
        onAccepted: Teleprompter.importFile(selectedFile)
    }
    FileDialog {
        id: saveDialog
        title: qsTr("Save the script")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "txt"
        nameFilters: [qsTr("Text files (*.txt)")]
        onAccepted: Teleprompter.exportFile(selectedFile)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        /* State, and where it is shown. */
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Rectangle { Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: Theme.r(4); color: dock.stateColor }
            Text {
                text: dock.stateText
                color: dock.stateColor
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            FluxButton {
                compact: true
                iconName: "source-display"
                text: dock.display >= 0 ? qsTr("Display %1").arg(dock.display + 1) : qsTr("Choose a display")
                textColor: dock.display >= 0 ? Theme.accentText : Theme.muted
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Which display shows the teleprompter")
                onClicked: dock.settingsRequested("projectors")
            }
        }

        /* What the reader sees; the wheel moves it, a click plays. */
        Item {
            id: screen
            Layout.fillWidth: true
            /* Its shape at this width, leaving room for what is under it. */
            Layout.preferredHeight: Math.max(80, Math.min(width / Teleprompter.aspect,
                                                          dock.height * (dock.tab === 0 ? 0.45 : 0.25)))
            PrompterView {
                anchors.centerIn: parent
                width: Math.min(screen.width, screen.height * Teleprompter.aspect)
                height: width / Teleprompter.aspect
                WheelHandler { onWheel: (event) => Teleprompter.scrollBy(-event.angleDelta.y) }
                Text {
                    anchors.centerIn: parent
                    visible: Teleprompter.blocks.length === 0
                    text: qsTr("Write or import a script")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                TapHandler { onTapped: Teleprompter.playPause() }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }
        /* The display's window moves it each frame; without one, this does. */
        FrameAnimation {
            running: dock.visible && Teleprompter.playing && dock.display < 0
            onTriggered: Teleprompter.advance()
        }

        /* Where in the script: drag it; the ticks are the markers. */
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Item {
                id: bar
                Layout.fillWidth: true
                Layout.preferredHeight: 16
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 6
                    radius: Theme.r(3)
                    color: Theme.input
                    Rectangle { width: parent.width * Teleprompter.progress; height: 6; radius: Theme.r(3); color: Theme.accent }
                }
                Repeater {
                    model: Teleprompter.markers
                    delegate: Rectangle {
                        required property var modelData
                        x: modelData.at * (bar.width - width)
                        anchors.verticalCenter: parent.verticalCenter
                        width: 2; height: 12
                        color: Theme.bright
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    preventStealing: true
                    onPressed: (mouse) => Teleprompter.seek(mouse.x / width)
                    onPositionChanged: (mouse) => Teleprompter.seek(mouse.x / width)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Small { text: Teleprompter.elapsedText }
                Item { Layout.fillWidth: true }
                Small { text: Math.round(Teleprompter.progress * 100) + "%" }
                Item { Layout.fillWidth: true }
                Small { text: "-" + Teleprompter.remainingText }
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 6
            Transport { iconName: "stop"; hint: qsTr("Stop"); onClicked: Teleprompter.stop() }
            Transport { iconName: "previous"; hint: qsTr("Previous marker"); onClicked: Teleprompter.previousMarker() }
            Transport {
                implicitWidth: 96
                iconName: Teleprompter.playing ? "pause" : "play"
                text: Teleprompter.playing ? qsTr("Pause") : qsTr("Play")
                tone: Theme.accent
                toneHover: Theme.accentHover
                textColor: Theme.onAccent
                hint: text
                enabled: Teleprompter.blocks.length > 0
                opacity: enabled ? 1 : 0.5
                onClicked: Teleprompter.playPause()
            }
            Transport { iconName: "next"; hint: qsTr("Next marker"); onClicked: Teleprompter.nextMarker() }
            Transport { iconName: "restart"; hint: qsTr("Start again"); onClicked: Teleprompter.restart() }
        }

        FormTabs {
            labels: [qsTr("Reading"), qsTr("Script")]
            current: dock.tab
            controlled: true
            onPicked: (index) => dock.tab = index
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 120
            currentIndex: dock.tab

            /* Speed, size and the markers. */
            ColumnLayout {
                spacing: 8
                Level { label: qsTr("Speed"); key: "speed"; from: 0; to: 300; step: 5; suffix: "px/s" }
                Level { label: qsTr("Text size"); key: "fontSize"; from: 24; to: 200; step: 2; suffix: "px" }
                Flickable {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentHeight: Math.max(chips.implicitHeight, empty.implicitHeight)
                    boundsBehavior: Flickable.StopAtBounds
                    Flow {
                        id: chips
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: Teleprompter.markers
                            delegate: FluxButton {
                                required property var modelData
                                compact: true
                                text: modelData.name
                                onClicked: Teleprompter.seek(modelData.at)
                            }
                        }
                    }
                    Text {
                        id: empty
                        width: parent.width
                        visible: Teleprompter.markers.length === 0
                        text: qsTr("A line “#marker Name” in the script makes a place to jump to.")
                        wrapMode: Text.WordWrap
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }

            /* The script. */
            ColumnLayout {
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    FormField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Title")
                        text: Teleprompter.title
                        onTextEdited: Teleprompter.title = text
                    }
                    FluxButton {
                        iconName: "file-import"; compact: true
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Import a text file")
                        onClicked: openDialog.open()
                    }
                    FluxButton {
                        iconName: "file-export"; compact: true
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Save as a text file")
                        onClicked: saveDialog.open()
                    }
                    FluxButton {
                        iconName: "add"; compact: true; text: qsTr("Marker")
                        ToolTip.visible: hovered; ToolTip.text: qsTr("A marker before the line of the cursor")
                        onClicked: {
                            /* First: the editor writes only while it has the focus. */
                            editor.forceActiveFocus()
                            const at = editor.cursorPosition > 0
                                       ? editor.text.lastIndexOf("\n", editor.cursorPosition - 1) + 1 : 0
                            editor.insert(at, "#marker \n")
                            editor.cursorPosition = at + 8
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: Theme.r(4)
                    color: Theme.input
                    border.color: editor.activeFocus ? Theme.accent : Theme.border
                    ScrollView {
                        anchors.fill: parent
                        anchors.margins: 1
                        clip: true
                        TextArea {
                            id: editor
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            selectByMouse: true
                            color: Theme.text
                            placeholderText: qsTr("Paste or write the script here")
                            placeholderTextColor: Theme.disabled
                            selectedTextColor: Theme.bright
                            selectionColor: Theme.selection
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize + 1
                            background: null
                            onTextChanged: if (activeFocus && text !== Teleprompter.script) Teleprompter.script = text
                            Component.onCompleted: text = Teleprompter.script
                            Connections {
                                target: Teleprompter
                                function onScriptChanged() {
                                    if (editor.text !== Teleprompter.script) editor.text = Teleprompter.script
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    FormField {
                        id: address
                        Layout.fillWidth: true
                        placeholderText: qsTr("Etherpad or text address")
                        onAccepted: Teleprompter.loadUrl(text)
                    }
                    FluxButton { compact: true; text: qsTr("Load"); onClicked: Teleprompter.loadUrl(address.text) }
                }
                Text {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: Teleprompter.message
                    elide: Text.ElideRight
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
        }
    }
}
