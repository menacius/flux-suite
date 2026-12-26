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
    width: 1180
    height: 700
    minimumWidth: 860
    minimumHeight: 500

    property int macroId: 0
    property var draft: ({})
    property var front: ({})
    /* Counts up when what the choices name may have changed. */
    property int stamp: 0

    readonly property var days: [qsTr("Mon"), qsTr("Tue"), qsTr("Wed"), qsTr("Thu"), qsTr("Fri"), qsTr("Sat"), qsTr("Sun")]

    onAboutToShow: {
        ++stamp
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
    /* The colour is kept when the popup closes: every edit remakes the rows. */
    property var colorKeep: null
    property string colorNow
    function chooseColor(item, value, keep) {
        colorKeep = keep
        colorNow = String(value)
        colorPopup.choose(item, value, (c) => { win.colorNow = String(c); item.color = c })
    }
    function setField(list, i, key, value) { mutate(d => { d[list][i][key] = value }) }
    function addTo(list, entry) { mutate(d => { d[list].push(entry) }) }
    function removeFrom(list, i) { mutate(d => { d[list].splice(i, 1) }) }
    function moveIn(list, i, by) { mutate(d => { d[list].splice(i + by, 0, d[list].splice(i, 1)[0]) }) }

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
        function onScenesChanged() { if (win.visible) ++win.stamp }
        function onKeysChanged() { if (win.visible) ++win.stamp }
        function onTitleSetupsChanged() { if (win.visible) ++win.stamp }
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
    /* One control of a condition or action, as SceneSwitcher.fields() says. */
    component FieldItem: Row {
        id: fieldItem
        required property var field
        required property var entry
        required property string list
        required property int at
        readonly property var now: entry[field.key] !== undefined ? entry[field.key] : field.def
        function set(value) { win.setField(list, at, field.key, value) }
        spacing: 6
        Label {
            visible: text !== ""
            text: fieldItem.field.label || ""
            anchors.verticalCenter: parent.verticalCenter
        }
        Loader {
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: fieldItem.field.kind === "choice" ? pickField
                           : fieldItem.field.kind === "number" ? numberField
                           : fieldItem.field.kind === "days" ? daysField
                           : fieldItem.field.kind === "color" ? colorField
                           : fieldItem.field.kind === "front" ? frontField : textField
        }
        Component {
            id: pickField
            SettingChoice {
                implicitWidth: fieldItem.field.width
                iconName: fieldItem.field.icon || "dots"
                options: fieldItem.field.options
                value: String(fieldItem.now)
                missing: fieldItem.field.missing || ""
                onChosen: (id) => fieldItem.set(fieldItem.field.options.find(o => o.id === id).value)
            }
        }
        Component {
            id: numberField
            Num {
                suffix: fieldItem.field.suffix || ""
                decimals: Number(fieldItem.now) % 1 === 0 ? 0 : 2
                from: fieldItem.field.from
                to: fieldItem.field.to
                value: Number(fieldItem.now)
                onCommitted: (v) => fieldItem.set(v)
            }
        }
        Component {
            id: textField
            FormField {
                width: fieldItem.field.width
                text: String(fieldItem.now)
                placeholderText: fieldItem.field.placeholder || ""
                onEditingFinished: if (text !== String(fieldItem.now)) fieldItem.set(text)
            }
        }
        Component {
            id: daysField
            Row {
                spacing: 4
                Repeater {
                    model: win.days
                    delegate: FluxButton {
                        required property string modelData
                        required property int index
                        text: modelData
                        compact: true
                        checkable: true
                        checked: (Number(fieldItem.now) & (1 << index)) !== 0
                        onClicked: fieldItem.set(Number(fieldItem.now) ^ (1 << index))
                    }
                }
            }
        }
        Component {
            id: colorField
            Rectangle {
                id: swatch
                implicitWidth: fieldItem.field.width
                implicitHeight: 26
                radius: Theme.r(4)
                color: String(fieldItem.now) || "white"
                border.color: swatchHover.hovered ? Theme.bright : Theme.borderStrong
                HoverHandler { id: swatchHover; cursorShape: Qt.PointingHandCursor }
                /* A change draws the row anew, and this swatch with it: the
                 * popup hangs from the window. */
                TapHandler { onTapped: win.chooseColor(swatch, fieldItem.now, (c) => win.setField(list, at, key, c))
                             readonly property string list: fieldItem.list
                             readonly property int at: fieldItem.at
                             readonly property string key: fieldItem.field.key }
            }
        }
        Component {
            id: frontField
            FluxButton {
                compact: true
                text: qsTr("Use the window in front")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("In front now: %1 (%2)").arg(win.front.title || "").arg(win.front.exe || "")
                onClicked: {
                    const f = SceneSwitcher.foreground()
                    const found = fieldItem.entry.field === "exe" ? f.exe : f.title
                    fieldItem.set((found || "").replace(/[.*+?^${}()|[\]\\]/g, "\\$&"))
                }
            }
        }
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
        /* The controls of what the row holds, and a line under them. Its width
         * is the row's, not the controls': those are sized by what they hold. */
        property var fields: []
        readonly property var controls: fields.filter(f => f.kind !== "note")
        readonly property var note: fields.find(f => f.kind === "note") || null
        Layout.fillWidth: true
        implicitHeight: holder.contentHeight + 16 + (note ? noteText.implicitHeight + 8 : 0)
        color: Theme.raised
        radius: Theme.r(6)
        border.color: Theme.border
        FormHint {
            id: noteText
            visible: entry.note !== null
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 8 }
            color: entry.note && entry.note.warning ? Theme.warning : Theme.muted
            text: entry.note ? entry.note.label : ""
        }
        RowLayout {
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            height: holder.contentHeight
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
      property FluxColorPopup popup: FluxColorPopup {
          id: colorPopup
          onClosed: {
              const keep = win.colorKeep
              win.colorKeep = null
              if (keep)
                  Qt.callLater(() => keep(win.colorNow))
          }
      }
      RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0

        /* The macros. */
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 370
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
                        fields: (win.stamp, SceneSwitcher.fields("conditions", modelData))
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        content: [
                            Label { height: 28; text: win.typeLabel(SceneSwitcher.conditionTypes, cond.modelData.type) + ":"; color: Theme.text; font.weight: Font.DemiBold },
                            FormCheck {
                                height: 28
                                text: qsTr("not"); checked: cond.modelData.not === true
                                onToggled: win.setField("conditions", cond.index, "not", checked)
                            },
                            Repeater {
                                model: cond.controls
                                delegate: FieldItem {
                                    required property var modelData
                                    field: modelData
                                    entry: cond.modelData
                                    list: "conditions"
                                    at: cond.index
                                }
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
                        implicitWidth: 280
                        options: SceneSwitcher.actionTypes
                        value: ""
                        missing: qsTr("Add an action…")
                        onChosen: (id) => { ++win.stamp; win.addTo("actions", SceneSwitcher.newAction(id)); value = "" }
                    }
                }
                Repeater {
                    model: win.draft.actions || []
                    delegate: Entry {
                        id: act
                        required property var modelData
                        list: "actions"
                        fields: (win.stamp, SceneSwitcher.fields("actions", modelData))
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        content: [
                            Label { height: 28; text: (act.index + 1) + ". " + win.typeLabel(SceneSwitcher.actionTypes, act.modelData.type) + ":"; color: Theme.text; font.weight: Font.DemiBold },
                            Repeater {
                                model: act.controls
                                delegate: FieldItem {
                                    required property var modelData
                                    field: modelData
                                    entry: act.modelData
                                    list: "actions"
                                    at: act.index
                                }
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
                    Layout.rightMargin: 14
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
