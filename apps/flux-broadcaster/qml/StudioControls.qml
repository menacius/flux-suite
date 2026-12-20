import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The column between preview and program in studio mode, as OBS's: Cut,
 * Transition, the quick transitions, the T-bar and the swap switch. */
Flickable {
    id: controls
    property var hotkeys: ({})
    readonly property var current: EngineController.transitions.find(t => t.id === EngineController.currentTransition) || ({})

    implicitWidth: 150
    implicitHeight: column.implicitHeight
    contentHeight: column.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    ColumnLayout {
        id: column
        width: controls.width
        spacing: 8
        FluxSwitch {
            text: qsTr("Swap")
            checked: EngineController.swapScenes
            onToggled: (on) => EngineController.swapScenes = on
            HoverHandler { id: swapHover }
            ToolTip.visible: swapHover.hovered
            ToolTip.delay: 500
            ToolTip.text: checked ? qsTr("After the transition, the scene that left the program goes to the preview")
                                  : qsTr("The preview keeps its scene after the transition")
        }
        FluxButton { text: qsTr("Cut"); Layout.fillWidth: true; onClicked: EngineController.cut()
                     ToolTip.visible: hovered; ToolTip.text: qsTr("Cut to preview (%1)").arg(controls.hotkeys.cut || "–") }
        FluxButton { text: qsTr("Transition"); iconName: "transition"; Layout.fillWidth: true
                     tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright
                     enabled: !EngineController.transitioning
                     onClicked: EngineController.transition()
                     ToolTip.visible: hovered; ToolTip.text: qsTr("%1 to preview (%2)").arg(controls.current.name || "").arg(controls.hotkeys.fade || "–") }

        /* The T-bar: a transition by hand. */
        Slider {
            id: tbar
            Layout.fillWidth: true
            from: 0
            to: 1
            enabled: EngineController.tbar > 0 || (!EngineController.transitioning && controls.current.kind !== "cut" && controls.current.kind !== "stinger")
            onMoved: EngineController.setTbar(value)
            onPressedChanged: if (!pressed) { EngineController.releaseTbar(); value = EngineController.tbar }
            Connections {
                target: EngineController
                function onTransitionChanged() { if (!tbar.pressed) tbar.value = EngineController.tbar }
            }
            background: Rectangle {
                x: tbar.leftPadding
                y: tbar.topPadding + tbar.availableHeight / 2 - height / 2
                width: tbar.availableWidth
                height: 4
                radius: 2
                color: Theme.border
                Rectangle { width: tbar.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.accent }
            }
            handle: Rectangle {
                x: tbar.leftPadding + tbar.visualPosition * (tbar.availableWidth - width)
                y: tbar.topPadding + tbar.availableHeight / 2 - height / 2
                width: 12; height: 22; radius: 3
                color: tbar.pressed ? Theme.bright : Theme.text
                opacity: tbar.enabled ? 1 : 0.4
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: qsTr("Quick")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.capitalization: Font.AllUppercase
            }
            FluxButton {
                id: quickAdd
                iconName: "add"; compact: true; tone: "transparent"; textColor: Theme.muted
                ToolTip.visible: hovered && !quickMenu.visible; ToolTip.text: qsTr("Add a quick transition: the one in use, with its duration")
                onClicked: EngineController.addQuickTransition(EngineController.currentTransition, EngineController.transitionMs)
            }
        }
        Repeater {
            model: EngineController.quickTransitions
            delegate: FluxButton {
                id: quick
                required property var modelData
                Layout.fillWidth: true
                compact: true
                font.weight: Font.Normal
                text: modelData.label.length > 20 ? modelData.label.substring(0, 19) + "…" : modelData.label
                tone: modelData.black && EngineController.fadedToBlack ? Theme.live : Theme.button
                enabled: modelData.black || !EngineController.transitioning
                onClicked: EngineController.quickTransition(modelData.id)
                ToolTip.visible: hovered && !quickMenu.visible; ToolTip.text: modelData.label
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: { quickMenu.quick = quick.modelData.id; quickMenu.popup() }
                }
            }
        }
    }
    FluxMenu {
        id: quickMenu
        property int quick: 0
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove"); onTriggered: EngineController.removeQuickTransition(quickMenu.quick) }
    }
}
