import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A title's cue rows made from a table of a data source, as the Flux Motion
 * table mapping window sets it up: which table, how its rows become cue rows
 * (replaced, appended or kept in step by a row id), and which column each
 * live text value shows, with a preview of the rows it would make. */
FluxWindow {
    id: win
    property string titleId
    property string titleName
    property var sources: []
    property var exposed: []
    property var mappings: []
    property var presets: []
    property var mapping: null
    property var result: ({})
    property string message: ""

    title: qsTr("Table mapping · %1").arg(titleName)
    width: 900
    height: 680
    minimumWidth: 700
    minimumHeight: 480

    GraphicsCalls { id: calls }

    function clone(v) { return JSON.parse(JSON.stringify(v)) }
    function edit(id) {
        titleId = id
        message = ""
        mapping = null
        result = ({})
        calls.call("data-load", [id], (ok, r) => {
            if (!ok) { message = r; return }
            titleName = r.title
            sources = r.sources || []
            exposed = r.exposed || []
            presets = r.presets || []
            mappings = r.mappings || []
            choose(mappings.length > 0 ? 0 : -1)
        })
        open()
    }
    function blank() {
        return { enabled: true, id: "", source_id: sources.length ? sources[0].id : "", table_path: "",
                 update_mode: 2, row_id_field: "", start_row: 0, maximum_rows: 0,
                 ignore_empty_rows: true, preserve_manual_rows: true, columns: [] }
    }
    function choose(index) {
        mapping = index >= 0 ? clone(mappings[index]) : blank()
        refresh()
    }
    function change(apply) {
        const m = clone(mapping)
        apply(m)
        mapping = m
        refresh()
    }
    function column(layerId) {
        for (const c of mapping.columns)
            if (c.layer_id === layerId) return c
        return null
    }
    function setColumn(layerId, field, preset) {
        change(m => {
            const existing = m.columns.find(c => c.layer_id === layerId)
            if (field === "") {
                m.columns = m.columns.filter(c => c.layer_id !== layerId)
                return
            }
            const binding = existing ? existing.binding : { enabled: true, property_path: "text.content", source_id: m.source_id,
                                                             formatter: "", has_fallback_value: false,
                                                             formatter_config: clone(presets.length ? presets[0].formatter_config : {}) }
            binding.field_path = field
            binding.source_id = m.source_id
            if (preset !== undefined && preset >= 0) {
                binding.formatter = ""
                binding.formatter_config = clone(presets[preset].formatter_config)
            }
            if (existing) existing.binding = binding
            else m.columns.push({ layer_id: layerId, binding: binding })
        })
    }
    function canonical(v) {
        if (Array.isArray(v)) return "[" + v.map(canonical).join(",") + "]"
        if (v && typeof v === "object")
            return "{" + Object.keys(v).sort().map(k => JSON.stringify(k) + ":" + canonical(v[k])).join(",") + "}"
        return JSON.stringify(v)
    }
    function presetIndex(b) {
        const mine = canonical(b.formatter_config || {})
        for (let i = 0; i < presets.length; ++i)
            if (canonical(presets[i].formatter_config) === mine) return i
        return -1
    }
    property bool refreshing: false
    function refresh() {
        if (!mapping || refreshing) return
        refreshing = true
        calls.call("mapping-preview", [mapping], (ok, r) => {
            refreshing = false
            if (!ok) { message = r; return }
            result = r
            /* A new mapping takes the first table of its source. */
            if (mapping.table_path === "" && (r.tables || []).length > 0)
                change(m => m.table_path = r.tables[0].path)
        })
    }
    Timer { interval: 1000; repeat: true; running: win.visible && win.mapping !== null; onTriggered: win.refresh() }

    function save() {
        calls.call("mapping-set", [titleId, mapping], (ok, r) => {
            if (!ok) { message = r; return }
            close()
        })
    }
    function remove() {
        calls.call("mapping-remove", [titleId, mapping.id], (ok, r) => {
            if (!ok) { message = r; return }
            close()
        })
    }

    readonly property var columnNames: result.columns || []

    windowContent: ColumnLayout {
        spacing: 0
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: body.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: body
                x: 16
                y: 12
                width: parent.width - 32
                spacing: 8
                visible: win.mapping !== null

                RowLayout {
                    visible: win.mappings.length > 0
                    Layout.fillWidth: true
                    FormLabel { text: qsTr("Mapping") }
                    FormChoice { iconName: "table";
                        Layout.fillWidth: true
                        model: win.mappings.map(m => {
                            const s = win.sources.find(x => x.id === m.source_id)
                            return (s ? s.name : qsTr("Removed source")) + " › " + (m.table_path || qsTr("rows"))
                        }).concat([qsTr("New mapping")])
                        currentIndex: !win.mapping || win.mapping.id === "" ? win.mappings.length
                                      : Math.max(0, win.mappings.findIndex(m => m.id === win.mapping.id))
                        onActivated: (i) => win.choose(i < win.mappings.length ? i : -1)
                    }
                }
                FormHint {
                    visible: win.sources.length === 0
                    Layout.fillWidth: true
                    text: qsTr("There are no data sources yet: add one in Data sources first.")
                    color: Theme.warning
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: 10
                    rowSpacing: 6
                    FormLabel { text: qsTr("Source") }
                    FormChoice { iconName: "database";
                        Layout.fillWidth: true
                        model: win.sources.map(s => s.name)
                        currentIndex: win.mapping ? Math.max(0, win.sources.findIndex(s => s.id === win.mapping.source_id)) : 0
                        onActivated: (i) => win.change(m => {
                            m.source_id = win.sources[i].id
                            m.table_path = ""
                            m.columns = []
                        })
                    }
                    FormLabel { text: qsTr("Table") }
                    FormChoice { iconName: "table";
                        Layout.fillWidth: true
                        readonly property var tables: win.result.tables || []
                        model: tables.map(t => qsTr("%1 (%2 rows × %3 columns)").arg(t.path || qsTr("rows")).arg(t.rows).arg(t.columns.length))
                        currentIndex: win.mapping ? Math.max(0, tables.findIndex(t => t.path === win.mapping.table_path)) : 0
                        onActivated: (i) => win.change(m => m.table_path = tables[i].path)
                    }
                    FormLabel { text: qsTr("Rows") }
                    FormChoice { icons: ["restart", "add", "link"];
                        Layout.fillWidth: true
                        model: [qsTr("Replace the cue rows"), qsTr("Add to the cue rows"), qsTr("Keep the cue rows in step")]
                        currentIndex: win.mapping ? win.mapping.update_mode : 2
                        onActivated: (i) => win.change(m => m.update_mode = i)
                    }
                    FormLabel { text: qsTr("Row identity") }
                    FormChoice { iconName: "table";
                        Layout.fillWidth: true
                        model: [qsTr("The source's row number")].concat(win.columnNames)
                        currentIndex: win.mapping && win.mapping.row_id_field !== ""
                                      ? win.columnNames.indexOf(win.mapping.row_id_field) + 1 : 0
                        onActivated: (i) => win.change(m => m.row_id_field = i === 0 ? "" : win.columnNames[i - 1])
                    }
                    FormLabel { text: qsTr("First row") }
                    FormNumberBox {
                        value: win.mapping ? win.mapping.start_row + 1 : 1
                        from: 1
                        to: 1000000
                        onCommitted: (v) => win.change(m => m.start_row = v - 1)
                    }
                    FormLabel { text: qsTr("Most rows (0: all)") }
                    FormNumberBox {
                        value: win.mapping ? win.mapping.maximum_rows : 0
                        to: 1000000
                        onCommitted: (v) => win.change(m => m.maximum_rows = v)
                    }
                    FormCheck {
                        Layout.columnSpan: 2
                        text: qsTr("Leave out empty rows")
                        checked: win.mapping ? win.mapping.ignore_empty_rows : true
                        onToggled: win.change(m => m.ignore_empty_rows = checked)
                    }
                    FormCheck {
                        Layout.columnSpan: 2
                        enabled: win.mapping && win.mapping.update_mode === 2
                        text: qsTr("Keep rows typed by hand")
                        checked: win.mapping ? win.mapping.preserve_manual_rows : true
                        onToggled: win.change(m => m.preserve_manual_rows = checked)
                    }
                }

                FormHeading { text: qsTr("Live text values"); Layout.topMargin: 8 }
                FormTableRow {
                    Layout.fillWidth: true
                    header: true
                    cells: [qsTr("Value"), qsTr("Column"), qsTr("Format")]
                }
                Repeater {
                    model: win.exposed.length
                    delegate: RowLayout {
                        id: columnRow
                        required property int index
                        readonly property var layerInfo: win.exposed[index]
                        readonly property var current: win.mapping ? win.column(layerInfo.id) : null
                        Layout.fillWidth: true
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            FluxIcon { name: columnRow.layerInfo.kind === "image" ? "photo" : "edit"; size: 14; color: Theme.muted }
                            FormLabel { Layout.fillWidth: true; text: columnRow.layerInfo.name }
                        }
                        FormChoice { iconName: "table";
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            model: [qsTr("Nothing (typed by hand)")].concat(win.columnNames)
                            currentIndex: columnRow.current ? win.columnNames.indexOf(columnRow.current.binding.field_path) + 1 : 0
                            onActivated: (i) => win.setColumn(columnRow.layerInfo.id, i === 0 ? "" : win.columnNames[i - 1])
                        }
                        FormChoice { iconName: "filter";
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            enabled: columnRow.current !== null
                            readonly property int preset: columnRow.current ? win.presetIndex(columnRow.current.binding) : 0
                            model: win.presets.map(p => p.label).concat(preset < 0 ? [qsTr("Custom")] : [])
                            currentIndex: preset < 0 ? win.presets.length : preset
                            onActivated: (i) => { if (i < win.presets.length)
                                                      win.setColumn(columnRow.layerInfo.id, columnRow.current.binding.field_path, i) }
                        }
                    }
                }
                FormHint {
                    visible: win.exposed.length === 0
                    Layout.fillWidth: true
                    text: qsTr("The title has no live text values: expose text in the Graphics editor first.")
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    FormHeading { text: qsTr("Preview") }
                    Item { Layout.fillWidth: true }
                    FormHint {
                        text: win.result.total !== undefined
                              ? qsTr("%1 rows available; previewing %2. Source: %3").arg(win.result.available)
                                    .arg((win.result.rows || []).length).arg(win.result.stateName || "")
                              : ""
                    }
                }
                FormTableRow {
                    Layout.fillWidth: true
                    header: true
                    cells: win.mapping ? win.mapping.columns.map(c => {
                        const l = win.exposed.find(x => x.id === c.layer_id)
                        return l ? l.name : c.layer_id
                    }) : []
                }
                Repeater {
                    model: (win.result.rows || []).length
                    delegate: FormTableRow {
                        required property int index
                        rowIndex: index
                        Layout.fillWidth: true
                        cells: win.result.rows[index]
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 8
            FluxButton {
                visible: win.mapping !== null && win.mapping.id !== ""
                iconName: "remove"
                text: qsTr("Remove the mapping")
                onClicked: win.remove()
            }
            Text {
                Layout.fillWidth: true
                text: win.message
                color: Theme.warning
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton { text: qsTr("Cancel"); onClicked: win.close() }
            FluxButton {
                text: qsTr("Save")
                tone: Theme.accent
                enabled: win.mapping !== null && win.mapping.source_id !== "" && win.mapping.table_path !== ""
                onClicked: win.save()
            }
        }
    }
}
