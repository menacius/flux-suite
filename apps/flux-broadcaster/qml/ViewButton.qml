import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* How a window's list is shown, as the docks have it: a list, a list with
 * thumbnails or a grid, and the size of the thumbnails. Kept in the app's
 * settings under `setting`. */
FluxButton {
    id: button
    property string setting
    readonly property var view: {
        let kept = {}
        try { kept = JSON.parse(AppSettings.values[setting] || "{}") } catch (e) {}
        return Object.assign({ mode: "grid", listSize: 56, gridSize: 200 }, kept)
    }
    readonly property string mode: view.mode
    readonly property int size: mode === "grid" ? view.gridSize : view.listSize
    function setView(change) { AppSettings.setValue(setting, JSON.stringify(Object.assign({}, view, change))) }

    iconName: mode === "grid" ? "view-grid" : mode === "thumbs" ? "view-thumbs" : "view-list"
    compact: true
    tone: "transparent"
    ToolTip.visible: hovered && !menu.visible
    ToolTip.text: qsTr("View")
    onClicked: menu.visible ? menu.close() : menu.open()

    Popup {
        id: menu
        x: button.width - width
        y: button.height + 2
        width: 230
        margins: 4
        padding: 6
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: Column {
            spacing: 0
            Repeater {
                model: [
                    { mode: "list", icon: "view-list", label: qsTr("List") },
                    { mode: "thumbs", icon: "view-thumbs", label: qsTr("List with thumbnails") },
                    { mode: "grid", icon: "view-grid", label: qsTr("Grid") }
                ]
                delegate: SelectableRow {
                    required property var modelData
                    width: menu.width - 12
                    iconName: modelData.icon
                    label: modelData.label
                    selected: button.mode === modelData.mode
                    onClicked: button.setView({ mode: modelData.mode })
                }
            }
            Rectangle { width: menu.width - 12; height: 1; color: Theme.border }
            RowLayout {
                width: menu.width - 12
                height: 34
                spacing: 8
                opacity: button.mode === "list" ? 0.4 : 1
                Text {
                    Layout.leftMargin: 10
                    text: qsTr("Size")
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                Slider {
                    id: slider
                    Layout.fillWidth: true
                    Layout.rightMargin: 6
                    enabled: button.mode !== "list"
                    from: button.mode === "grid" ? 140 : 28
                    to: button.mode === "grid" ? 360 : 140
                    stepSize: 2
                    value: button.size
                    /* The range follows the view, and clamps what was set before it. */
                    function follow() { value = Qt.binding(() => button.size) }
                    onFromChanged: Qt.callLater(follow)
                    onToChanged: Qt.callLater(follow)
                    onMoved: button.setView(button.mode === "grid" ? { gridSize: value } : { listSize: value })
                    background: Rectangle {
                        x: slider.leftPadding
                        y: slider.topPadding + slider.availableHeight / 2 - height / 2
                        width: slider.availableWidth
                        height: 3
                        radius: Theme.r(1.5)
                        color: Theme.border
                        Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: Theme.r(1.5); color: Theme.accent }
                    }
                    handle: Rectangle {
                        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                        y: slider.topPadding + slider.availableHeight / 2 - height / 2
                        width: 12; height: 12; radius: Theme.r(6)
                        color: slider.pressed ? Theme.handlePressed : Theme.handle
                        border.color: Theme.handleBorder
                    }
                }
            }
        }
    }
}
