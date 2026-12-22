import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The Scene Switcher's macros (SceneSwitcher): each one has conditions, and
 * actions that run when they come true. Left, the macros; right, the one
 * chosen. Every change is kept at once. */
FluxWindow {
    id: win
    title: qsTr("Scene Automations")
    width: 1020
    height: 700
    minimumWidth: 800
    minimumHeight: 500

    property int macroId: 0
    property var draft: ({})
    property var targets: ({scenes: [], media: []})
    property var channels: []
    property var front: ({})

    readonly property var days: [qsTr("Mon"), qsTr("Tue"), qsTr("Wed"), qsTr("Thu"), qsTr("Fri"), qsTr("Sat"), qsTr("Sun")]

    function refreshTargets() {
        targets = EngineController.hotkeyTargets()
        channels = SceneSwitcher.channelChoices()
    }
    onAboutToShow: {
        refreshTargets()
        if (macroId === 0 && SceneSwitcher.macros.length > 0)
            choose(SceneSwitcher.macros[0].id)
        else
            choose(macroId)
    }
    function choose(id) {
        macroId = id
        const found = SceneSwitcher.macros.find(m => m.id === id)
        draft = found ? JSON.parse(JSON.stringify(found)) : ({})
        if (!found)
            macroId = 0
    }
    function commit() { if (macroId > 0) SceneSwitcher.setMacro(macroId, draft) }
    function mutate(fn) {
        const d = JSON.parse(JSON.stringify(draft))
        fn(d)
        draft = d
        commit()
    }
    function setField(list, i, key, value) { mutate(d => { d[list][i][key] = value }) }
    function addTo(list, entry) { mutate(d => { d[list].push(entry) }) }
    function removeFrom(list, i) { mutate(d => { d[list].splice(i, 1) }) }
    function moveIn(list, i, by) { mutate(d => { d[list].splice(i + by, 0, d[list].splice(i, 1)[0]) }) }

    function sceneOptions() { return targets.scenes.map(s => ({id: String(s.id), label: s.name})) }
    function mediaOptions() { return targets.media.map(m => ({id: String(m.source), label: m.name})) }
    function itemOptions(sceneId) {
        const scene = targets.scenes.find(s => s.id === Number(sceneId))
        return scene ? scene.items.map(i => ({id: String(i.source), label: i.name})) : []
    }
    function channelOptions() { return channels.map(c => ({id: String(c.id), label: c.name})) }
    function typeLabel(list, id) { const t = list.find(x => x.id === id); return t ? t.label : id }

    function summary(m) {
        const c = (m.conditions || []).length, a = (m.actions || []).length
        return qsTr("%1 conditions · %2 actions").arg(c).arg(a)
    }

    Connections {
        target: SceneSwitcher
        function onMacrosChanged() {
            if (win.visible && win.macroId > 0 && !SceneSwitcher.macros.some(m => m.id === win.macroId))
                win.choose(SceneSwitcher.macros.length ? SceneSwitcher.macros[0].id : 0)
        }
    }
    Connections {
        target: EngineController
        function onScenesChanged() { if (win.visible) win.refreshTargets() }
    }
    Timer {
        interval: 500; repeat: true; running: win.visible
        onTriggered: win.front = SceneSwitcher.foreground()
    }

    component Label: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        verticalAlignment: Text.AlignVCenter
    }
    component Pick: SettingChoice {
        implicitWidth: 190
    }
    component Num: NumberField {
        compact: true
    }
    component Entry: Rectangle {
        id: entry
        property alias content: holder.data
        /* Declared here only: declared again in a delegate it is another
         * property, and the buttons below would always act on the first row. */
        required property int index
        property string list
        property string title
        property bool movable: true
        Layout.fillWidth: true
        implicitHeight: holder.contentHeight + 16
        color: Theme.raised
        radius: Theme.r(6)
        border.color: Theme.border
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 8
            Flow {
                id: holder
                Layout.fillWidth: true
                spacing: 8
                readonly property real contentHeight: childrenRect.height
            }
            FluxButton { iconName: "move-up"; compact: true; enabled: entry.index > 0
                         onClicked: win.moveIn(entry.list, entry.index, -1) }
            FluxButton { iconName: "move-down"; compact: true
                         enabled: entry.index < (win.draft[entry.list] || []).length - 1
                         onClicked: win.moveIn(entry.list, entry.index, 1) }
            FluxButton { iconName: "remove"; compact: true; onClicked: win.removeFrom(entry.list, entry.index) }
        }
    }

    windowContent: ColumnLayout {
      spacing: 0
      RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0

        /* The macros. */
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 300
            color: Theme.gutter
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                FluxSwitch {
                    text: qsTr("Scene Automations on")
                    hint: SceneSwitcher.enabled ? (SceneSwitcher.lastRun ? qsTr("Last: %1").arg(SceneSwitcher.lastRun)
                                                                        : qsTr("Watching the macros."))
                                                : qsTr("No macro acts while it is off.")
                    checked: SceneSwitcher.enabled
                    onToggled: (on) => SceneSwitcher.enabled = on
                }
                ListView {
                    id: macroList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: SceneSwitcher.macros
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool current: modelData.id === win.macroId
                        readonly property bool live: SceneSwitcher.active.indexOf(modelData.id) >= 0
                        width: ListView.view.width
                        height: 52
                        radius: Theme.r(6)
                        color: current ? Theme.selection : rowHover.hovered ? Theme.hover : Theme.raised
                        HoverHandler { id: rowHover }
                        TapHandler { onTapped: win.choose(row.modelData.id) }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 8
                            spacing: 8
                            Rectangle {
                                width: 10; height: 10; radius: Theme.r(5)
                                color: row.live ? Theme.accent : "transparent"
                                border.color: row.live ? Theme.accent : Theme.borderStrong
                                ToolTip.visible: dotHover.hovered
                                ToolTip.text: row.live ? qsTr("Its conditions are true now") : qsTr("Its conditions are not true")
                                HoverHandler { id: dotHover }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Text {
                                    Layout.fillWidth: true
                                    text: row.modelData.name
                                    color: row.modelData.enabled === false ? Theme.disabled : Theme.bright
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: win.summary(row.modelData)
                                    color: Theme.muted
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                    elide: Text.ElideRight
                                }
                            }
                            FormCheck {
                                checked: row.modelData.enabled !== false
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Macro on")
                                onToggled: {
                                    const m = JSON.parse(JSON.stringify(row.modelData))
                                    m.enabled = checked
                                    SceneSwitcher.setMacro(m.id, m)
                                    if (m.id === win.macroId)
                                        win.choose(m.id)
                                }
                            }
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: macroList.count === 0
                        width: parent.width - 24
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: qsTr("No macros yet. A macro watches its conditions and runs its actions when they come true: switch scene when a game's window is in front, start recording at a time, go to a break scene when the computer is idle.")
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    FluxButton {
                        text: qsTr("Add macro"); iconName: "add"; compact: true
                        onClicked: win.choose(SceneSwitcher.addMacro())
                    }
                    FluxButton {
                        iconName: "copy"; compact: true; enabled: win.macroId > 0
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Duplicate")
                        onClicked: win.choose(SceneSwitcher.duplicateMacro(win.macroId))
                    }
                    FluxButton {
                        iconName: "move-up"; compact: true; enabled: win.macroId > 0
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Earlier in the list")
                        onClicked: SceneSwitcher.moveMacro(win.macroId, -1)
                    }
                    FluxButton {
                        iconName: "move-down"; compact: true; enabled: win.macroId > 0
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Later in the list")
                        onClicked: SceneSwitcher.moveMacro(win.macroId, 1)
                    }
                    Item { Layout.fillWidth: true }
                    FluxButton {
                        iconName: "remove"; compact: true; enabled: win.macroId > 0
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Delete the macro")
                        onClicked: SceneSwitcher.removeMacro(win.macroId)
                    }
                }
            }
        }
        Rectangle { Layout.fillHeight: true; width: 1; color: Theme.border }

        /* The macro chosen. */
        ScrollView {
            id: editor
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            visible: win.macroId > 0
            ColumnLayout {
                width: editor.availableWidth
                spacing: 8
                Item { Layout.preferredHeight: 4 }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 14
                    Layout.rightMargin: 14
                    spacing: 8
                    Label { text: qsTr("Name") }
                    FormField {
                        Layout.fillWidth: true
                        text: win.draft.name || ""
                        onEditingFinished: if (text.trim() !== "" && text !== win.draft.name) win.mutate(d => { d.name = text.trim() })
                    }
                    FluxButton {
                        text: qsTr("Run actions now"); iconName: "fxm-play"; compact: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Runs the actions whatever the conditions say")
                        onClicked: SceneSwitcher.runMacro(win.macroId)
                    }
                }

                /* Conditions */
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 14
                    Layout.rightMargin: 14
                    spacing: 8
                    Text {
                        text: qsTr("When")
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                    }
                    SettingChoice {
                        Layout.preferredWidth: 150
                        visible: (win.draft.conditions || []).length > 1
                        options: [{id: "all", label: qsTr("all are true")}, {id: "any", label: qsTr("any is true")}]
                        value: win.draft.logic || "all"
                        onChosen: (id) => win.mutate(d => { d.logic = id })
                    }
                    Item { Layout.fillWidth: true }
                    SettingChoice {
                        id: addCondition
                        Layout.preferredWidth: 190
                        options: SceneSwitcher.conditionTypes
                        value: ""
                        missing: qsTr("Add a condition…")
                        onChosen: (id) => { win.addTo("conditions", SceneSwitcher.newCondition(id)); value = "" }
                    }
                }
                Text {
                    visible: (win.draft.conditions || []).length === 0
                    Layout.leftMargin: 14
                    text: qsTr("No conditions: this macro never acts by itself.")
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
                Repeater {
                    model: win.draft.conditions || []
                    delegate: Entry {
                        id: cond
                        required property var modelData
                        list: "conditions"
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        content: [
                            Label { text: win.typeLabel(SceneSwitcher.conditionTypes, cond.modelData.type) + ":"; color: Theme.text; font.weight: Font.DemiBold },
                            FormCheck {
                                text: qsTr("not"); checked: cond.modelData.not === true
                                onToggled: win.setField("conditions", cond.index, "not", checked)
                            },
                            /* window */
                            Pick {
                                visible: cond.modelData.type === "window"
                                implicitWidth: 130
                                options: [{id: "title", label: qsTr("Title matches")}, {id: "exe", label: qsTr("Program matches")}]
                                value: cond.modelData.field || "title"
                                onChosen: (id) => win.setField("conditions", cond.index, "field", id)
                            },
                            FormField {
                                visible: cond.modelData.type === "window"
                                width: 240
                                text: cond.modelData.text || ""
                                placeholderText: cond.modelData.field === "exe" ? qsTr("game.exe") : qsTr("Part of the title (a regular expression)")
                                onEditingFinished: if (text !== (cond.modelData.text || "")) win.setField("conditions", cond.index, "text", text)
                            },
                            FluxButton {
                                visible: cond.modelData.type === "window"
                                compact: true
                                text: qsTr("Use the window in front")
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("In front now: %1 (%2)").arg(win.front.title || "").arg(win.front.exe || "")
                                onClicked: {
                                    const f = SceneSwitcher.foreground()
                                    const exe = cond.modelData.field === "exe"
                                    win.setField("conditions", cond.index, "text",
                                                 (exe ? f.exe : f.title).replace(/[.*+?^${}()|[\]\\]/g, "\\$&"))
                                }
                            },
                            /* time */
                            FormField {
                                visible: cond.modelData.type === "time"
                                width: 70
                                text: cond.modelData.from || "09:00"
                                inputMask: "99:99"
                                onEditingFinished: win.setField("conditions", cond.index, "from", text)
                            },
                            Label { visible: cond.modelData.type === "time"; text: qsTr("to") },
                            FormField {
                                visible: cond.modelData.type === "time"
                                width: 70
                                text: cond.modelData.to || "17:00"
                                inputMask: "99:99"
                                onEditingFinished: win.setField("conditions", cond.index, "to", text)
                            },
                            Repeater {
                                model: cond.modelData.type === "time" ? win.days : []
                                delegate: FluxButton {
                                    required property string modelData
                                    required property int index
                                    readonly property bool on: ((cond.modelData.days === undefined ? 127 : cond.modelData.days) & (1 << index)) !== 0
                                    text: modelData
                                    compact: true
                                    checkable: true
                                    checked: on
                                    onClicked: win.setField("conditions", cond.index, "days",
                                                            (cond.modelData.days === undefined ? 127 : cond.modelData.days) ^ (1 << index))
                                }
                            },
                            /* idle */
                            Row {
                                visible: cond.modelData.type === "idle"
                                spacing: 6
                                Label { text: qsTr("no keyboard or mouse for"); anchors.verticalCenter: parent.verticalCenter }
                                Num {
                                    suffix: "s"
                                    value: cond.modelData.seconds || 0
                                    onCommitted: (v) => win.setField("conditions", cond.index, "seconds", Math.max(1, v))
                                }
                            },
                            /* scene */
                            Pick {
                                visible: cond.modelData.type === "scene"
                                implicitWidth: 120
                                options: [{id: "program", label: qsTr("Program is")}, {id: "preview", label: qsTr("Preview is")}]
                                value: cond.modelData.where || "program"
                                onChosen: (id) => win.setField("conditions", cond.index, "where", id)
                            },
                            Pick {
                                visible: cond.modelData.type === "scene"
                                options: win.sceneOptions()
                                value: String(cond.modelData.scene || 0)
                                missing: qsTr("Choose a scene")
                                onChosen: (id) => win.setField("conditions", cond.index, "scene", Number(id))
                            },
                            /* output */
                            Pick {
                                visible: cond.modelData.type === "output"
                                implicitWidth: 130
                                options: [{id: "stream", label: qsTr("Streaming")}, {id: "record", label: qsTr("Recording")}]
                                value: cond.modelData.output || "stream"
                                onChosen: (id) => win.setField("conditions", cond.index, "output", id)
                            },
                            Pick {
                                visible: cond.modelData.type === "output"
                                implicitWidth: 110
                                options: [{id: "on", label: qsTr("is on")}, {id: "off", label: qsTr("is off")}]
                                value: cond.modelData.on === false ? "off" : "on"
                                onChosen: (id) => win.setField("conditions", cond.index, "on", id === "on")
                            },
                            /* media */
                            Pick {
                                visible: cond.modelData.type === "media"
                                options: win.mediaOptions()
                                value: String(cond.modelData.source || 0)
                                missing: qsTr("Choose a media source")
                                onChosen: (id) => win.setField("conditions", cond.index, "source", Number(id))
                            },
                            Pick {
                                visible: cond.modelData.type === "media"
                                implicitWidth: 130
                                options: [{id: "ended", label: qsTr("has ended")}, {id: "playing", label: qsTr("is playing")},
                                          {id: "paused", label: qsTr("is paused")}]
                                value: cond.modelData.state || "ended"
                                onChosen: (id) => win.setField("conditions", cond.index, "state", id)
                            },
                            /* for how long */
                            Row {
                                visible: cond.modelData.type !== "idle"
                                spacing: 6
                                Label { text: qsTr("for at least"); anchors.verticalCenter: parent.verticalCenter }
                                Num {
                                    suffix: "s"
                                    value: cond.modelData.hold || 0
                                    onCommitted: (v) => win.setField("conditions", cond.index, "hold", Math.max(0, v))
                                }
                            }
                        ]
                    }
                }

                /* Actions */
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 14
                    Layout.rightMargin: 14
                    Layout.topMargin: 8
                    spacing: 8
                    Text {
                        text: qsTr("Then")
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                    }
                    Item { Layout.fillWidth: true }
                    SettingChoice {
                        implicitWidth: 190
                        options: SceneSwitcher.actionTypes
                        value: ""
                        missing: qsTr("Add an action…")
                        onChosen: (id) => { win.refreshTargets(); win.addTo("actions", SceneSwitcher.newAction(id)); value = "" }
                    }
                }
                Repeater {
                    model: win.draft.actions || []
                    delegate: Entry {
                        id: act
                        required property var modelData
                        list: "actions"
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        content: [
                            Label { text: (act.index + 1) + ". " + win.typeLabel(SceneSwitcher.actionTypes, act.modelData.type) + ":"; color: Theme.text; font.weight: Font.DemiBold },
                            /* scene */
                            Pick {
                                visible: act.modelData.type === "scene"
                                options: win.sceneOptions()
                                value: String(act.modelData.scene || 0)
                                missing: qsTr("Choose a scene")
                                onChosen: (id) => win.setField("actions", act.index, "scene", Number(id))
                            },
                            Pick {
                                visible: act.modelData.type === "scene"
                                implicitWidth: 130
                                options: [{id: "program", label: qsTr("to the program")}, {id: "preview", label: qsTr("to the preview")}]
                                value: act.modelData.target || "program"
                                onChosen: (id) => win.setField("actions", act.index, "target", id)
                            },
                            /* output */
                            Pick {
                                visible: act.modelData.type === "output"
                                implicitWidth: 110
                                options: [{id: "start", label: qsTr("Start")}, {id: "stop", label: qsTr("Stop")}, {id: "toggle", label: qsTr("Toggle")}]
                                value: act.modelData.action || "start"
                                onChosen: (id) => win.setField("actions", act.index, "action", id)
                            },
                            Pick {
                                visible: act.modelData.type === "output"
                                implicitWidth: 130
                                options: [{id: "stream", label: qsTr("the stream")}, {id: "record", label: qsTr("the recording")}]
                                value: act.modelData.output || "record"
                                onChosen: (id) => win.setField("actions", act.index, "output", id)
                            },
                            /* media */
                            Pick {
                                visible: act.modelData.type === "media"
                                options: win.mediaOptions()
                                value: String(act.modelData.source || 0)
                                missing: qsTr("Choose a media source")
                                onChosen: (id) => win.setField("actions", act.index, "source", Number(id))
                            },
                            Pick {
                                visible: act.modelData.type === "media"
                                implicitWidth: 130
                                options: [{id: "play", label: qsTr("Play")}, {id: "pause", label: qsTr("Pause")},
                                          {id: "restart", label: qsTr("Restart")}, {id: "next", label: qsTr("Next in playlist")},
                                          {id: "previous", label: qsTr("Previous in playlist")}]
                                value: act.modelData.action || "restart"
                                onChosen: (id) => win.setField("actions", act.index, "action", id)
                            },
                            /* mute */
                            Pick {
                                visible: act.modelData.type === "mute"
                                implicitWidth: 110
                                options: [{id: "mute", label: qsTr("Mute")}, {id: "unmute", label: qsTr("Unmute")}, {id: "toggle", label: qsTr("Toggle")}]
                                value: act.modelData.state || "mute"
                                onChosen: (id) => win.setField("actions", act.index, "state", id)
                            },
                            Pick {
                                visible: act.modelData.type === "mute"
                                options: win.channelOptions()
                                value: String(act.modelData.channel || "")
                                missing: qsTr("Choose a channel")
                                onChosen: (id) => win.setField("actions", act.index, "channel", id)
                            },
                            /* visible */
                            Pick {
                                visible: act.modelData.type === "visible"
                                implicitWidth: 110
                                options: [{id: "show", label: qsTr("Show")}, {id: "hide", label: qsTr("Hide")}]
                                value: act.modelData.visible === false ? "hide" : "show"
                                onChosen: (id) => win.setField("actions", act.index, "visible", id === "show")
                            },
                            Pick {
                                visible: act.modelData.type === "visible"
                                options: win.sceneOptions()
                                value: String(act.modelData.scene || 0)
                                missing: qsTr("in the scene…")
                                onChosen: (id) => win.setField("actions", act.index, "scene", Number(id))
                            },
                            Pick {
                                visible: act.modelData.type === "visible"
                                options: win.itemOptions(act.modelData.scene || 0)
                                value: String(act.modelData.source || 0)
                                missing: qsTr("the source…")
                                onChosen: (id) => win.setField("actions", act.index, "source", Number(id))
                            },
                            /* wait */
                            Num {
                                visible: act.modelData.type === "wait"
                                suffix: "s"
                                value: act.modelData.seconds || 0
                                onCommitted: (v) => win.setField("actions", act.index, "seconds", Math.max(0, v))
                            },
                            Label {
                                visible: act.modelData.type === "wait"
                                text: qsTr("then the actions below")
                            }
                        ]
                    }
                }
                Text {
                    visible: (win.draft.actions || []).length === 0
                    Layout.leftMargin: 14
                    text: qsTr("No actions yet.")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }

                /* Options */
                Text {
                    Layout.leftMargin: 14
                    Layout.topMargin: 8
                    text: qsTr("Options")
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.DemiBold
                }
                FluxSwitch {
                    Layout.leftMargin: 14
                    text: qsTr("Switch back when the conditions stop being true")
                    hint: qsTr("The scene that was on the program before this macro's scene action returns, if the program is still on that scene.")
                    checked: win.draft.revert === true
                    onToggled: (on) => win.mutate(d => { d.revert = on })
                }
                RowLayout {
                    Layout.leftMargin: 14
                    spacing: 8
                    Label { text: qsTr("Not again within") }
                    Num {
                        suffix: "s"
                        value: win.draft.cooldown || 0
                        onCommitted: (v) => win.mutate(d => { d.cooldown = Math.max(0, v) })
                    }
                }
                Item { Layout.preferredHeight: 16 }
            }
        }
        Item {
            visible: win.macroId === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Text {
                anchors.centerIn: parent
                width: parent.width - 60
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("Choose a macro, or add one.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
            }
        }
      }
      WindowFooter { onCloseClicked: win.close() }
    }
}
