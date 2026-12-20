import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Scene Transitions, as OBS's dock: the one in use, its duration, and add,
 * remove and properties. A scene's own override is in its right-click menu. */
Panel {
    id: dock
    title: qsTr("Scene Transitions")

    readonly property var current: EngineController.transitions.find(t => t.id === EngineController.currentTransition) || ({})

    TransitionSettingsWindow { id: properties }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8
        FormChoice { iconName: "transition";
            Layout.fillWidth: true
            model: EngineController.transitions
            textRole: "name"
            currentIndex: EngineController.transitions.findIndex(t => t.id === EngineController.currentTransition)
            onActivated: (i) => EngineController.currentTransition = EngineController.transitions[i].id
        }
        NumberField {
            label: qsTr("Duration")
            suffix: "ms"
            visible: dock.current.hasDuration === true
            value: EngineController.transitionMs
            onCommitted: (v) => EngineController.transitionMs = v
        }
        RowLayout {
            spacing: 4
            FluxButton {
                id: addButton
                iconName: "add"; compact: true
                ToolTip.visible: hovered && !addMenu.visible; ToolTip.text: qsTr("Add transition")
                onClicked: addMenu.popup(addButton, 0, addButton.height)
            }
            FluxButton {
                iconName: "remove"; compact: true
                enabled: dock.current.fixed === false
                ToolTip.visible: hovered; ToolTip.text: qsTr("Remove transition")
                onClicked: EngineController.removeTransition(EngineController.currentTransition)
            }
            FluxButton {
                iconName: "settings"; compact: true
                enabled: dock.current.fixed === false
                ToolTip.visible: hovered; ToolTip.text: qsTr("Transition properties")
                onClicked: properties.edit(EngineController.currentTransition)
            }
            Item { Layout.fillWidth: true }
        }
        Item { Layout.fillHeight: true }
    }

    FluxMenu {
        id: addMenu
        Repeater {
            model: EngineController.transitionKinds
            delegate: FluxMenuItem {
                required property var modelData
                iconName: "transition"
                text: modelData.label
                onTriggered: {
                    const id = EngineController.addTransition(modelData.id, "")
                    if (id && modelData.id !== "cut" && modelData.id !== "fade")
                        properties.edit(id)
                }
            }
        }
    }
}
