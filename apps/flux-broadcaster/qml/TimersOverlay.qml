import QtQuick
import Flux.Broadcaster

/* The projector timers over a projector's picture (ProjectorTimers), each at
 * its own place in the window. Never part of the program or an output. */
Item {
    id: overlay
    readonly property var values: ProjectorTimers.values
    readonly property var settings: AppSettings.values
    readonly property int padding: Number(settings.timersPadding)
    function tint(color, opacity) {
        const c = Qt.color(color)
        return Qt.rgba(c.r, c.g, c.b, opacity / 255)
    }

    Repeater {
        model: overlay.values.length
        delegate: Rectangle {
            id: plate
            required property int index
            readonly property var value: overlay.values[index] || ({})
            readonly property string position: value.position || "bottom-right"
            readonly property int offset: value.offset || 0
            width: label.implicitWidth + overlay.padding * 2
            height: label.implicitHeight + overlay.padding * 2
            x: position.endsWith("left") ? offset
               : position.endsWith("right") ? parent.width - width - offset
               : (parent.width - width) / 2
            y: position.startsWith("top") ? offset
               : position.startsWith("bottom") ? parent.height - height - offset
               : (parent.height - height) / 2
            radius: Theme.r(6)
            color: value.warning ? value.warning
                                 : overlay.tint(overlay.settings.timersBackgroundColor,
                                                overlay.settings.timersBackgroundOpacity)
            Text {
                id: label
                anchors.centerIn: parent
                text: plate.value.text || ""
                color: overlay.settings.timersTextColor
                font.family: overlay.settings.timersFont
                font.pointSize: Math.max(6, Number(overlay.settings.timersFontSize))
                font.italic: plate.value.italic === true
            }
        }
    }
}
