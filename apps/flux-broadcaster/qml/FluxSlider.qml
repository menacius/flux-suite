import QtQuick
import QtQuick.Controls.Basic

/* A horizontal slider in the Broadcaster's theme: a thin track filled with
 * the accent up to the value, and a small round handle. */
Slider {
    id: control
    implicitHeight: 22
    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: control.availableWidth
        height: Theme.relief > 0 ? 6 : 3
        radius: Theme.r(height / 2)
        color: Theme.border
        Relief { sunken: true }
        Rectangle {
            width: control.visualPosition * parent.width; height: parent.height; radius: parent.radius
            color: control.enabled ? Theme.accent : Theme.disabled
            Relief {}
        }
    }
    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: Theme.relief > 0 ? 15 : 12; height: width; radius: Theme.r(width / 2)
        color: control.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
        Relief {}
    }
}
