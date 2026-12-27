import QtQuick
import QtQuick.Controls.Basic

/* A from/to slider in the Broadcaster's theme: one track, two handles, the
 * stretch between them filled with the accent. The handles cannot cross.
 * firstMoved / secondMoved tell which end the user dragged (the values are
 * first.value and second.value). */
RangeSlider {
    id: control
    implicitHeight: 22

    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: control.availableWidth
        height: 3
        radius: Theme.r(1.5)
        color: Theme.border
        Rectangle {
            x: control.first.visualPosition * parent.width
            width: (control.second.visualPosition - control.first.visualPosition) * parent.width
            height: parent.height
            radius: Theme.r(1.5)
            color: control.enabled ? Theme.accent : Theme.disabled
        }
    }
    first.handle: Rectangle {
        x: control.leftPadding + control.first.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: 12; height: 12; radius: Theme.r(6)
        color: control.first.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
    }
    second.handle: Rectangle {
        x: control.leftPadding + control.second.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: 12; height: 12; radius: Theme.r(6)
        color: control.second.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
    }
}
