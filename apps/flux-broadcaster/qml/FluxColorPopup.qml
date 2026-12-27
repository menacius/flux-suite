import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The colour selector of Flux Motion (fxm_edit_color_popup) in the
 * Broadcaster's theme: the picker, recent colours and the Open Color library.
 * Every edit is applied at once through edited(); Escape cancels and brings
 * back the colour it opened with; clicking elsewhere keeps the colour.
 *
 *   popup.choose(anchorItem, "#ff8800", (c) => apply(c))
 */
Popup {
    id: popup
    property bool showAlpha: false
    property string title
    property var apply: null
    property color initial: "white"
    property bool cancelled: false
    property bool changedOnce: false

    width: 336
    padding: 8
    margins: 8 /* stays inside the window */
    modal: false
    focus: true
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnPressOutsideParent

    background: Rectangle { color: Theme.raised; radius: Theme.radius; border.color: Theme.borderStrong }

    function choose(anchor, value, callback, alpha, heading) {
        apply = callback
        showAlpha = !!alpha
        title = heading || ""
        initial = Qt.color(value || "white")
        cancelled = false
        changedOnce = false
        picker.original = initial
        picker.setColor(initial)
        parent = anchor
        open()
        place()
        contentItem.forceActiveFocus()
    }
    /* Beside the anchor, kept inside the window, with the height it has. */
    function place() {
        const anchor = parent
        const root = anchor ? anchor.Window.contentItem : null
        if (!root)
            return
        const at = anchor.mapToItem(root, 0, 0)
        let px = at.x - width - 12
        if (px < 8)
            px = at.x + anchor.width + 12
        if (px + width > root.width - 8)
            px = Math.max(8, root.width - width - 8)
        const py = Math.max(8, Math.min(root.height - height - 8, at.y - height / 3))
        x = px - at.x
        y = py - at.y
    }
    onHeightChanged: if (opened) place()

    function report(c) {
        changedOnce = true
        if (apply)
            apply(c)
    }

    /* Recent colours: settings.json, colorRecent. */
    readonly property var recent: AppSettings.values.colorRecent || []
    /* Esc cancels this, not the window it is in. */
    property var heldWindow: null
    onOpened: {
        const w = parent ? parent.Window.window : null
        if (w && w.escapeHolds !== undefined) {
            w.escapeHolds++
            heldWindow = w
        }
    }
    onClosed: {
        if (heldWindow) {
            heldWindow.escapeHolds--
            heldWindow = null
        }
        if (cancelled) {
            if (changedOnce && apply)
                apply(initial)
        } else if (changedOnce && picker.color.a > 0) {
            const hex = "#" + picker.hex(picker.color, showAlpha)
            const list = popup.recent.filter(h => String(h).toUpperCase() !== hex)
            list.unshift(hex)
            AppSettings.setValue("colorRecent", list.slice(0, 16))
        }
        apply = null
    }

    /* Open Color, as in Flux Motion (Editor/open-color-palette.h). */
    readonly property var openColor: [
        ["gray", ["#f8f9fa", "#f1f3f5", "#e9ecef", "#dee2e6", "#ced4da", "#adb5bd", "#868e96", "#495057", "#343a40", "#212529"]],
        ["red", ["#fff5f5", "#ffe3e3", "#ffc9c9", "#ffa8a8", "#ff8787", "#ff6b6b", "#fa5252", "#f03e3e", "#e03131", "#c92a2a"]],
        ["pink", ["#fff0f6", "#ffdeeb", "#fcc2d7", "#faa2c1", "#f783ac", "#f06595", "#e64980", "#d6336c", "#c2255c", "#a61e4d"]],
        ["grape", ["#f8f0fc", "#f3d9fa", "#eebefa", "#e599f7", "#da77f2", "#cc5de8", "#be4bdb", "#ae3ec9", "#9c36b5", "#862e9c"]],
        ["violet", ["#f3f0ff", "#e5dbff", "#d0bfff", "#b197fc", "#9775fa", "#845ef7", "#7950f2", "#7048e8", "#6741d9", "#5f3dc4"]],
        ["indigo", ["#edf2ff", "#dbe4ff", "#bac8ff", "#91a7ff", "#748ffc", "#5c7cfa", "#4c6ef5", "#4263eb", "#3b5bdb", "#364fc7"]],
        ["blue", ["#e7f5ff", "#d0ebff", "#a5d8ff", "#74c0fc", "#4dabf7", "#339af0", "#228be6", "#1c7ed6", "#1971c2", "#1864ab"]],
        ["cyan", ["#e3fafc", "#c5f6fa", "#99e9f2", "#66d9e8", "#3bc9db", "#22b8cf", "#15aabf", "#1098ad", "#0c8599", "#0b7285"]],
        ["teal", ["#e6fcf5", "#c3fae8", "#96f2d7", "#63e6be", "#38d9a9", "#20c997", "#12b886", "#0ca678", "#099268", "#087f5b"]],
        ["green", ["#ebfbee", "#d3f9d8", "#b2f2bb", "#8ce99a", "#69db7c", "#51cf66", "#40c057", "#37b24d", "#2f9e44", "#2b8a3e"]],
        ["lime", ["#f4fce3", "#e9fac8", "#d8f5a2", "#c0eb75", "#a9e34b", "#94d82d", "#82c91e", "#74b816", "#66a80f", "#5c940d"]],
        ["yellow", ["#fff9db", "#fff3bf", "#ffec99", "#ffe066", "#ffd43b", "#fcc419", "#fab005", "#f59f00", "#f08c00", "#e67700"]],
        ["orange", ["#fff4e6", "#ffe8cc", "#ffd8a8", "#ffc078", "#ffa94d", "#ff922b", "#fd7e14", "#f76707", "#e8590c", "#d9480f"]]
    ]
    readonly property var openColorList: {
        const list = [{ name: "white", hex: "#ffffff" }, { name: "black", hex: "#000000" }]
        for (const [group, hexes] of openColor)
            hexes.forEach((h, i) => list.push({ name: group + " " + i, hex: h }))
        return list
    }

    component Swatch: Rectangle {
        id: swatch
        property string hex
        property string name
        width: 20; height: 20; radius: Theme.r(3)
        color: hex
        border.color: swatchHover.hovered ? Theme.bright : Theme.border
        HoverHandler { id: swatchHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: {
                const c = Qt.color(swatch.hex)
                picker.setColor(Qt.rgba(c.r, c.g, c.b, popup.showAlpha ? c.a : 1))
                popup.report(picker.color)
            }
        }
        ToolTip.visible: swatchHover.hovered
        ToolTip.delay: 500
        ToolTip.text: (name ? name + "  " : "") + hex.toUpperCase()
    }
    component Caption: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }

    ScreenPickerOverlay { id: dropper }

    contentItem: ColumnLayout {
        spacing: 6
        focus: true
        Keys.onEscapePressed: { popup.cancelled = true; popup.close() }

        Text {
            visible: popup.title !== ""
            text: popup.title
            color: Theme.bright
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
        }
        FluxColorPicker {
            id: picker
            Layout.fillWidth: true
            showAlpha: popup.showAlpha
            onEdited: (c) => popup.report(c)
        }
        RowLayout {
            Layout.fillWidth: true
            Caption { text: qsTr("Recent colours"); Layout.fillWidth: true }
            FluxButton {
                iconName: "eyedropper"
                compact: true
                tone: "transparent"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Pick a colour from the screen")
                onClicked: dropper.pick((c) => {
                    picker.setColor(Qt.rgba(c.r, c.g, c.b, popup.showAlpha ? picker.color.a : 1))
                    popup.report(picker.color)
                })
            }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            spacing: 4
            Repeater {
                model: popup.recent
                delegate: Swatch { required property var modelData; hex: String(modelData) }
            }
            Caption { visible: popup.recent.length === 0; text: qsTr("None yet") }
        }
        Caption { text: "Open Color" }
        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: 92
            contentHeight: library.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Flow {
                id: library
                width: parent.width - 8
                spacing: 4
                Repeater {
                    model: popup.openColorList
                    delegate: Swatch { required property var modelData; hex: modelData.hex; name: modelData.name }
                }
            }
        }
    }
}
