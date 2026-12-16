import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Flux Motion titles, laid out like the Flux Motion dock in OBS: the titles
 * with their thumbnails on top, the selected title's live text cues below
 * (one row per cue, one column per exposed value), a toolbar under each.
 * Cue states use the dock's colours: red on air, green queued, yellow while
 * the outro plays. */
Panel {
    id: dock
    title: qsTr("Titles")

    readonly property var titles: EngineController.titleCues
    property int selectedSource: -1 // -1, or a source no longer listed: the first title
    property int selectedRow: -1
    property string filter: ""

    readonly property var selected: {
        for (let i = 0; i < titles.length; ++i)
            if (titles[i].source === selectedSource)
                return titles[i]
        return titles.length > 0 ? titles[0] : null
    }
    readonly property var columns: selected && selected.columns ? selected.columns : []
    readonly property var cells: selected && selected.cells ? selected.cells : []
    readonly property bool hasRows: selected !== null && (selected.rows || []).length > 0

    /* The Flux Motion dock's cue colours (live_cue_state_color). */
    readonly property color onAirColor: "#d03030"
    readonly property color queuedColor: "#28b84f"
    readonly property color endingColor: "#ffca4a"
    readonly property color idleColor: "#969696"

    function titleState(t) {
        if (!t) return ""
        if (t.ending) return "ending"
        if (t.active) return "onair"
        if (t.pending) return "queued"
        return ""
    }
    function stateColor(state) {
        return state === "ending" ? endingColor : state === "onair" ? onAirColor
             : state === "queued" ? queuedColor : idleColor
    }
    /* A cue row's state: the row last taken from here is the title's. */
    function rowState(row) {
        if (!selected || selected.row !== row) return ""
        return titleState(selected)
    }
    function clock(seconds) {
        const s = Math.max(0, seconds)
        const m = Math.floor(s / 60)
        const rest = s - m * 60
        return m + ":" + (rest < 10 ? "0" : "") + rest.toFixed(1)
    }
    function takeRow(row) {
        if (!selected) return
        selectedRow = row
        if (hasRows) EngineController.cueTitleRow(selected.source, row)
        else EngineController.cueTitle(selected.source)
    }
    function step(delta) {
        if (!hasRows) return
        const count = selected.rows.length
        const from = selectedRow >= 0 ? selectedRow : (selected.row >= 0 ? selected.row : -1)
        takeRow(Math.max(0, Math.min(count - 1, from + delta)))
    }
    onSelectedSourceChanged: selectedRow = -1

    component DockButton: FluxButton {
        property string tip
        compact: true
        tone: "transparent"
        ToolTip.visible: hovered && tip !== ""
        ToolTip.text: tip
        ToolTip.delay: 500
    }
    component SectionLabel: Text {
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
    component Divider: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: Theme.border
    }

    /* Stacked like the OBS dock when tall; side by side in a wide, short
     * dock such as the Broadcaster's bottom row. */
    SplitView {
        id: split
        anchors.fill: parent
        orientation: dock.width > dock.height * 1.6 ? Qt.Horizontal : Qt.Vertical
        handle: Rectangle {
            implicitHeight: 5
            implicitWidth: 5
            color: SplitHandle.pressed ? Theme.accent : SplitHandle.hovered ? Theme.borderStrong : Theme.border
        }

        /* ── Titles ── */
        ColumnLayout {
            SplitView.preferredHeight: dock.height * 0.5
            SplitView.preferredWidth: dock.width * 0.42
            SplitView.minimumHeight: 120
            SplitView.minimumWidth: 180
            spacing: 6

            TextField {
                id: search
                Layout.fillWidth: true
                Layout.topMargin: 6
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                implicitHeight: 26
                placeholderText: qsTr("Search titles")
                placeholderTextColor: Theme.disabled
                color: Theme.text
                selectedTextColor: Theme.bright
                selectionColor: Theme.selection
                selectByMouse: true
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                leftPadding: 8
                background: Rectangle {
                    color: Theme.input
                    radius: 4
                    border.color: search.activeFocus ? Theme.accent : Theme.border
                }
                onTextChanged: dock.filter = text.toLowerCase()
            }

            ListView {
                id: titleList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                /* A count, not the list: the list changes with every cue
                 * status, and a new model would reset the view and scroll. */
                model: dock.titles.length
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: titleRow
                    required property int index
                    readonly property var modelData: dock.titles[index] || ({})
                    readonly property bool matches: dock.filter === ""
                                                    || (modelData.name || "").toLowerCase().indexOf(dock.filter) >= 0
                    readonly property bool current: dock.selected !== null && dock.selected.source === modelData.source
                    readonly property string cueState: dock.titleState(modelData)
                    visible: matches
                    width: ListView.view.width
                    height: matches ? 44 : 0
                    color: current ? Theme.selection
                         : titleHover.hovered ? Theme.hover
                         : index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
                    HoverHandler { id: titleHover }
                    TapHandler {
                        onTapped: dock.selectedSource = titleRow.modelData.source
                        onDoubleTapped: EngineController.editTitle(titleRow.modelData.source)
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 4
                        anchors.rightMargin: 8
                        spacing: 10
                        /* The thumbnail; its border shows the cue state. */
                        Rectangle {
                            Layout.preferredWidth: 64
                            Layout.preferredHeight: 36
                            color: Theme.gutter
                            Image {
                                anchors.fill: parent
                                anchors.margins: 1
                                source: titleRow.modelData.thumbnail || ""
                                fillMode: Image.PreserveAspectFit
                            }
                            FluxIcon {
                                visible: !titleRow.modelData.thumbnail
                                anchors.centerIn: parent
                                name: "source-title"
                                size: 18
                                color: Theme.disabled
                            }
                            Rectangle {
                                anchors.fill: parent
                                color: "transparent"
                                visible: titleRow.cueState !== ""
                                border.width: 2
                                border.color: dock.stateColor(titleRow.cueState)
                                radius: 3
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                text: titleRow.modelData.name
                                color: titleRow.current ? Theme.bright : Theme.text
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                            }
                            Text {
                                text: !titleRow.modelData.inProgram ? qsTr("Not in the program scene")
                                     : titleRow.modelData.status
                                visible: text !== ""
                                color: Theme.muted
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.smallFontSize
                            }
                        }
                        Text {
                            visible: titleRow.cueState === "onair" || titleRow.cueState === "ending"
                            text: dock.clock(titleRow.modelData.remaining)
                            color: dock.stateColor(titleRow.cueState)
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.Bold
                        }
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                text: dock.selected ? dock.selected.name
                    : qsTr("No title selected")
                color: Theme.muted
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            Divider {}
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Layout.bottomMargin: 2
                spacing: 2
                DockButton {
                    iconName: "edit"
                    tip: qsTr("Edit in Flux Motion")
                    enabled: dock.selected !== null
                    onClicked: EngineController.editTitle(dock.selected.source)
                }
                DockButton {
                    iconName: "refresh"
                    tip: qsTr("Reload titles and cues from Flux Motion")
                    onClicked: EngineController.refreshMotionTitles()
                }
                Item { Layout.fillWidth: true }
                DockButton {
                    iconName: "cue"
                    tip: qsTr("Cue to program")
                    enabled: dock.selected !== null
                    textColor: dock.queuedColor
                    onClicked: EngineController.cueTitle(dock.selected.source)
                }
                DockButton {
                    iconName: "uncue"
                    tip: qsTr("Uncue")
                    enabled: dock.selected !== null && dock.selected.active
                    textColor: enabled ? dock.onAirColor : Theme.disabled
                    onClicked: EngineController.uncueTitle(dock.selected.source)
                }
            }
        }

        /* ── Live text ── */
        ColumnLayout {
            SplitView.minimumHeight: 110
            SplitView.minimumWidth: 220
            SplitView.fillWidth: true
            SplitView.fillHeight: true
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 28
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                SectionLabel {
                    text: qsTr("Live text")
                    Layout.fillWidth: true
                }
                Text {
                    readonly property string cueState: dock.titleState(dock.selected)
                    visible: cueState === "onair" || cueState === "ending"
                    text: dock.selected ? dock.clock(dock.selected.remaining) : ""
                    color: dock.stateColor(cueState)
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.Bold
                }
            }

            /* Column headers: cue, number, then one per exposed value (or
             * the title itself for a title without cue rows). */
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                color: Theme.raised
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 4
                    anchors.rightMargin: 4
                    spacing: 0
                    Item { Layout.preferredWidth: 30 }
                    Text {
                        visible: dock.hasRows
                        text: "#"
                        color: Theme.muted
                        horizontalAlignment: Text.AlignRight
                        Layout.preferredWidth: 22
                        Layout.rightMargin: 8
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    Repeater {
                        model: dock.hasRows ? (dock.columns.length > 0 ? dock.columns : [qsTr("Cue")])
                                            : [qsTr("Title")]
                        delegate: Text {
                            required property string modelData
                            text: modelData
                            color: Theme.muted
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.rightMargin: 6
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }

            ListView {
                id: cueList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                model: !dock.selected ? 0 : dock.hasRows ? dock.selected.rows.length : 1
                delegate: Rectangle {
                    id: cueRow
                    required property int index
                    readonly property string cueState: dock.hasRows ? dock.rowState(index) : dock.titleState(dock.selected)
                    readonly property bool chosen: dock.selectedRow === index
                    readonly property var values: dock.hasRows
                        ? (dock.columns.length > 0 && dock.cells[index] ? dock.cells[index] : [dock.selected.rows[index]])
                        : [dock.selected ? dock.selected.name : ""]
                    width: ListView.view.width
                    height: 30
                    color: cueState === "onair" ? Qt.rgba(208 / 255, 48 / 255, 48 / 255, 72 / 255)
                         : cueState === "queued" ? Qt.rgba(40 / 255, 184 / 255, 79 / 255, 72 / 255)
                         : cueState === "ending" ? Qt.rgba(1, 202 / 255, 74 / 255, 88 / 255)
                         : chosen ? Theme.selection
                         : cueHover.hovered ? Theme.hover
                         : index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
                    HoverHandler { id: cueHover }
                    TapHandler {
                        onTapped: dock.selectedRow = cueRow.index
                        onDoubleTapped: dock.takeRow(cueRow.index)
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 4
                        anchors.rightMargin: 4
                        spacing: 0
                        DockButton {
                            Layout.preferredWidth: 30
                            iconName: "cue"
                            tip: dock.hasRows ? qsTr("Cue this row to program") : qsTr("Cue to program")
                            textColor: dock.stateColor(cueRow.cueState)
                            onClicked: dock.takeRow(cueRow.index)
                        }
                        Text {
                            visible: dock.hasRows
                            text: cueRow.index + 1
                            color: cueRow.cueState !== "" ? dock.stateColor(cueRow.cueState) : Theme.muted
                            horizontalAlignment: Text.AlignRight
                            Layout.preferredWidth: 22
                            Layout.rightMargin: 8
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        Repeater {
                            model: cueRow.values
                            delegate: Text {
                                required property string modelData
                                text: modelData
                                color: cueRow.cueState !== "" || cueRow.chosen ? Theme.bright : Theme.text
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.rightMargin: 6
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: !dock.selected
                    text: qsTr("Add a Flux Motion title source to a scene")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }

            Divider {}
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                spacing: 2
                DockButton {
                    iconName: "move-up"
                    tip: qsTr("Cue the previous row")
                    enabled: dock.hasRows
                    onClicked: dock.step(-1)
                }
                DockButton {
                    iconName: "move-down"
                    tip: qsTr("Cue the next row")
                    enabled: dock.hasRows
                    onClicked: dock.step(1)
                }
                Item { Layout.fillWidth: true }
                DockButton {
                    text: qsTr("Take")
                    iconName: "cue"
                    tip: qsTr("Cue the selected row to program")
                    enabled: dock.selected !== null && (!dock.hasRows || dock.selectedRow >= 0)
                    textColor: enabled ? dock.queuedColor : Theme.disabled
                    onClicked: dock.takeRow(dock.hasRows ? dock.selectedRow : 0)
                }
            }
        }
    }
}
