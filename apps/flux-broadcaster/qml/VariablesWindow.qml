import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* Title variables ({!NAME!} in cue text), as the Flux Motion variables
 * window keeps them: per scene collection or global, text, image, colour or
 * sound, typed or read from a data source (one value, or a table column on
 * the row another variable names), and what a title on air does when one
 * changes. Import and export use Flux Motion's variables files. */
FluxWindow {
    id: win
    property var variables: []
    property var sources: []
    property string collection: ""
    property string defaultOnAir: "manual"
    property int chosen: -1
    property int scopeFilter: 0 // all, collection, global
    property string search: ""
    property string message: ""
    property bool dirty: false

    title: qsTr("Variables")
    width: 1000
    height: 640
    minimumWidth: 760
    minimumHeight: 440

    readonly property var typeKeys: ["text", "image", "color", "sound"]
    readonly property var typeNames: [qsTr("Text"), qsTr("Image"), qsTr("Colour"), qsTr("Sound")]
    readonly property var onAirKeys: ["default", "manual", "recue", "immediate"]
    readonly property var onAirNames: [qsTr("As set for all"), qsTr("At the next cue"), qsTr("Cue again"), qsTr("Change on air")]

    GraphicsCalls { id: calls }
    FluxColorPopup { id: colorPopup }

    function clone(v) { return JSON.parse(JSON.stringify(v)) }
    function edit() {
        message = ""
        load()
        open()
    }
    function load() {
        calls.call("vars-get", [], (ok, r) => {
            if (!ok) { message = r; return }
            variables = r.variables || []
            sources = r.sources || []
            collection = r.collection || ""
            defaultOnAir = r.defaultOnAir === "default" ? "manual" : (r.defaultOnAir || "manual")
            chosen = variables.length > 0 ? 0 : -1
            dirty = false
        })
    }
    readonly property var shown: {
        const result = []
        const needle = search.toLowerCase()
        for (let i = 0; i < variables.length; ++i) {
            const v = variables[i]
            if (scopeFilter === 1 && v.scope === "global") continue
            if (scopeFilter === 2 && v.scope !== "global") continue
            if (needle !== "" && (v.name + " " + v.value).toLowerCase().indexOf(needle) < 0) continue
            result.push(i)
        }
        return result
    }
    readonly property var variable: chosen >= 0 && chosen < variables.length ? variables[chosen] : null
    readonly property var link: variable && variable.link ? variable.link : ({})
    readonly property var linkSource: sources.find(s => s.id === link.source) || null

    function change(apply) {
        const list = clone(variables)
        apply(list[chosen])
        variables = list
        dirty = true
    }
    function validName(name) { return name.trim() !== "" && name.length <= 128 && !/[!{}\r\n]/.test(name) }
    function nameTaken(name, scope, except) {
        for (let i = 0; i < variables.length; ++i)
            if (i !== except && variables[i].scope === scope && variables[i].name.toLowerCase() === name.toLowerCase())
                return true
        return false
    }
    function freeName(base, scope) {
        let n = 1
        while (nameTaken(base + n, scope, -1)) ++n
        return base + n
    }
    function add() {
        const scope = scopeFilter === 2 ? "global" : "collection"
        const list = clone(variables)
        list.push({ name: freeName("NAME", scope), value: "", scope: scope })
        variables = list
        chosen = list.length - 1
        dirty = true
    }
    function duplicate() {
        if (!variable) return
        const copy = clone(variable)
        copy.name = freeName(variable.name + "_", variable.scope)
        delete copy.current
        const list = clone(variables)
        list.splice(chosen + 1, 0, copy)
        variables = list
        chosen = chosen + 1
        dirty = true
    }
    function remove() {
        if (!variable) return
        const list = clone(variables)
        list.splice(chosen, 1)
        variables = list
        chosen = Math.min(chosen, list.length - 1)
        dirty = true
    }
    function moveScope() {
        if (!variable) return
        const to = variable.scope === "global" ? "collection" : "global"
        if (nameTaken(variable.name, to, chosen)) {
            message = qsTr("There is already a variable “%1” there.").arg(variable.name)
            return
        }
        change(v => v.scope = to)
    }
    function save() {
        const list = variables.map(v => { const c = clone(v); delete c.current; return c })
        calls.call("vars-set", [{ defaultOnAir: defaultOnAir, variables: list }], (ok, r) => {
            if (!ok) { message = r; return }
            dirty = false
            close()
        })
    }
    function localPath(url) { return decodeURIComponent(url.toString().replace(/^file:\/{3}/, "")) }

    /* Import: read the file, then merge as chosen. */
    property var incoming: []
    function merge(replace, scopeMode) {
        const list = clone(variables)
        let added = 0, replaced = 0, kept = 0
        for (const v of incoming) {
            const item = clone(v)
            if (scopeMode === 1) item.scope = "collection"
            if (scopeMode === 2) item.scope = "global"
            if (!item.scope) item.scope = "collection"
            const at = list.findIndex(x => x.scope === item.scope && x.name.toLowerCase() === item.name.toLowerCase())
            if (at < 0) { list.push(item); ++added }
            else if (replace) { list[at].value = item.value; list[at].link = item.link; list[at].on_air = item.on_air; ++replaced }
            else ++kept
        }
        variables = list
        dirty = true
        message = qsTr("Imported: %1 added, %2 replaced, %3 kept.").arg(added).arg(replaced).arg(kept)
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import variables")
        nameFilters: [qsTr("Variables (*.json)")]
        onAccepted: calls.call("vars-read", [win.localPath(selectedFile)], (ok, r) => {
            if (!ok) { win.message = r; return }
            win.incoming = r.variables || []
            importPopup.open()
        })
    }
    FileDialog {
        id: exportDialog
        title: qsTr("Export variables")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("Variables (*.json)")]
        onAccepted: {
            const list = win.shown.map(i => { const c = win.clone(win.variables[i]); delete c.current; return c })
            calls.call("vars-write", [win.localPath(selectedFile), list], (ok, r) => {
                win.message = ok ? qsTr("Exported %1 variables.").arg(r) : r
            })
        }
    }
    FileDialog {
        id: valueDialog
        title: win.variable && win.variable.type === "sound" ? qsTr("Choose a sound") : qsTr("Choose an image")
        nameFilters: win.variable && win.variable.type === "sound"
                     ? [qsTr("Sounds (*.wav *.mp3 *.ogg *.flac *.m4a)"), qsTr("All files (*)")]
                     : [qsTr("Images (*.png *.jpg *.jpeg *.webp *.gif *.bmp *.svg)"), qsTr("All files (*)")]
        onAccepted: win.change(v => v.value = win.localPath(selectedFile))
    }
    Popup {
        id: importPopup
        anchors.centerIn: parent
        width: 380
        padding: 14
        modal: true
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: ColumnLayout {
            spacing: 10
            FormLabel { text: qsTr("Import %1 variables").arg(win.incoming.length); font.weight: Font.DemiBold }
            FormLabel { text: qsTr("Into") }
            FormChoice { icons: ["folder", "folders", "api"]; id: importScope; Layout.fillWidth: true
                             model: [qsTr("Where the file puts them"), qsTr("This scene collection"), qsTr("Global")] }
            FormLabel { text: qsTr("A variable that already exists") }
            FormChoice { icons: ["lock", "file-import"]; id: importReplace; Layout.fillWidth: true
                             model: [qsTr("Keep mine"), qsTr("Take the file's")] }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                FluxButton { text: qsTr("Cancel"); compact: true; onClicked: importPopup.close() }
                FluxButton { text: qsTr("Import"); compact: true; tone: Theme.accent
                             onClicked: { win.merge(importReplace.currentIndex === 1, importScope.currentIndex); importPopup.close() } }
            }
        }
    }

    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 8
            FormTabs {
                labels: [qsTr("All"), win.collection !== "" ? qsTr("Collection “%1”").arg(win.collection) : qsTr("This collection"), qsTr("Global")]
                current: win.scopeFilter
                onCurrentChanged: win.scopeFilter = current
            }
            FormField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search")
                onTextChanged: win.search = text
            }
            FormLabel { text: qsTr("When a value changes on air") }
            FormChoice { iconName: "cue";
                Layout.preferredWidth: 170
                model: win.onAirNames.slice(1)
                currentIndex: Math.max(0, win.onAirKeys.indexOf(win.defaultOnAir) - 1)
                onActivated: (i) => { win.defaultOnAir = win.onAirKeys[i + 1]; win.dirty = true }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                FormTableRow {
                    Layout.fillWidth: true
                    header: true
                    cells: [qsTr("Name"), qsTr("Type"), qsTr("Value"), qsTr("Source"), qsTr("On air"), qsTr("Scope")]
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: win.shown.length
                    ScrollBar.vertical: ScrollBar {}
                    delegate: FormTableRow {
                        required property int index
                        rowIndex: index
                        readonly property var v: win.variables[win.shown[index]] || ({})
                        width: ListView.view.width
                        chosen: win.chosen === win.shown[index]
                        cells: [v.name, win.typeNames[Math.max(0, win.typeKeys.indexOf(v.type || "text"))],
                                v.link && v.link.source ? (v.current || "") : v.value,
                                v.link && v.link.source ? (win.sources.find(s => s.id === v.link.source) || { name: qsTr("Removed source") }).name
                                                            + " › " + v.link.field : "",
                                win.onAirNames[Math.max(0, win.onAirKeys.indexOf(v.on_air || "default"))],
                                v.scope === "global" ? qsTr("Global") : qsTr("Collection")]
                        onClicked: win.chosen = win.shown[index]
                    }
                }
                Text {
                    visible: win.shown.length === 0
                    Layout.fillWidth: true
                    Layout.margins: 20
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No variables. Add one, then type {!NAME!} in a cue to show its value.")
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.margins: 6
                    spacing: 2
                    FluxButton { iconName: "add"; text: qsTr("Add"); compact: true; tone: "transparent"; onClicked: win.add() }
                    FluxButton { iconName: "copy"; text: qsTr("Duplicate"); compact: true; tone: "transparent"
                                 enabled: win.variable !== null; onClicked: win.duplicate() }
                    FluxButton { iconName: "remove"; text: qsTr("Delete"); compact: true; tone: "transparent"
                                 enabled: win.variable !== null; onClicked: win.remove() }
                    FluxButton { iconName: "move-up"; compact: true; tone: "transparent"; enabled: win.variable !== null
                                 text: win.variable && win.variable.scope === "global" ? qsTr("Move to this collection") : qsTr("Make global")
                                 onClicked: win.moveScope() }
                    Item { Layout.fillWidth: true }
                    FluxButton { iconName: "file-import"; text: qsTr("Import…"); compact: true; tone: "transparent"
                                 onClicked: importDialog.open() }
                    FluxButton { iconName: "file-export"; text: qsTr("Export…"); compact: true; tone: "transparent"
                                 enabled: win.shown.length > 0; onClicked: exportDialog.open() }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

            /* The chosen variable */
            Flickable {
                Layout.preferredWidth: 360
                Layout.fillHeight: true
                contentHeight: editor.implicitHeight + 24
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                ColumnLayout {
                    id: editor
                    visible: win.variable !== null
                    x: 14
                    y: 12
                    width: parent.width - 28
                    spacing: 6
                    FormHeading { text: qsTr("Variable") }
                    FormField {
                        id: nameField
                        Layout.fillWidth: true
                        text: win.variable ? win.variable.name : ""
                        color: win.validName(text) ? Theme.text : Theme.warning
                        onEditingFinished: {
                            const name = text.trim()
                            if (!win.variable || name === win.variable.name) return
                            if (!win.validName(name)) { win.message = qsTr("A name cannot be empty or contain ! { or }."); return }
                            if (win.nameTaken(name, win.variable.scope, win.chosen)) { win.message = qsTr("“%1” is taken.").arg(name); return }
                            win.message = ""
                            win.change(v => v.name = name)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        FormHint { Layout.fillWidth: true; text: win.variable ? "{!" + win.variable.name + "!}" : ""; font.family: Theme.monoFamily }
                        FluxButton {
                            iconName: "copy"
                            text: qsTr("Copy token")
                            compact: true
                            tone: "transparent"
                            onClicked: { tokenCopy.text = "{!" + win.variable.name + "!}"; tokenCopy.selectAll(); tokenCopy.copy() }
                        }
                        TextEdit { id: tokenCopy; visible: false }
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 10
                        rowSpacing: 6
                        FormLabel { text: qsTr("Type") }
                        FormChoice { iconName: "variable";
                            Layout.fillWidth: true
                            model: win.typeNames
                            currentIndex: win.variable ? Math.max(0, win.typeKeys.indexOf(win.variable.type || "text")) : 0
                            onActivated: (i) => win.change(v => { if (i === 0) delete v.type; else v.type = win.typeKeys[i] })
                        }
                        FormLabel { text: qsTr("On air") }
                        FormChoice { iconName: "cue";
                            Layout.fillWidth: true
                            model: win.onAirNames
                            currentIndex: win.variable ? Math.max(0, win.onAirKeys.indexOf(win.variable.on_air || "default")) : 0
                            onActivated: (i) => win.change(v => { if (i === 0) delete v.on_air; else v.on_air = win.onAirKeys[i] })
                        }
                    }
                    FormLabel { text: win.linkSource ? qsTr("Value when the source has none") : qsTr("Value") }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Rectangle {
                            id: swatch
                            visible: win.variable && win.variable.type === "color"
                            Layout.preferredWidth: 28
                            Layout.preferredHeight: 28
                            radius: 4
                            border.color: Theme.borderStrong
                            color: win.variable && /^#?([0-9a-f]{6}|[0-9a-f]{8})$/i.test(win.variable.value)
                                   ? (win.variable.value[0] === "#" ? win.variable.value : "#" + win.variable.value) : "transparent"
                            TapHandler {
                                onTapped: colorPopup.choose(swatch, swatch.color, (c) => win.change(v => v.value = c.toString().toUpperCase()), true,
                                                            qsTr("Variable colour"))
                            }
                        }
                        TextArea {
                            id: valueField
                            Layout.fillWidth: true
                            implicitHeight: Math.max(28, Math.min(120, contentHeight + 12))
                            text: win.variable ? win.variable.value : ""
                            color: Theme.text
                            selectByMouse: true
                            wrapMode: TextEdit.Wrap
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            background: Rectangle { radius: 4; color: Theme.input; border.color: valueField.activeFocus ? Theme.accent : Theme.border }
                            onEditingFinished: if (win.variable && text !== win.variable.value) win.change(v => v.value = text)
                        }
                        FluxButton {
                            visible: win.variable && (win.variable.type === "image" || win.variable.type === "sound")
                            iconName: "folder"
                            compact: true
                            onClicked: valueDialog.open()
                        }
                    }

                    FormHeading { text: qsTr("Read from a data source"); Layout.topMargin: 10 }
                    FormChoice { iconName: "database";
                        Layout.fillWidth: true
                        model: [qsTr("Not linked (typed)")].concat(win.sources.map(s => s.name))
                        currentIndex: win.linkSource ? win.sources.indexOf(win.linkSource) + 1 : 0
                        onActivated: (i) => win.change(v => {
                            if (i === 0) { delete v.link; return }
                            const s = win.sources[i - 1]
                            v.link = { source: s.id, field: s.fields.length ? s.fields[0] : "" }
                        })
                    }
                    FormChoice { icons: ["variable", "table"];
                        id: linkMode
                        visible: win.linkSource !== null
                        Layout.fillWidth: true
                        model: [qsTr("One value"), qsTr("A column of a table, on the row another variable names")]
                        currentIndex: win.link.row_variable ? 1 : 0
                        onActivated: (i) => win.change(v => {
                            if (i === 0) { delete v.link.row_variable; delete v.link.table; delete v.link.key_column; v.link.field = win.linkSource.fields[0] || "" }
                            else {
                                const t = win.linkSource.tables[0]
                                const other = win.variables.find(x => x.name !== v.name)
                                v.link.table = t ? t.path : ""
                                v.link.field = t && t.columns.length ? t.columns[0] : ""
                                v.link.row_variable = other ? other.name : "ROW"
                            }
                        })
                    }
                    GridLayout {
                        visible: win.linkSource !== null
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 10
                        rowSpacing: 6
                        readonly property bool byRow: !!win.link.row_variable
                        readonly property var table: win.linkSource ? (win.linkSource.tables.find(t => t.path === win.link.table) || null) : null
                        readonly property var columnNames: table ? table.columns : []
                        FormLabel { visible: parent.byRow; text: qsTr("Table") }
                        FormChoice { iconName: "table";
                            visible: parent.byRow
                            Layout.fillWidth: true
                            model: win.linkSource ? win.linkSource.tables.map(t => t.path || qsTr("rows")) : []
                            currentIndex: win.linkSource ? Math.max(0, win.linkSource.tables.findIndex(t => t.path === win.link.table)) : 0
                            onActivated: (i) => win.change(v => { v.link.table = win.linkSource.tables[i].path })
                        }
                        FormLabel { text: parent.byRow ? qsTr("Column") : qsTr("Value") }
                        FormChoice { iconName: "table";
                            Layout.fillWidth: true
                            readonly property var options: parent.byRow ? parent.columnNames : (win.linkSource ? win.linkSource.fields : [])
                            model: options.indexOf(win.link.field) < 0 && win.link.field ? options.concat([win.link.field]) : options
                            currentIndex: Math.max(0, model.indexOf(win.link.field))
                            onActivated: (i) => win.change(v => v.link.field = model[i])
                        }
                        FormLabel { visible: parent.byRow; text: qsTr("Row named by") }
                        FormChoice { iconName: "variable";
                            visible: parent.byRow
                            Layout.fillWidth: true
                            readonly property var names: win.variables.filter(x => win.variable && x.name !== win.variable.name).map(x => x.name)
                            model: names.indexOf(win.link.row_variable) < 0 && win.link.row_variable ? names.concat([win.link.row_variable]) : names
                            currentIndex: Math.max(0, model.indexOf(win.link.row_variable))
                            onActivated: (i) => win.change(v => v.link.row_variable = model[i])
                        }
                        FormLabel { visible: parent.byRow; text: qsTr("Matched in") }
                        FormChoice { iconName: "table";
                            visible: parent.byRow
                            Layout.fillWidth: true
                            model: [qsTr("Row number (1, 2, …)")].concat(parent.columnNames)
                            currentIndex: win.link.key_column ? parent.columnNames.indexOf(win.link.key_column) + 1 : 0
                            onActivated: (i) => win.change(v => { if (i === 0) delete v.link.key_column; else v.link.key_column = model[i] })
                        }
                    }
                    FormHint {
                        visible: win.linkSource !== null
                        Layout.fillWidth: true
                        text: qsTr("Now: %1").arg(win.variable && win.variable.current !== undefined ? win.variable.current : qsTr("(after saving)"))
                        color: Theme.accentText
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: win.message
                color: Theme.warning
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton { text: qsTr("Cancel"); onClicked: win.close() }
            FluxButton { text: qsTr("Save"); tone: Theme.accent; onClicked: win.save() }
        }
    }
}
