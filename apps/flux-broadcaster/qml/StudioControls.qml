import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The column between preview and program in studio mode, as OBS's: Cut,
 * Transition, the quick transitions, the T-bar and the swap switch. */
Flickable {
    id: controls
    property var hotkeys: ({})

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
                     tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent
                     enabled: !EngineController.transitioning
                     onClicked: EngineController.transition()
                     ToolTip.visible: hovered; ToolTip.text: qsTr("%1 to preview (%2)").arg(EngineController.nextTransition.name || "").arg(controls.hotkeys.fade || "–") }

        /* The T-bar: a transition by hand. */
        Slider {
            id: tbar
            Layout.fillWidth: true
            from: 0
            to: 1
            /* Held, it stays on: the transition starts before the bar has a
             * value, and a bar that goes off lets go of the pointer. */
            enabled: pressed || EngineController.tbar > 0 || (!EngineController.transitioning && EngineController.nextTransition.hasDuration === true)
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
                radius: Theme.r(2)
                color: Theme.border
                Rectangle { width: tbar.visualPosition * parent.width; height: parent.height; radius: Theme.r(2); color: Theme.accent }
            }
            handle: Rectangle {
                x: tbar.leftPadding + tbar.visualPosition * (tbar.availableWidth - width)
                y: tbar.topPadding + tbar.availableHeight / 2 - height / 2
                width: 12; height: 22; radius: Theme.r(3)
                color: tbar.pressed ? Theme.handlePressed : Theme.handle; border.color: Theme.handleBorder
                opacity: tbar.enabled ? 1 : 0.4
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: Theme.capitals(qsTr("Quick"))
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
                FluxIcon {
                    anchors.right: parent.right; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter
                    name: "arrow-down"; size: 12; color: Theme.muted
                    TapHandler { onTapped: { quickMenu.quick = quick.modelData.id; quickMenu.popup() } }
                }
            }
        }
    }
    TransitionSettingsWindow { id: properties }
    FluxMenu {
        id: quickMenu
        property int quick: 0
        readonly property var entry: EngineController.quickTransitions.find(q => q.id === quick) || ({})
        readonly property var transition: EngineController.transitions.find(t => t.id === entry.transition) || ({})
        /* Which transition, how long, then what to do with the button. */
        Instantiator {
            model: EngineController.transitions
            delegate: FluxMenuItem {
                required property var modelData
                iconName: "transition"
                text: modelData.name
                checkable: true
                checked: modelData.id === quickMenu.entry.transition
                onTriggered: EngineController.setQuickTransition(quickMenu.quick, modelData.id, quickMenu.entry.ms, !!quickMenu.entry.black)
            }
            onObjectAdded: (index, object) => quickMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => quickMenu.removeItem(object)
        }
        FluxMenuSeparator {}
        MenuItem {
            id: durationItem
            implicitHeight: 34
            implicitWidth: 200
            leftPadding: 8
            rightPadding: 8
            topPadding: 0
            bottomPadding: 0
            hoverEnabled: false
            enabled: quickMenu.transition.hasDuration !== false
            contentItem: RowLayout {
                spacing: 8
                FluxIcon { name: "clock"; size: 16; color: durationItem.enabled ? Theme.muted : Theme.disabled }
                Text { text: qsTr("Duration"); Layout.fillWidth: true; color: durationItem.enabled ? Theme.text : Theme.disabled
                       font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
                NumberField {
                    compact: true
                    Layout.preferredWidth: 90
                    suffix: "ms"
                    value: quickMenu.entry.ms !== undefined ? quickMenu.entry.ms : 300
                    onCommitted: (v) => EngineController.setQuickTransition(quickMenu.quick, quickMenu.entry.transition, v, !!quickMenu.entry.black)
                }
            }
            background: Item {}
        }
        FluxMenuItem {
            text: qsTr("Fade to Black")
            checkable: true
            checked: !!quickMenu.entry.black
            onTriggered: EngineController.setQuickTransition(quickMenu.quick, quickMenu.entry.transition, quickMenu.entry.ms, checked)
        }
        FluxMenuSeparator {}
        FluxMenuItem {
            iconName: "settings"
            text: qsTr("Properties…")
            enabled: quickMenu.transition.fixed === false || quickMenu.transition.kind === "fade"
            onTriggered: properties.edit(quickMenu.transition.id)
        }
        FluxMenuItem { iconName: "remove"; text: qsTr("Remove button"); onTriggered: EngineController.removeQuickTransition(quickMenu.quick) }
    }
}
