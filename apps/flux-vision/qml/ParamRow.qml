import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* A value of the chosen clip or transition: its control, as its kind asks,
 * and its keyframes. The Editor's form says what rows there are. */
ColumnLayout {
    id: row
    property var param: ({})
    property var values: ({})
    property var keyed: ({})
    /* Another place for the values than the chosen clip (a track's effect). */
    property var store: null
    signal fileRequested(var param)
    signal colorRequested(Item anchor, string value, string title, var done)

    readonly property string type: param.type || ""
    readonly property var stored: values[param.key]
    readonly property real number: stored !== undefined && stored !== "" ? Number(stored) : param.value || 0
    readonly property real numberHigh: param.keyHigh ? (values[param.keyHigh] !== undefined ? Number(values[param.keyHigh]) : param.valueHigh) : 0
    readonly property string words: stored !== undefined ? String(stored) : param.text || ""
    readonly property int decimals: param.step >= 1 ? 0 : param.step >= 0.1 ? 1 : 2
    readonly property int animated: keyed[param.key] || 0
    readonly property bool wide: type === "text" || type === "heading"

    visible: {
        if (!param.whenKey) return true
        const master = values[param.whenKey]
        return master === undefined || (param.whenValues || []).indexOf(Number(master)) >= 0
    }
    Layout.fillWidth: true
    spacing: 2

    function set(value, live) { if (store) store.set(param.key, value, !!live); else Editor.setValue(param.key, value, !!live) }
    function setBoth(low, high, live) {
        if (store) { store.set(param.key, low, live); store.set(param.keyHigh, high, live) }
        else Editor.setPair(param.key, low, param.keyHigh, high, !!live)
    }
    function hex(v) { return "#" + ("000000" + Math.round(v).toString(16)).slice(-6) }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        IconToggle {
            visible: !!row.param.keyable && !row.store
            name: "stopwatch"
            size: 14
            on: row.animated > 0
            onClicked: Editor.animate(row.param.key, row.animated === 0)
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: row.animated > 0 ? qsTr("Remove its keyframes") : qsTr("Change over time, with keyframes")
        }
        Item { visible: !row.param.keyable && !row.store && !row.wide && row.type !== "vsteditor"; implicitWidth: 20; implicitHeight: 1 }
        VisionLabel {
            visible: row.type !== "vsteditor"
            text: row.param.label || ""
            color: row.type === "heading" ? Theme.text : Theme.muted
            font.weight: row.type === "heading" ? Font.DemiBold : Font.Normal
            Layout.preferredWidth: 112
            Layout.fillWidth: row.wide
            Layout.topMargin: row.type === "heading" ? 6 : 0
            TapHandler { onDoubleTapped: if (row.type !== "heading") Editor.resetValue(row.param.key) }
        }

        /* The plugin's own window: all its settings are there. */
        FluxButton {
            visible: row.type === "vsteditor"
            property bool failed: false
            Layout.fillWidth: true
            compact: true
            iconName: "settings"
            text: failed ? qsTr("The plugin has no window or did not start") : qsTr("Open the plugin's window")
            onClicked: failed = !Editor.openPlugin(row.store ? row.store.effect : row.param.effect)
        }
        FluxSlider {
            id: slider
            visible: row.type === "number"
            Layout.fillWidth: true
            Layout.minimumWidth: 30
            from: row.param.min !== undefined ? row.param.min : 0
            to: row.param.max !== undefined ? row.param.max : 1
            stepSize: row.param.step || 0
            value: row.number
            property bool dragged: false
            function send(live) { dragged = live; row.set(Number(value.toFixed(row.decimals)), live) }
            onMoved: send(pressed)
            onPressedChanged: if (!pressed && dragged) send(false)
            TapHandler { onDoubleTapped: row.store ? row.set(row.param.value) : Editor.resetValue(row.param.key) }
        }
        FormField {
            id: field
            visible: row.type === "number"
            Layout.preferredWidth: 72
            implicitHeight: 24
            horizontalAlignment: Text.AlignRight
            rightPadding: 6
            font.family: Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
            text: row.number.toFixed(row.decimals) + (row.param.unit ? " " + row.param.unit : "")
            onEditingFinished: {
                const v = parseFloat(text.replace(",", "."))
                if (!isNaN(v) && v !== Number(row.number.toFixed(row.decimals)))
                    row.set(Math.max(slider.from, Math.min(slider.to, v)))
                text = Qt.binding(() => row.number.toFixed(row.decimals) + (row.param.unit ? " " + row.param.unit : ""))
            }
            WheelHandler {
                enabled: field.activeFocus
                onWheel: (event) => row.set(Math.max(slider.from, Math.min(slider.to, row.number + (event.angleDelta.y > 0 ? 1 : -1) * (row.param.step || 1) * (event.modifiers & Qt.ShiftModifier ? 10 : 1))))
            }
        }
        FluxRangeSlider {
            id: range
            visible: row.type === "range"
            Layout.fillWidth: true
            from: row.param.min || 0
            to: row.param.max !== undefined ? row.param.max : 1
            stepSize: row.param.step || 0
            first.value: row.number
            second.value: row.numberHigh
            property bool dragged: false
            function commit(live) { dragged = live; row.setBoth(Number(first.value.toFixed(row.decimals)), Number(second.value.toFixed(row.decimals)), live) }
            first.onMoved: commit(first.pressed || second.pressed)
            second.onMoved: commit(first.pressed || second.pressed)
            first.onPressedChanged: if (!first.pressed && dragged) commit(false)
            second.onPressedChanged: if (!second.pressed && dragged) commit(false)
        }
        VisionLabel { visible: row.type === "range"; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; text: row.number.toFixed(row.decimals) + " – " + row.numberHigh.toFixed(row.decimals) }

        FormCheck {
            visible: row.type === "toggle" || row.type === "flag"
            Layout.fillWidth: true
            implicitHeight: 24
            checked: row.type === "flag" ? row.words === "1" : row.number !== 0
            onClicked: {
                const on = checked
                checked = Qt.binding(() => row.type === "flag" ? row.words === "1" : row.number !== 0)
                row.set(row.type === "flag" ? (on ? "1" : "0") : (on ? 1 : 0))
            }
        }
        FormChoice {
            visible: row.type === "choice"
            Layout.fillWidth: true
            iconName: "settings"
            model: row.type === "choice" ? row.param.options || [] : []
            readonly property var ids: row.param.optionValues
            currentIndex: Math.max(0, ids ? ids.indexOf(Math.round(row.number)) : Math.min(Math.round(row.number), count - 1))
            onActivated: (i) => {
                currentIndex = Qt.binding(() => Math.max(0, ids ? ids.indexOf(Math.round(row.number)) : Math.min(Math.round(row.number), count - 1)))
                row.set(ids ? ids[i] : i)
            }
        }
        SettingChoice {
            visible: row.type === "pick" || row.type === "track"
            Layout.fillWidth: true
            iconName: row.type === "track" || String(row.param.key).startsWith("s:place") ? "stack-2" : String(row.param.key).endsWith("camera") || row.param.key === "c:angle" ? "camera" : "settings"
            options: visible || row.type === "pick" || row.type === "track" ? row.param.options || [] : []
            value: row.type === "track" ? String(Math.round(row.number)) : row.words
            onChosen: (id) => row.set(row.type === "track" ? Number(id) : id)
        }
        /* Made only for it: a list of all the fonts is not light. */
        Loader {
            active: row.type === "font"
            visible: active
            Layout.fillWidth: true
            sourceComponent: FormChoice {
                iconName: "source-title"
                model: Editor.fonts()
                currentIndex: model.indexOf(row.words)
                onActivated: (i) => { const name = model[i]; currentIndex = Qt.binding(() => model.indexOf(row.words)); row.set(name) }
            }
        }
        Rectangle {
            id: swatch
            visible: row.type === "color" || row.type === "hex"
            implicitWidth: 44; implicitHeight: 22; radius: Theme.r(4)
            color: row.type === "color" ? row.hex(row.number) : row.type === "hex" ? row.words || "#000000" : "transparent"
            border.color: Theme.borderStrong
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler {
                onTapped: row.colorRequested(swatch, String(swatch.color), row.param.label, c => row.type === "hex" ? row.set(String(c), true)
                    : row.set((Math.round(c.r * 255) << 16) | (Math.round(c.g * 255) << 8) | Math.round(c.b * 255), true))
            }
        }
        VisionLabel { visible: swatch.visible; Layout.fillWidth: true; text: String(swatch.color).toUpperCase(); font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; color: Theme.muted }
        VisionLabel {
            visible: row.type === "file" || row.type === "image"
            Layout.fillWidth: true
            elide: Text.ElideMiddle
            font.pixelSize: Theme.smallFontSize
            color: row.words ? Theme.text : Theme.muted
            text: row.words ? row.words.replace(/^.*[\\\/]/, "") : row.type === "image" ? qsTr("As in the graphic") : qsTr("No file")
        }
        FluxButton { visible: row.type === "file" || row.type === "image"; compact: true; text: qsTr("Choose…"); onClicked: row.fileRequested(row.param) }

        Row {
            visible: row.animated > 0
            spacing: 0
            IconToggle { name: "previous"; size: 11; onClicked: Editor.goKey(row.param.key, -1) }
            IconToggle {
                name: row.animated === 2 ? "remove" : "add"
                size: 12
                onClicked: Editor.toggleKey(row.param.key)
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: row.animated === 2 ? qsTr("Remove the keyframe here") : qsTr("Keyframe here")
            }
            IconToggle { name: "next"; size: 11; onClicked: Editor.goKey(row.param.key, 1) }
        }
    }
    /* What a graphic says; Enter makes a new line, leaving it keeps it. */
    Loader {
        active: row.type === "text"
        visible: active
        Layout.fillWidth: true
        sourceComponent: TextArea {
            id: words
            text: row.words
            wrapMode: TextArea.Wrap
            color: Theme.text
            selectedTextColor: Theme.bright
            selectionColor: Theme.selection
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            selectByMouse: true
            leftPadding: 8
            background: Rectangle { radius: Theme.r(4); color: Theme.input; border.color: words.activeFocus ? Theme.accent : Theme.border }
            Timer { id: typed; interval: 400; onTriggered: if (words.text !== row.words) row.set(words.text, true) }
            onTextChanged: if (activeFocus) typed.restart()
            onActiveFocusChanged: if (!activeFocus) {
                typed.stop()
                if (text !== row.words) row.set(text)
                text = Qt.binding(() => row.words)
            }
            Keys.onEscapePressed: focus = false
        }
    }
    Loader {
        active: row.animated > 0
        visible: active
        Layout.fillWidth: true
        Layout.leftMargin: 26
        sourceComponent: KeyStrip { key: row.param.key }
    }
}
