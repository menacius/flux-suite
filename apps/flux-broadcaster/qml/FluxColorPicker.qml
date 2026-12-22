import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The colour picker of Flux Motion (Editor/fxm-color-picker.h), in QML and
 * in the Broadcaster's theme: saturation/brightness field, hue and opacity
 * strips, a before/after chip (click the left half to go back), hex entry
 * and RGB or HSB numbers. edited() runs for every user edit, never for
 * setColor(). */
ColumnLayout {
    id: picker
    property bool showAlpha: true
    property int fieldHeight: 170
    /* The colour before editing, in the left half of the chip. */
    property color original: "white"
    readonly property color color: Qt.hsva(Math.min(h, 0.9999), s, v, showAlpha ? a : 1)
    signal edited(color color)

    property real h: 0
    property real s: 0
    property real v: 1
    property real a: 1

    spacing: 6

    /* RGB (0) or HSB (1), kept in settings.json as colorPickerMode. */
    readonly property int mode: AppSettings.values.colorPickerMode || 0

    function setColor(value) { load(Qt.color(value)) }

    /* Keep the hue and saturation chosen while the colour passes through
     * black or grey, where RGB cannot express them. */
    function load(c) {
        if (!Qt.colorEqual(Qt.rgba(c.r, c.g, c.b, 1), Qt.rgba(color.r, color.g, color.b, 1))) {
            v = c.hsvValue
            if (v > 0)
                s = c.hsvSaturation
            if (c.hsvHue >= 0)
                h = c.hsvHue
        }
        a = c.a
    }
    /* Choosing a colour while fully transparent would look like nothing
     * happened: picking one restores full opacity. */
    function makeVisible() { if (a <= 0) a = 1 }
    function changed() { edited(color) }

    function toByte(x) { return Math.round(x * 255) }
    function hex(c, alpha) {
        const two = n => ("0" + n.toString(16)).slice(-2)
        let text = two(toByte(c.r)) + two(toByte(c.g)) + two(toByte(c.b))
        if (alpha && c.a < 0.999)
            text += two(toByte(c.a))
        return text.toUpperCase()
    }
    /* RGB, RRGGBB or RRGGBBAA, with or without '#'. Six digits keep the opacity. */
    function parseHex(text) {
        text = text.trim().replace(/^#/, "")
        if (text.length === 3)
            text = text[0] + text[0] + text[1] + text[1] + text[2] + text[2]
        if (!/^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(text))
            return null
        const n = i => parseInt(text.substr(i, 2), 16) / 255
        return Qt.rgba(n(0), n(2), n(4), text.length === 8 && showAlpha ? n(6) : a)
    }

    component Checker: Canvas {
        onPaint: {
            const ctx = getContext("2d")
            const cell = 5
            ctx.fillStyle = "#d6d6d6"
            ctx.fillRect(0, 0, width, height)
            ctx.fillStyle = "#969696"
            for (let y = 0; y * cell < height; ++y)
                for (let x = y % 2; x * cell < width; x += 2)
                    ctx.fillRect(x * cell, y * cell, cell, cell)
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
    }
    component Handle: Rectangle {
        width: 14; height: 14; radius: Theme.r(7)
        border.width: 2
        border.color: "white"
        Rectangle { anchors.fill: parent; anchors.margins: -1.5; radius: Theme.r(width / 2); color: "transparent"; border.width: 1.5; border.color: "#a0000000" }
    }
    /* A strip: x reports 0..1 inside the 7 px insets, as in Flux Motion. */
    component Strip: Item {
        id: strip
        property real position
        property color handleColor
        default property alias content: bar.data
        signal moved(real x)
        Layout.fillWidth: true
        implicitHeight: 16
        Item {
            id: bar
            anchors.fill: parent
            anchors.topMargin: 2
            anchors.bottomMargin: 2
            layer.enabled: true
            clip: true
        }
        Handle {
            x: 7 + strip.position * (strip.width - 14) - width / 2
            anchors.verticalCenter: parent.verticalCenter
            color: strip.handleColor
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            preventStealing: true
            function report(mx) { strip.moved(Math.max(0, Math.min(1, (mx - 7) / Math.max(1, strip.width - 14)))) }
            onPressed: (mouse) => report(mouse.x)
            onPositionChanged: (mouse) => { if (pressed) report(mouse.x) }
        }
    }

    /* Saturation (across) and brightness (down). */
    Item {
        id: field
        Layout.fillWidth: true
        Layout.minimumWidth: 240
        Layout.preferredHeight: picker.fieldHeight
        Rectangle {
            anchors.fill: parent
            radius: Theme.r(4)
            color: Qt.hsva(Math.min(picker.h, 0.9999), 1, 1, 1)
            Rectangle {
                anchors.fill: parent
                radius: Theme.r(4)
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "white" }
                    GradientStop { position: 1; color: "#00ffffff" }
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: Theme.r(4)
                gradient: Gradient {
                    GradientStop { position: 0; color: "#00000000" }
                    GradientStop { position: 1; color: "black" }
                }
            }
        }
        Handle {
            x: picker.s * field.width - width / 2
            y: (1 - picker.v) * field.height - height / 2
            color: Qt.hsva(Math.min(picker.h, 0.9999), picker.s, picker.v, 1)
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.CrossCursor
            preventStealing: true
            function report(mx, my) {
                picker.s = Math.max(0, Math.min(1, mx / width))
                picker.v = 1 - Math.max(0, Math.min(1, my / height))
                picker.makeVisible()
                picker.changed()
            }
            onPressed: (mouse) => report(mouse.x, mouse.y)
            onPositionChanged: (mouse) => { if (pressed) report(mouse.x, mouse.y) }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Strip {
                position: picker.h
                handleColor: Qt.hsva(Math.min(picker.h, 0.9999), 1, 1, 1)
                ToolTip.visible: hueHover.hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Hue")
                HoverHandler { id: hueHover }
                onMoved: (x) => { picker.h = x; picker.makeVisible(); picker.changed() }
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.r(6)
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0 / 6; color: "#ff0000" }
                        GradientStop { position: 1 / 6; color: "#ffff00" }
                        GradientStop { position: 2 / 6; color: "#00ff00" }
                        GradientStop { position: 3 / 6; color: "#00ffff" }
                        GradientStop { position: 4 / 6; color: "#0000ff" }
                        GradientStop { position: 5 / 6; color: "#ff00ff" }
                        GradientStop { position: 6 / 6; color: "#ff0000" }
                    }
                }
            }
            Strip {
                visible: picker.showAlpha
                position: picker.a
                handleColor: Qt.rgba(picker.color.r, picker.color.g, picker.color.b, 1)
                ToolTip.visible: alphaHover.hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Opacity")
                HoverHandler { id: alphaHover }
                onMoved: (x) => { picker.a = x; picker.changed() }
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.r(6)
                    clip: true
                    Checker { anchors.fill: parent }
                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 7
                        anchors.rightMargin: 7
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: Qt.rgba(picker.color.r, picker.color.g, picker.color.b, 0) }
                            GradientStop { position: 1; color: Qt.rgba(picker.color.r, picker.color.g, picker.color.b, 1) }
                        }
                    }
                    Rectangle {
                        anchors.right: parent.right
                        width: 7
                        height: parent.height
                        color: Qt.rgba(picker.color.r, picker.color.g, picker.color.b, 1)
                    }
                }
            }
        }
        /* Left half: before editing (click to go back). Right half: now. */
        Rectangle {
            implicitWidth: 52
            implicitHeight: picker.showAlpha ? 38 : 20
            radius: Theme.r(4)
            color: "transparent"
            border.color: "#8c000000"
            clip: true
            Checker { anchors.fill: parent; anchors.margins: 1 }
            Rectangle { x: 1; y: 1; width: parent.width / 2 - 1; height: parent.height - 2; color: picker.original }
            Rectangle { x: parent.width / 2; y: 1; width: parent.width / 2 - 1; height: parent.height - 2; color: picker.color }
            Rectangle { anchors.fill: parent; radius: Theme.r(4); color: "transparent"; border.color: Theme.borderStrong }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                hoverEnabled: true
                ToolTip.visible: containsMouse
                ToolTip.delay: 600
                ToolTip.text: qsTr("Previous | current colour. Click the left half to go back.")
                onClicked: (mouse) => { if (mouse.x < width / 2) { picker.load(picker.original); picker.changed() } }
            }
        }
    }

    component NumberBox: TextField {
        id: box
        property int value
        property int maximum: 255
        signal committed(int value)
        Layout.fillWidth: true
        Layout.minimumWidth: 34
        implicitHeight: 26
        text: String(value)
        horizontalAlignment: Text.AlignHCenter
        validator: IntValidator { bottom: 0; top: box.maximum }
        color: Theme.text
        selectByMouse: true
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
        leftPadding: 2
        rightPadding: 2
        background: Rectangle { color: Theme.input; radius: Theme.r(3); border.color: box.activeFocus ? Theme.accent : Theme.border }
        onEditingFinished: { const n = parseInt(text); if (!isNaN(n) && n !== value) committed(Math.max(0, Math.min(maximum, n))); else text = String(value) }
        WheelHandler { onWheel: (event) => box.committed(Math.max(0, Math.min(box.maximum, box.value + (event.angleDelta.y > 0 ? 1 : -1)))) }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Text { text: "#"; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.fontSize }
        TextField {
            id: hexField
            Layout.preferredWidth: 72
            implicitHeight: 26
            maximumLength: 9
            text: picker.hex(picker.color, picker.showAlpha)
            color: Theme.text
            selectByMouse: true
            selectedTextColor: Theme.bright
            selectionColor: Theme.selection
            font.family: Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
            leftPadding: 6
            background: Rectangle { color: Theme.input; radius: Theme.r(3); border.color: hexField.activeFocus ? Theme.accent : Theme.border }
            ToolTip.visible: hovered && !activeFocus
            ToolTip.delay: 600
            ToolTip.text: picker.showAlpha ? qsTr("Hex: RRGGBB or RRGGBBAA") : qsTr("Hex: RRGGBB")
            onEditingFinished: {
                const parsed = picker.parseHex(text)
                if (parsed && text.toUpperCase() !== picker.hex(picker.color, picker.showAlpha)) {
                    picker.load(parsed)
                    picker.changed()
                }
                text = Qt.binding(() => picker.hex(picker.color, picker.showAlpha))
            }
            Keys.onReturnPressed: (event) => { editingFinished(); event.accepted = true }
        }
        /* RGB or HSB, as a small two-way switch. */
        Row {
            spacing: 1
            Repeater {
                model: ["RGB", "HSB"]
                delegate: Rectangle {
                    required property string modelData
                    required property int index
                    readonly property bool picked: picker.mode === index
                    width: modeText.implicitWidth + 10
                    height: 26
                    radius: Theme.r(3)
                    color: picked ? Theme.accent : modeHover.hovered ? Theme.hover : Theme.button
                    border.color: picked ? Theme.accent : Theme.border
                    Text {
                        id: modeText
                        anchors.centerIn: parent
                        text: parent.modelData
                        color: parent.picked ? Theme.onAccent : Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.tinyFontSize + 1
                    }
                    HoverHandler { id: modeHover }
                    TapHandler { onTapped: AppSettings.setValue("colorPickerMode", parent.index) }
                }
            }
        }
        Repeater {
            model: 3
            delegate: NumberBox {
                required property int index
                readonly property bool rgb: picker.mode === 0
                maximum: rgb ? 255 : (index === 0 ? 360 : 100)
                value: rgb ? picker.toByte([picker.color.r, picker.color.g, picker.color.b][index])
                           : Math.round([picker.h * 360, picker.s * 100, picker.v * 100][index])
                ToolTip.visible: hovered && !activeFocus
                ToolTip.delay: 600
                ToolTip.text: rgb ? [qsTr("Red"), qsTr("Green"), qsTr("Blue")][index] : [qsTr("Hue"), qsTr("Saturation"), qsTr("Brightness")][index]
                onCommitted: (n) => {
                    if (rgb) {
                        const c = [picker.color.r, picker.color.g, picker.color.b]
                        c[index] = n / 255
                        picker.load(Qt.rgba(c[0], c[1], c[2], picker.a))
                    } else if (index === 0) {
                        picker.h = n / 360
                    } else if (index === 1) {
                        picker.s = n / 100
                    } else {
                        picker.v = n / 100
                    }
                    picker.changed()
                }
            }
        }
        NumberBox {
            visible: picker.showAlpha
            Layout.minimumWidth: 46
            maximum: 100
            value: Math.round(picker.a * 100)
            ToolTip.visible: hovered && !activeFocus
            ToolTip.delay: 600
            ToolTip.text: qsTr("Opacity, %")
            onCommitted: (n) => { picker.a = n / 100; picker.changed() }
        }
    }
}
