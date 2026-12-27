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
        height: 3
        radius: Theme.r(1.5)
        color: Theme.border
        Rectangle { width: control.visualPosition * parent.width; height: parent.height; radius: Theme.r(1.5); color: control.enabled ? Theme.accent : Theme.disabled }
    }
    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: 12; height: 12; radius: Theme.r(6)
        color: control.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
    }
}
