import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* A title's data sources, as the Flux Motion data sources window keeps them:
 * the scene collection's sources (files, web addresses, WebSockets, typed
 * values), what each one holds now, and which layer of the title shows which
 * value in which format. Overview is the everyday form; Advanced has every
 * provider setting, the source's fields and each binding's format, fallback
 * and replacements. Edits are previewed live and kept with Save. */
FluxWindow {
    id: win
    property string titleId
    property string titleName
    property var sources: []
    property var layers: []
    property var removed: []
    property var presets: []
    property int current: -1
    property var view: ({})
    property string table: ""
    property int tableRow: -1
    property string fieldFilter: ""
    property int bindingLayer: -1
    property bool dirty: false
    property bool saved: false
    property string message: ""

    title: qsTr("Data sources · %1").arg(titleName)
    width: 1080
    height: 720
    minimumWidth: 820
    minimumHeight: 520

    readonly property var source: current >= 0 && current < sources.length ? sources[current] : null
    readonly property var provider: source ? source.provider : ({})
    readonly property var typeNames: [qsTr("None"), qsTr("JSON file"), qsTr("CSV file"), qsTr("Web address (JSON)"),
                                      qsTr("WebSocket"), qsTr("Text file"), qsTr("Typed values")]
    readonly property var dataTypes: [qsTr("Text"), qsTr("Whole number"), qsTr("Number"), qsTr("Yes/No"), qsTr("Colour"),
                                      qsTr("Date and time"), qsTr("File"), qsTr("Web address")]
    /* Update modes in the order shown, as refresh_mode values. */
    readonly property var updateModes: [1, 0, 2]

    GraphicsCalls { id: calls }

    function edit(id) {
        titleId = id
        saved = false
        message = ""
        load()
        open()
    }
    function load() {
        calls.call("data-load", [titleId], (ok, r) => {
            if (!ok) { message = r; return }
            titleName = r.title
            sources = r.sources || []
            layers = (r.layers || []).map(l => Object.assign(l, { edited: false }))
            presets = r.presets || []
            removed = []
            current = sources.length > 0 ? 0 : -1
            table = ""
            dirty = false
            preview()
            poll()
        })
    }
    onClosed: if (!saved && titleId !== "") calls.call("data-cancel", [])

    function clone(v) { return JSON.parse(JSON.stringify(v)) }
    function sourceName(s) { return s ? (s.name || typeNames[s.provider.type] || qsTr("Source")) : "" }
    function sourceById(id) {
        for (let i = 0; i < sources.length; ++i)
            if (sources[i].id === id) return sources[i]
        return null
    }
    function changeSource(apply, reread) {
        const list = clone(sources)
        apply(list[current])
        sources = list
        dirty = true
        if (reread !== false) previewTimer.restart()
    }
    function setProvider(change) { changeSource(s => Object.assign(s.provider, change)) }
    function addSource(s) {
        const list = clone(sources)
        list.push(s)
        sources = list
        current = list.length - 1
        table = ""
        dirty = true
        preview()
    }
    function removeSource() {
        if (!source) return
        const id = source.id
        removed = removed.concat([id])
        const ls = clone(layers)
        for (const l of ls) {
            const before = l.bindings.length
            l.bindings = l.bindings.filter(b => b.source_id !== id)
            if (l.bindings.length !== before) l.edited = true
        }
        layers = ls
        const list = clone(sources)
        list.splice(current, 1)
        sources = list
        current = list.length > 0 ? 0 : -1
        dirty = true
        preview()
    }
    function preview() { calls.call("data-preview", [sources]) }
    function mainBinding(l) {
        for (const b of l.bindings)
            if (b.property_path === l.mainProperty) return b
        return null
    }
    function setBinding(index, binding) {
        const ls = clone(layers)
        const l = ls[index]
        l.bindings = l.bindings.filter(b => b.property_path !== l.mainProperty)
        if (binding) l.bindings.push(binding)
        l.edited = true
        layers = ls
        dirty = true
    }
    function changeBinding(index, apply) {
        const b = mainBinding(layers[index])
        if (!b) return
        const copy = clone(b)
        apply(copy)
        setBinding(index, copy)
    }
    function newBinding(l, sourceId, field) {
        return { enabled: true, property_path: l.mainProperty, source_id: sourceId, field_path: field,
                 formatter: "", formatter_config: clone(presets.length ? presets[0].formatter_config : {}),
                 has_fallback_value: false }
    }
    /* Keys sorted, so two formats compare whatever their key order. */
    function canonical(v) {
        if (Array.isArray(v)) return "[" + v.map(canonical).join(",") + "]"
        if (v && typeof v === "object")
            return "{" + Object.keys(v).sort().map(k => JSON.stringify(k) + ":" + canonical(v[k])).join(",") + "}"
        return JSON.stringify(v)
    }
    function presetIndex(b) {
        if (!b || (b.formatter || "") !== "") return -1
        const mine = canonical(b.formatter_config || {})
        for (let i = 0; i < presets.length; ++i)
            if (canonical(presets[i].formatter_config) === mine) return i
        return -1
    }

    property bool polling: false
    function poll() {
        if (!source || polling) return
        polling = true
        const request = { source: source.id, table: table, filter: fieldFilter, allPaths: tabs.current === 1,
                          bindings: layers.map(l => mainBinding(l) || {}) }
        calls.call("data-view", [request], (ok, r) => {
            polling = false
            if (ok && source && r.source === source.id) view = r
        })
    }
    Timer { id: previewTimer; interval: 400; onTriggered: win.preview() }
    Timer { interval: 800; repeat: true; running: win.visible && win.source !== null; onTriggered: win.poll() }
    onCurrentChanged: { view = ({}); table = ""; tableRow = -1; poll() }

    function addFromText(text) {
        if (text.trim() === "") return
        calls.call("data-detect", [text.trim()], (ok, r) => {
            if (!ok) { message = r; return }
            message = ""
            addSource(r)
            addressField.text = ""
        })
    }
    function addTypedValues() {
        calls.call("data-new-id", [], (ok, id) => {
            if (!ok) return
            addSource({ id: id, name: qsTr("Typed values"),
                        fields: [{ path: "value", name: "value", type: 0, has_default_value: false }],
                        provider: { type: 6, enabled: true, location: "", refresh_mode: 1,
                                    manual_values: { value: { type: 0, text: qsTr("Value") } } } })
            message = qsTr("Added with one field named “value”: add fields and type their values in Advanced.")
        })
    }
    function save() {
        const body = { sources: sources, removed: removed,
                       layers: layers.filter(l => l.edited).map(l => ({ id: l.id, bindings: l.bindings })) }
        calls.call("data-save", [titleId, body], (ok, r) => {
            if (!ok) { message = r; return }
            saved = true
            dirty = false
            close()
        })
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Choose a data file")
        nameFilters: [qsTr("Data files (*.json *.csv *.tsv *.txt)"), qsTr("All files (*)")]
        onAccepted: win.addFromText(decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    FileDialog {
        id: locationDialog
        title: qsTr("Choose the file")
        onAccepted: win.setProvider({ location: decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")) })
    }

    windowContent: ColumnLayout {
        spacing: 0
        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            handle: Rectangle { implicitWidth: 5; color: SplitHandle.pressed ? Theme.accent : Theme.border }

            /* ── Sources ── */
            ColumnLayout {
                SplitView.preferredWidth: 280
                SplitView.minimumWidth: 220
                spacing: 6
                FormHeading { text: qsTr("Sources"); Layout.margins: 12; Layout.bottomMargin: 0 }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 10
                    Layout.rightMargin: 10
                    spacing: 4
                    FormField {
                        id: addressField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Paste a web address or a file path")
                        onAccepted: win.addFromText(text)
                    }
                    FluxButton { iconName: "add"; compact: true; enabled: addressField.text.trim() !== ""
                                 onClicked: win.addFromText(addressField.text) }
                }
                RowLayout {
                    Layout.leftMargin: 10
                    Layout.rightMargin: 10
                    spacing: 4
                    FluxButton { iconName: "folder"; text: qsTr("Choose file…"); compact: true; onClicked: fileDialog.open() }
                    FluxButton { iconName: "edit"; text: qsTr("Typed values"); compact: true; onClicked: win.addTypedValues() }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.topMargin: 4
                    clip: true
                    model: win.sources.length
                    ScrollBar.vertical: ScrollBar {}
                    delegate: SelectableRow {
                        required property int index
                        readonly property var item: win.sources[index]
                        width: ListView.view.width
                        height: 44
                        iconName: "database"
                        label: win.sourceName(item)
                        subtitle: win.typeNames[item.provider.type] + (index === win.current && win.view.stateName
                                                                    ? " · " + win.view.stateName : "")
                        selected: index === win.current
                        onClicked: win.current = index
                    }
                }
                FormHint {
                    Layout.fillWidth: true
                    Layout.margins: 10
                    text: qsTr("Sources belong to the scene collection: every title can read them.")
                }
            }

            /* ── The chosen source ── */
            ColumnLayout {
                SplitView.fillWidth: true
                spacing: 0
                FormTabs {
                    id: tabs
                    Layout.leftMargin: 10
                    Layout.topMargin: 6
                    labels: [qsTr("Overview"), qsTr("Advanced")]
                    onCurrentChanged: win.poll()
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
                Text {
                    visible: !win.source
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Add a source: paste a web address or a file path, choose a file, or type values.")
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                StackLayout {
                    visible: win.source !== null
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: tabs.current
                    OverviewPane {}
                    AdvancedPane {}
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

    /* ── Overview: update mode, what the source holds, layers ── */
    component OverviewPane: ColumnLayout {
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.bottomMargin: 0
            spacing: 6
            FormField {
                Layout.fillWidth: true
                text: win.source ? win.source.name : ""
                placeholderText: qsTr("Name")
                onEditingFinished: if (win.source && text !== win.source.name) win.changeSource(s => s.name = text, false)
            }
            FluxButton { iconName: "refresh"; text: qsTr("Refresh"); compact: true
                         onClicked: calls.call("data-refresh", [win.source.id]) }
            FluxButton { iconName: "remove"; text: qsTr("Remove"); compact: true; onClicked: win.removeSource() }
        }
        FormHint {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            text: win.source ? win.typeNames[win.provider.type] + (win.provider.location ? ": " + win.provider.location : "") : ""
            elide: Text.ElideMiddle
            wrapMode: Text.NoWrap
        }
        RowLayout {
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 6
            FormLabel { text: qsTr("Update") }
            FormChoice { icons: ["refresh", "cue", "edit"];
                Layout.preferredWidth: 230
                model: [qsTr("Automatically"), qsTr("When a title is cued"), qsTr("Only when I press Refresh")]
                currentIndex: Math.max(0, win.updateModes.indexOf(win.provider.refresh_mode === undefined ? 1 : win.provider.refresh_mode))
                onActivated: (i) => win.setProvider({ refresh_mode: win.updateModes[i] })
            }
            FormLabel {
                visible: win.provider.type === 3 && win.provider.refresh_mode === 1
                text: qsTr("every")
            }
            FormNumberBox {
                visible: win.provider.type === 3 && win.provider.refresh_mode === 1
                from: 1
                to: 86400
                value: Math.max(1, Math.round((win.provider.polling_interval_ms || 5000) / 1000))
                onCommitted: (v) => win.setProvider({ polling_interval_ms: v * 1000 })
            }
            FormLabel { visible: win.provider.type === 3 && win.provider.refresh_mode === 1; text: qsTr("s") }
            Item { Layout.fillWidth: true }
            Text {
                text: (win.view.stateName || "") + (win.view.error ? ": " + win.view.error : "")
                color: win.view.state === 3 ? Theme.warning : win.view.state === 2 ? Theme.success : Theme.muted
                elide: Text.ElideRight
                Layout.maximumWidth: 360
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
        }

        /* A table of the source, when it has one. */
        RowLayout {
            visible: (win.view.tables || []).length > 0
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 6
            FormHeading { text: qsTr("Table") }
            FormChoice { iconName: "table";
                Layout.fillWidth: true
                readonly property var tables: win.view.tables || []
                model: tables.map(t => qsTr("%1 (%2 rows × %3 columns)").arg(t.path || qsTr("rows")).arg(t.rows).arg(t.columns.length))
                currentIndex: Math.max(0, tables.findIndex(t => t.path === (win.view.table ? win.view.table.path : win.table)))
                onActivated: (i) => { win.table = tables[i].path; win.tableRow = -1; win.poll() }
            }
            FluxButton {
                visible: win.provider.type === 2
                text: qsTr("Show the selected row")
                compact: true
                enabled: win.tableRow >= 0
                onClicked: win.setProvider({ csv_row_index: win.tableRow })
            }
        }
        ColumnLayout {
            visible: !!win.view.table
            Layout.fillWidth: true
            Layout.preferredHeight: 150
            Layout.maximumHeight: 150
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 0
            FormTableRow {
                Layout.fillWidth: true
                header: true
                cells: win.view.table ? win.view.table.columns : []
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: win.view.table ? win.view.table.rows.length : 0
                ScrollBar.vertical: ScrollBar {}
                delegate: FormTableRow {
                    required property int index
                    rowIndex: index
                    width: ListView.view.width
                    cells: win.view.table.rows[index]
                    chosen: win.tableRow === index || (win.provider.type === 2 && win.tableRow < 0 && win.provider.csv_row_index === index)
                    onClicked: win.tableRow = index
                }
            }
        }

        /* Fields and the layers that show them. */
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 12
            Layout.topMargin: 4
            spacing: 12
            ColumnLayout {
                Layout.preferredWidth: 300
                Layout.fillHeight: true
                spacing: 4
                RowLayout {
                    FormHeading { text: qsTr("Values") }
                    Item { Layout.fillWidth: true }
                    FormHint {
                        text: win.view.totalFields > (win.view.fields || []).length
                              ? qsTr("%1 of %2").arg((win.view.fields || []).length).arg(win.view.totalFields) : ""
                    }
                }
                FormField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("Find a value")
                    onTextChanged: { win.fieldFilter = text; win.poll() }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: (win.view.fields || []).length
                    ScrollBar.vertical: ScrollBar {}
                    delegate: FormTableRow {
                        required property int index
                        rowIndex: index
                        readonly property var field: win.view.fields[index]
                        width: ListView.view.width
                        cells: [field.path, field.value]
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 4
                FormHeading { text: qsTr("Layers of the title") }
                FormTableRow {
                    Layout.fillWidth: true
                    header: true
                    cells: [qsTr("Layer"), qsTr("Shows"), qsTr("Format"), qsTr("Shows now")]
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: win.layers.length
                    ScrollBar.vertical: ScrollBar {}
                    delegate: LayerBindingRow {}
                }
                FormHint {
                    Layout.fillWidth: true
                    text: qsTr("Choose a value of the selected source for each layer. Values of other sources stay as they are.")
                }
            }
        }
    }

    /* One layer: which value of the chosen source it shows, and how. */
    component LayerBindingRow: Rectangle {
        id: layerRow
        required property int index
        readonly property var layerInfo: win.layers[index]
        readonly property var binding: layerInfo ? win.mainBinding(layerInfo) : null
        readonly property bool elsewhere: binding !== null && win.source !== null && binding.source_id !== win.source.id
        readonly property var options: {
            const list = [{ label: qsTr("Nothing (as designed)"), field: "" }]
            if (elsewhere) {
                const other = win.sourceById(binding.source_id)
                list.push({ label: (other ? win.sourceName(other) : qsTr("Removed source")) + " › " + binding.field_path,
                            field: "\u0001" })
            }
            const fields = win.view.fields || []
            for (const f of fields)
                list.push({ label: f.path, field: f.path })
            if (binding && !elsewhere && !fields.some(f => f.path === binding.field_path))
                list.push({ label: binding.field_path, field: binding.field_path })
            return list
        }
        /* Four equal columns, as the header row has them. */
        readonly property real column: (width - 6 - 3 * 6) / 4
        width: ListView.view.width
        height: 32
        color: index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 6
            spacing: 6
            RowLayout {
                Layout.preferredWidth: layerRow.column
                spacing: 6
                FluxIcon { name: layerRow.layerInfo.kind === "image" ? "photo" : "edit"; size: 14; color: Theme.muted }
                FormLabel { Layout.fillWidth: true; text: layerRow.layerInfo.name }
            }
            FormChoice { iconName: "database";
                Layout.preferredWidth: layerRow.column
                textRole: "label"
                model: layerRow.options
                currentIndex: {
                    if (!layerRow.binding) return 0
                    if (layerRow.elsewhere) return 1
                    return Math.max(0, layerRow.options.findIndex(o => o.field === layerRow.binding.field_path))
                }
                onActivated: (i) => {
                    const option = layerRow.options[i]
                    if (option.field === "\u0001") return
                    if (option.field === "") { win.setBinding(layerRow.index, null); return }
                    const b = layerRow.binding && !layerRow.elsewhere ? win.clone(layerRow.binding)
                                                                       : win.newBinding(layerRow.layerInfo, win.source.id, option.field)
                    b.source_id = win.source.id
                    b.field_path = option.field
                    win.setBinding(layerRow.index, b)
                }
            }
            FormChoice { iconName: "filter";
                Layout.preferredWidth: layerRow.column
                enabled: layerRow.binding !== null
                readonly property int preset: win.presetIndex(layerRow.binding)
                model: win.presets.map(p => p.label).concat(preset < 0 && layerRow.binding ? [qsTr("Custom (Advanced)")] : [])
                currentIndex: !layerRow.binding ? 0 : preset < 0 ? win.presets.length : preset
                onActivated: (i) => {
                    if (i >= win.presets.length) return
                    win.changeBinding(layerRow.index, b => { b.formatter = ""; b.formatter_config = win.clone(win.presets[i].formatter_config) })
                }
            }
            FormLabel {
                Layout.preferredWidth: layerRow.column
                Layout.rightMargin: 6
                text: (win.view.shows || [])[layerRow.index] || ""
                color: Theme.accentText
            }
        }
    }

    /* ── Advanced: every provider setting, fields, connection, formats ── */
    component AdvancedPane: Flickable {
        contentHeight: advanced.implicitHeight + 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        readonly property int type: win.provider.type || 0
        ColumnLayout {
            id: advanced
            x: 14
            y: 12
            width: parent.width - 28
            spacing: 8

            FormHeading { text: qsTr("Provider") }
            GridLayout {
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 10
                rowSpacing: 6
                FormLabel { text: qsTr("Kind") }
                FormChoice { iconName: "variable";
                    Layout.fillWidth: true
                    model: win.typeNames.slice(1)
                    currentIndex: Math.max(0, (win.provider.type || 1) - 1)
                    onActivated: (i) => win.setProvider({ type: i + 1 })
                }
                FormCheck {
                    Layout.columnSpan: 2
                    text: qsTr("Enabled (connects on its own)")
                    checked: win.provider.enabled !== false
                    onToggled: win.setProvider({ enabled: checked })
                }
                FormLabel { text: qsTr("Location"); visible: type !== 6 }
                RowLayout {
                    visible: type !== 6
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    FormField {
                        Layout.fillWidth: true
                        text: win.provider.location || ""
                        onEditingFinished: if (text !== (win.provider.location || "")) win.setProvider({ location: text })
                    }
                    FluxButton { visible: type === 1 || type === 2 || type === 5; iconName: "folder"; compact: true
                                 onClicked: locationDialog.open() }
                }
                FormLabel { text: qsTr("Update") }
                FormChoice { icons: ["refresh", "cue", "edit"];
                    Layout.fillWidth: true
                    model: [qsTr("Automatically"), qsTr("When a title is cued"), qsTr("Only when I press Refresh")]
                    currentIndex: Math.max(0, win.updateModes.indexOf(win.provider.refresh_mode === undefined ? 1 : win.provider.refresh_mode))
                    onActivated: (i) => win.setProvider({ refresh_mode: win.updateModes[i] })
                }
                FormLabel { text: qsTr("Polling (ms, 0: none)") }
                FormNumberBox { value: win.provider.polling_interval_ms || 0; to: 86400000
                                 onCommitted: (v) => win.setProvider({ polling_interval_ms: v }) }
                FormLabel { text: qsTr("At most one update every (ms)") }
                FormNumberBox { value: win.provider.rate_limit_ms === undefined ? 50 : win.provider.rate_limit_ms; to: 60000
                                 onCommitted: (v) => win.setProvider({ rate_limit_ms: v }) }
                FormLabel { text: qsTr("Stale after (ms, 0: never)") }
                FormNumberBox { value: win.provider.stale_after_ms || 0; to: 86400000
                                 onCommitted: (v) => win.setProvider({ stale_after_ms: v }) }
                FormCheck {
                    Layout.columnSpan: 4
                    text: qsTr("Keep the last value when the source cannot be read")
                    checked: win.provider.keep_last_value !== false
                    onToggled: win.setProvider({ keep_last_value: checked })
                }
                FormLabel { visible: type === 1 || type === 3 || type === 4; text: qsTr("JSON root path") }
                FormField {
                    visible: type === 1 || type === 3 || type === 4
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    placeholderText: qsTr("e.g. data.match")
                    text: win.provider.root_path || ""
                    onEditingFinished: if (text !== (win.provider.root_path || "")) win.setProvider({ root_path: text })
                }
                FormLabel { visible: type === 5; text: qsTr("Value name") }
                FormField {
                    visible: type === 5
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    text: win.provider.text_field_path || "text"
                    onEditingFinished: win.setProvider({ text_field_path: text.trim() || "text" })
                }
            }

            /* CSV */
            GridLayout {
                visible: type === 2
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 10
                rowSpacing: 6
                FormCheck {
                    Layout.columnSpan: 2
                    text: qsTr("The first row has the column names")
                    checked: win.provider.csv_first_row_headers !== false
                    onToggled: win.setProvider({ csv_first_row_headers: checked })
                }
                FormLabel { text: qsTr("Row shown as values") }
                FormNumberBox { value: win.provider.csv_row_index || 0; to: 1000000
                                 onCommitted: (v) => win.setProvider({ csv_row_index: v }) }
                FormLabel { text: qsTr("Rename columns") }
                MappingText {
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    map: win.provider.csv_column_mapping || {}
                    separator: " = "
                    placeholder: qsTr("column = value name, one per line")
                    onEdited: (m) => win.setProvider({ csv_column_mapping: m })
                }
            }

            /* Web: request, retries and reconnection */
            GridLayout {
                visible: type === 3 || type === 4
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 10
                rowSpacing: 6
                FormLabel { text: qsTr("Headers") }
                MappingText {
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    map: win.provider.headers || {}
                    separator: ": "
                    placeholder: qsTr("Name: value, one per line")
                    onEdited: (m) => win.setProvider({ headers: m })
                }
                FormLabel { text: qsTr("Bearer token") }
                FormField {
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    echoMode: TextInput.PasswordEchoOnEdit
                    text: win.provider.authentication_token || ""
                    onEditingFinished: if (text !== (win.provider.authentication_token || "")) win.setProvider({ authentication_token: text })
                }
                FormLabel { text: qsTr("Timeout (ms)") }
                FormNumberBox { value: win.provider.timeout_ms || 5000; from: 100; to: 600000
                                 onCommitted: (v) => win.setProvider({ timeout_ms: v }) }
                FormLabel { text: qsTr("Retries") }
                FormNumberBox { value: win.provider.retry_count === undefined ? 2 : win.provider.retry_count; to: 20
                                 onCommitted: (v) => win.setProvider({ retry_count: v }) }
                FormLabel { text: qsTr("Wait between retries (ms)") }
                FormNumberBox { value: win.provider.retry_backoff_ms === undefined ? 1000 : win.provider.retry_backoff_ms; to: 600000
                                 onCommitted: (v) => win.setProvider({ retry_backoff_ms: v }) }
                FormLabel { visible: type === 4; text: qsTr("Reconnect after (ms)") }
                RowLayout {
                    visible: type === 4
                    FormNumberBox { value: win.provider.reconnect_initial_ms || 1000; to: 600000
                                     onCommitted: (v) => win.setProvider({ reconnect_initial_ms: v }) }
                    FormLabel { text: qsTr("up to") }
                    FormNumberBox { value: win.provider.reconnect_max_ms || 30000; to: 3600000
                                     onCommitted: (v) => win.setProvider({ reconnect_max_ms: v }) }
                }
            }

            /* Connection */
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 6
                FluxButton { text: qsTr("Test connection"); compact: true
                             onClicked: { win.preview(); calls.call("data-connect", [win.source.id, true]); calls.call("data-refresh", [win.source.id]) } }
                FluxButton { text: qsTr("Connect"); compact: true; onClicked: calls.call("data-connect", [win.source.id, true]) }
                FluxButton { text: qsTr("Disconnect"); compact: true; onClicked: calls.call("data-connect", [win.source.id, false]) }
                FluxButton { iconName: "refresh"; text: qsTr("Refresh now"); compact: true; onClicked: calls.call("data-refresh", [win.source.id]) }
                Item { Layout.fillWidth: true }
                FormHint {
                    text: (win.view.stateName || "") + (win.view.error ? ": " + win.view.error : "")
                          + (win.view.lastUpdate ? " · " + qsTr("updated %1").arg(new Date(win.view.lastUpdate).toLocaleTimeString()) : "")
                    color: win.view.state === 3 ? Theme.warning : Theme.muted
                }
            }

            /* Fields */
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 10
                FormHeading { text: type === 6 ? qsTr("Values") : qsTr("Fields kept with the source") }
                Item { Layout.fillWidth: true }
                FormChoice { iconName: "database";
                    id: discovered
                    visible: type !== 6
                    Layout.preferredWidth: 260
                    readonly property var paths: (win.view.fields || []).filter(f => !f.authored).map(f => f.path)
                    model: [qsTr("Keep a value the source has…")].concat(paths)
                    onActivated: (i) => {
                        if (i === 0) return
                        const f = win.view.fields.find(x => x.path === paths[i - 1])
                        win.changeSource(s => s.fields.push({ path: f.path, name: f.name || f.path, type: f.type, has_default_value: false }))
                        currentIndex = 0
                    }
                }
                FluxButton {
                    iconName: "add"
                    text: qsTr("Add")
                    compact: true
                    onClicked: win.changeSource(s => {
                        let n = s.fields.length + 1
                        while (s.fields.some(f => f.path === "value" + n)) ++n
                        s.fields.push({ path: "value" + n, name: "value" + n, type: 0, has_default_value: false })
                        if (s.provider.type === 6) {
                            s.provider.manual_values = s.provider.manual_values || {}
                            s.provider.manual_values["value" + n] = { type: 0, text: "" }
                        }
                    })
                }
            }
            FormTableRow {
                Layout.fillWidth: true
                header: true
                cells: [qsTr("Path"), qsTr("Name"), qsTr("Type"), type === 6 ? qsTr("Value") : qsTr("Value when missing"), qsTr("Now")]
            }
            Repeater {
                model: win.source ? win.source.fields.length : 0
                delegate: FieldRow {}
            }

            /* Bindings */
            FormHeading { text: qsTr("Formats"); Layout.topMargin: 10 }
            FormHint {
                Layout.fillWidth: true
                text: qsTr("Each layer that shows a value: its format, its text when the value is missing, and replacements.")
            }
            Repeater {
                model: win.layers.length
                delegate: BindingEditor {}
            }
        }
    }

    /* "key<separator>value" lines for a map of text. */
    component MappingText: TextArea {
        id: mapping
        property var map: ({})
        property string separator: ": "
        property string placeholder
        signal edited(var map)
        implicitHeight: Math.max(56, contentHeight + 16)
        placeholderText: placeholder
        placeholderTextColor: Theme.disabled
        text: Object.keys(map).map(k => k + separator + map[k]).join("\n")
        color: Theme.text
        selectByMouse: true
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
        background: Rectangle { radius: 4; color: Theme.input; border.color: mapping.activeFocus ? Theme.accent : Theme.border }
        onEditingFinished: {
            const result = {}
            const cut = separator.trim()
            for (const line of text.split("\n")) {
                const at = line.indexOf(cut)
                if (at <= 0) continue
                result[line.slice(0, at).trim()] = line.slice(at + cut.length).trim()
            }
            if (JSON.stringify(result) !== JSON.stringify(map)) edited(result)
        }
    }

    /* One authored field: path, name, type and its value. */
    component FieldRow: RowLayout {
        id: fieldRow
        required property int index
        readonly property var field: win.source.fields[index]
        readonly property bool manual: win.provider.type === 6
        readonly property var value: manual ? ((win.provider.manual_values || {})[field.path] || null)
                                            : (field.has_default_value ? field.default_value : null)
        Layout.fillWidth: true
        spacing: 6
        FormField {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            text: fieldRow.field.path
            onEditingFinished: if (text.trim() !== "" && text !== fieldRow.field.path) {
                const from = fieldRow.field.path
                const to = text.trim()
                win.changeSource(s => {
                    s.fields[fieldRow.index].path = to
                    if (s.provider.manual_values && s.provider.manual_values[from] !== undefined) {
                        s.provider.manual_values[to] = s.provider.manual_values[from]
                        delete s.provider.manual_values[from]
                    }
                })
            }
        }
        FormField {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            text: fieldRow.field.name || ""
            onEditingFinished: if (text !== (fieldRow.field.name || "")) win.changeSource(s => s.fields[fieldRow.index].name = text, false)
        }
        FormChoice { iconName: "variable";
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            model: win.dataTypes
            currentIndex: fieldRow.field.type || 0
            onActivated: (i) => win.changeSource(s => {
                s.fields[fieldRow.index].type = i
                const v = fieldRow.manual ? (s.provider.manual_values || {})[fieldRow.field.path] : null
                if (v) s.provider.manual_values[fieldRow.field.path] = { type: i, text: v.text || "" }
            })
        }
        FormField {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            text: fieldRow.value ? (fieldRow.value.text || "") : ""
            placeholderText: fieldRow.manual ? "" : qsTr("(none)")
            onEditingFinished: {
                const before = fieldRow.value ? (fieldRow.value.text || "") : ""
                if (text === before) return
                const typed = { type: fieldRow.field.type || 0, text: text }
                win.changeSource(s => {
                    if (fieldRow.manual) {
                        s.provider.manual_values = s.provider.manual_values || {}
                        s.provider.manual_values[fieldRow.field.path] = typed
                    } else if (text === "") {
                        s.fields[fieldRow.index].has_default_value = false
                        delete s.fields[fieldRow.index].default_value
                    } else {
                        s.fields[fieldRow.index].has_default_value = true
                        s.fields[fieldRow.index].default_value = typed
                    }
                })
            }
        }
        FormLabel {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            color: Theme.accentText
            text: {
                const found = (win.view.fields || []).find(f => f.path === fieldRow.field.path)
                return found ? found.value : ""
            }
        }
        FluxButton {
            iconName: "remove"
            compact: true
            tone: "transparent"
            onClicked: win.changeSource(s => {
                if (s.provider.manual_values) delete s.provider.manual_values[fieldRow.field.path]
                s.fields.splice(fieldRow.index, 1)
            })
        }
    }

    /* A layer's binding: on/off, format, missing value and replacements. */
    component BindingEditor: Rectangle {
        id: editor
        required property int index
        readonly property var layerInfo: win.layers[index]
        readonly property var binding: layerInfo ? win.mainBinding(layerInfo) : null
        readonly property var format: binding ? (binding.formatter_config || {}) : ({})
        visible: binding !== null
        Layout.fillWidth: true
        implicitHeight: visible ? editorBody.implicitHeight + 20 : 0
        radius: 6
        color: Theme.raised
        border.color: Theme.border
        function setFormat(change) {
            win.changeBinding(index, b => { b.formatter = ""; b.formatter_config = Object.assign(b.formatter_config || {}, change) })
        }
        ColumnLayout {
            id: editorBody
            x: 10
            y: 10
            width: parent.width - 20
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                FluxIcon { name: editor.layerInfo.kind === "image" ? "photo" : "edit"; size: 14; color: Theme.accentText }
                FormLabel {
                    Layout.fillWidth: true
                    font.weight: Font.DemiBold
                    text: editor.binding ? qsTr("%1  ←  %2 › %3").arg(editor.layerInfo.name)
                                               .arg(win.sourceName(win.sourceById(editor.binding.source_id)) || qsTr("Removed source"))
                                               .arg(editor.binding.field_path) : ""
                }
                FormCheck {
                    text: qsTr("On")
                    checked: editor.binding ? editor.binding.enabled !== false : false
                    onToggled: win.changeBinding(editor.index, b => b.enabled = checked)
                }
                FluxButton { iconName: "remove"; compact: true; tone: "transparent"
                             onClicked: win.setBinding(editor.index, null) }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 6
                columnSpacing: 8
                rowSpacing: 6
                FormLabel { text: qsTr("Before") }
                FormField { Layout.fillWidth: true; text: editor.format.prefix || ""
                                onEditingFinished: if (text !== (editor.format.prefix || "")) editor.setFormat({ prefix: text }) }
                FormLabel { text: qsTr("After") }
                FormField { Layout.fillWidth: true; text: editor.format.suffix || ""
                                onEditingFinished: if (text !== (editor.format.suffix || "")) editor.setFormat({ suffix: text }) }
                FormLabel { text: qsTr("Letters") }
                FormChoice { icons: ["check", "arrow-up", "arrow-down", "text"];
                    Layout.fillWidth: true
                    model: [qsTr("As received"), "UPPERCASE", "lowercase", qsTr("Title Case")]
                    currentIndex: editor.format.text_case || 0
                    onActivated: (i) => editor.setFormat({ text_case: i })
                }
                FormCheck {
                    Layout.columnSpan: 2
                    text: qsTr("Number with decimals")
                    checked: !!editor.format.number_format_enabled
                    onToggled: editor.setFormat({ number_format_enabled: checked, decimal_places: checked ? Math.max(0, editor.format.decimal_places || 0) : -1 })
                }
                FormNumberBox {
                    enabled: !!editor.format.number_format_enabled
                    value: Math.max(0, editor.format.decimal_places === undefined ? 0 : editor.format.decimal_places)
                    to: 12
                    onCommitted: (v) => editor.setFormat({ decimal_places: v })
                }
                FormCheck {
                    enabled: !!editor.format.number_format_enabled
                    text: qsTr("Group thousands")
                    checked: !!editor.format.thousands_separator
                    onToggled: editor.setFormat({ thousands_separator: checked })
                }
                FormLabel { text: qsTr("Date/time") }
                FormField {
                    Layout.fillWidth: true
                    placeholderText: "%d/%m/%Y %H:%M"
                    text: editor.format.date_time_format || ""
                    onEditingFinished: if (text !== (editor.format.date_time_format || "")) editor.setFormat({ date_time_format: text })
                }
                FormLabel { text: qsTr("When empty") }
                FormChoice { icons: ["none", "text", "edit"];
                    Layout.fillWidth: true
                    model: [qsTr("Show nothing"), qsTr("Show the missing value"), qsTr("Show this text")]
                    currentIndex: editor.format.empty_value_mode || 0
                    onActivated: (i) => editor.setFormat({ empty_value_mode: i })
                }
                FormField {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    enabled: editor.format.empty_value_mode === 2
                    text: editor.format.empty_replacement || ""
                    onEditingFinished: if (text !== (editor.format.empty_replacement || "")) editor.setFormat({ empty_replacement: text })
                }
                FormLabel { text: qsTr("Missing value") }
                FormField {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    placeholderText: qsTr("Shown when the source has no value")
                    text: editor.binding && editor.binding.has_fallback_value && editor.binding.fallback_value
                          ? (editor.binding.fallback_value.text || "") : ""
                    onEditingFinished: {
                        const t = text
                        win.changeBinding(editor.index, b => {
                            b.has_fallback_value = t !== ""
                            if (t === "") delete b.fallback_value
                            else b.fallback_value = { type: 0, text: t }
                        })
                    }
                }
            }
            FormLabel { text: qsTr("Replace (one per line: “match => replacement”)") }
            TextArea {
                id: replacements
                Layout.fillWidth: true
                implicitHeight: Math.max(48, contentHeight + 14)
                color: Theme.text
                selectByMouse: true
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                placeholderText: "FT => Full time"
                placeholderTextColor: Theme.disabled
                text: (editor.format.conditional_replacements || []).map(r => r.match + " => " + r.replacement).join("\n")
                background: Rectangle { radius: 4; color: Theme.input; border.color: replacements.activeFocus ? Theme.accent : Theme.border }
                onEditingFinished: {
                    const rules = []
                    for (const line of text.split("\n")) {
                        const at = line.indexOf("=>")
                        if (at <= 0) continue
                        rules.push({ match: line.slice(0, at).trim(), replacement: line.slice(at + 2).trim(), case_sensitive: true })
                    }
                    if (JSON.stringify(rules) !== JSON.stringify(editor.format.conditional_replacements || []))
                        editor.setFormat({ conditional_replacements: rules })
                }
            }
        }
    }
}
