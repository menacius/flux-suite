import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* The values of the filter selected in a FilterList. */
ColumnLayout {
    id: form
    property var pane: null

    FileDialog {
        id: lutDialog
        /* A custom shader's file has its own title and filter. */
        property var wanted: null
        title: wanted && wanted.dialogTitle ? wanted.dialogTitle : qsTr("Choose a LUT")
        nameFilters: [wanted && wanted.nameFilter ? wanted.nameFilter : qsTr("Cube LUTs (*.cube)")]
        onAccepted: form.pane.setField(form.pane.current, "file", decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    FluxColorPopup { id: colorPopup }

    visible: form.pane !== null && form.pane.selected !== null
    Layout.fillWidth: true
    spacing: 6
    RowLayout {
        Layout.fillWidth: true
        Text {
            text: qsTr("Name")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            Layout.preferredWidth: 150
        }
        TextField {
            id: nameField
            Layout.fillWidth: true
            implicitHeight: 26
            text: form.pane && form.pane.selected ? form.pane.selected.name : ""
            color: Theme.text
            selectByMouse: true
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            leftPadding: 8
            background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: nameField.activeFocus ? Theme.accent : Theme.border }
            onEditingFinished: if (form.pane.selected && text !== form.pane.selected.name) form.pane.setField(form.pane.current, "name", text)
        }
    }
    Text {
        visible: form.pane !== null && form.pane.selectedKind !== null && form.pane.selectedKind.params.length === 0
        text: qsTr("This filter has no settings.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
    Repeater {
        model: form.pane ? form.pane.params : []
        delegate: RowLayout {
            id: paramRow
            required property var modelData
            /* Some settings belong to one choice of another (whenKey). */
            visible: {
                const key = modelData.whenKey
                if (!key)
                    return true
                const chosen = form.pane.selected && form.pane.selected.values ? form.pane.selected.values[key] : undefined
                const master = form.pane.params.find(p => p.key === key)
                const value = chosen !== undefined ? Number(chosen) : master ? master.value : 0
                return modelData.whenValues.indexOf(value) >= 0
            }
            readonly property var stored: form.pane.selected && form.pane.selected.values ? form.pane.selected.values[modelData.key] : undefined
            readonly property real current: stored !== undefined ? Number(stored) : modelData.value
            readonly property var storedHigh: modelData.keyHigh && form.pane.selected && form.pane.selected.values ? form.pane.selected.values[modelData.keyHigh] : undefined
            readonly property real currentHigh: storedHigh !== undefined ? Number(storedHigh) : (modelData.valueHigh !== undefined ? modelData.valueHigh : modelData.max)
            readonly property int decimals: modelData.step >= 1 ? 0 : modelData.step >= 0.1 ? 1 : 2
            Layout.fillWidth: true
            spacing: 8
            Text {
                readonly property bool heading: paramRow.modelData.type === "heading"
                text: paramRow.modelData.label
                color: heading ? Theme.text : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: heading ? Font.DemiBold : Font.Normal
                Layout.preferredWidth: 150
                Layout.fillWidth: heading
                Layout.topMargin: heading ? 8 : 0
                elide: Text.ElideRight
            }
            /* toggle: 0 or 1 */
            FluxSwitch {
                visible: paramRow.modelData.type === "toggle"
                Layout.fillWidth: true
                checked: paramRow.current !== 0
                onToggled: (on) => form.pane.setValue(paramRow.modelData.key, on ? 1 : 0)
            }
            /* number: a slider and its value */
            FluxSlider {
                id: slider
                visible: paramRow.modelData.type === "number"
                Layout.fillWidth: true
                from: paramRow.modelData.min
                to: paramRow.modelData.max
                stepSize: paramRow.modelData.step
                value: paramRow.current
                /* Dragged: live, until the release stores it. The keys move it
                 * without a press: stored at once. */
                property bool dragged: false
                function send(live) {
                    dragged = live
                    form.pane.setValue(paramRow.modelData.key, Number(value.toFixed(paramRow.decimals)), live)
                }
                onMoved: send(pressed)
                onPressedChanged: if (!pressed && dragged) send(false)
                /* Double-click: the default. */
                TapHandler { onDoubleTapped: form.pane.setValue(paramRow.modelData.key, paramRow.modelData.value) }
            }
            TextField {
                id: valueField
                visible: paramRow.modelData.type === "number"
                Layout.preferredWidth: 78
                implicitHeight: 26
                text: paramRow.current.toFixed(paramRow.decimals) + (paramRow.modelData.unit ? " " + paramRow.modelData.unit : "")
                color: Theme.text
                selectByMouse: true
                horizontalAlignment: Text.AlignRight
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                rightPadding: 6
                background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: valueField.activeFocus ? Theme.accent : Theme.border }
                onEditingFinished: {
                    const v = parseFloat(text)
                    if (!isNaN(v))
                        form.pane.setValue(paramRow.modelData.key, Math.max(paramRow.modelData.min, Math.min(paramRow.modelData.max, v)))
                }
            }
            /* range: one slider with a handle for each end, and the two values */
            FluxRangeSlider {
                id: range
                visible: paramRow.modelData.type === "range"
                Layout.fillWidth: true
                from: paramRow.modelData.min
                to: paramRow.modelData.max
                stepSize: paramRow.modelData.step
                first.value: paramRow.current
                second.value: paramRow.currentHigh
                property bool dragged: false
                function commit(live) {
                    dragged = live
                    form.pane.setRange(paramRow.modelData.key, Number(first.value.toFixed(paramRow.decimals)),
                                       paramRow.modelData.keyHigh, Number(second.value.toFixed(paramRow.decimals)), live)
                }
                first.onMoved: commit(first.pressed || second.pressed)
                second.onMoved: commit(first.pressed || second.pressed)
                first.onPressedChanged: if (!first.pressed && dragged) commit(false)
                second.onPressedChanged: if (!second.pressed && dragged) commit(false)
                /* Double-click: the defaults. */
                TapHandler {
                    onDoubleTapped: form.pane.setRange(paramRow.modelData.key, paramRow.modelData.value,
                                                       paramRow.modelData.keyHigh, paramRow.modelData.valueHigh)
                }
            }
            Repeater {
                model: paramRow.modelData.type === "range" ? 2 : 0
                delegate: TextField {
                    id: rangeField
                    required property int index
                    readonly property real shown: index === 0 ? paramRow.current : paramRow.currentHigh
                    Layout.preferredWidth: 46
                    implicitHeight: 26
                    text: shown.toFixed(paramRow.decimals)
                    color: Theme.text
                    selectByMouse: true
                    horizontalAlignment: Text.AlignRight
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize
                    rightPadding: 6
                    background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: rangeField.activeFocus ? Theme.accent : Theme.border }
                    onEditingFinished: {
                        const v = parseFloat(text)
                        if (isNaN(v))
                            return
                        const m = paramRow.modelData
                        const low = index === 0 ? Math.max(m.min, Math.min(paramRow.currentHigh, v)) : paramRow.current
                        const high = index === 1 ? Math.min(m.max, Math.max(paramRow.current, v)) : paramRow.currentHigh
                        form.pane.setRange(m.key, low, m.keyHigh, high)
                    }
                }
            }
            /* choice: the value is the index of the option */
            FormChoice {
                visible: paramRow.modelData.type === "choice"
                Layout.fillWidth: true
                iconName: "eye"
                model: paramRow.modelData.options || []
                /* optionValues: what each option stores, when not its place. */
                readonly property var values: paramRow.modelData.optionValues
                currentIndex: Math.max(0, Math.min(values ? values.indexOf(Math.round(paramRow.current)) : Math.round(paramRow.current),
                                                   (paramRow.modelData.options || []).length - 1))
                onActivated: (i) => form.pane.setValue(paramRow.modelData.key, values ? values[i] : i)
            }
            /* vsteditor: the VST3 plugin's own window */
            FluxButton {
                visible: paramRow.modelData.type === "vsteditor"
                property bool failed: false
                text: failed ? qsTr("The plugin has no window or did not start") : qsTr("Open the plugin's window…")
                compact: true
                onClicked: failed = !OutputController.openVstEditor(form.pane.target,
                        form.pane.selected.values["_uid"], form.pane.selected.name)
            }
            /* sidechain: another source's sound drives the filter; stored by its number */
            FormChoice {
                visible: paramRow.modelData.type === "sidechain"
                Layout.fillWidth: true
                iconName: "volume"
                readonly property var others: {
                    if (paramRow.modelData.type !== "sidechain")
                        return []
                    const own = String(form.pane.target).split(":")[1]
                    return OutputController.channels.filter(c => String(c.id) !== own)
                }
                readonly property int found: others.findIndex(c => Number(c.id) === paramRow.current)
                model: [qsTr("None: its own sound")].concat(others.map(c => c.name),
                        paramRow.current > 0 && found < 0 ? [qsTr("(a source that is gone)")] : [])
                currentIndex: paramRow.current <= 0 ? 0 : found >= 0 ? found + 1 : others.length + 1
                onActivated: (i) => {
                    if (i <= others.length)
                        form.pane.setValue(paramRow.modelData.key, i === 0 ? 0 : Number(others[i - 1].id))
                }
            }
            /* color: a swatch and a picker */
            Rectangle {
                visible: paramRow.modelData.type === "color"
                width: 26; height: 26; radius: Theme.r(4)
                color: form.pane.hex(paramRow.current)
                border.color: Theme.borderStrong
            }
            Text {
                visible: paramRow.modelData.type === "color"
                Layout.fillWidth: true
                text: form.pane.hex(paramRow.current)
                color: Theme.text
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton {
                id: chooseColor
                visible: paramRow.modelData.type === "color"
                text: qsTr("Choose…")
                compact: true
                onClicked: {
                    const key = paramRow.modelData.key
                    colorPopup.choose(chooseColor, form.pane.hex(paramRow.current),
                                      (c) => form.pane.setValue(key, (Math.round(c.r * 255) << 16) | (Math.round(c.g * 255) << 8) | Math.round(c.b * 255)),
                                      false, paramRow.modelData.label)
                }
            }
            /* file: the LUT */
            Text {
                visible: paramRow.modelData.type === "file"
                Layout.fillWidth: true
                text: form.pane.selected && form.pane.selected.file ? form.pane.selected.file.replace(/\//g, "\\") : qsTr("No file")
                color: form.pane.selected && form.pane.selected.file ? Theme.text : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideMiddle
            }
            FluxButton {
                visible: paramRow.modelData.type === "file"
                text: qsTr("Choose…")
                compact: true
                onClicked: {
                    lutDialog.wanted = paramRow.modelData
                    lutDialog.open()
                }
            }
        }
    }
    /* What the compiler says about a custom shader's file. */
    Text {
        id: shaderProblem
        readonly property string file: form.pane && form.pane.selected && form.pane.selected.kind === "custom_shader"
                                       ? form.pane.selected.file || "" : ""
        visible: text !== ""
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: "#ff7a7a"
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
        onFileChanged: text = ""
        Timer {
            interval: 500
            repeat: true
            running: shaderProblem.file !== "" && form.Window.window !== null && form.Window.window.visible
            onTriggered: shaderProblem.text = EngineController.shaderError(shaderProblem.file)
        }
    }
}
