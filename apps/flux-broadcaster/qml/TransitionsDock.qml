import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Scene Transitions, as OBS's dock: the one in use, its duration, and add,
 * remove and properties, and the transition table. A scene's own override is
 * in its right-click menu too. */
Panel {
    id: dock
    title: qsTr("Scene Transitions")

    readonly property var current: EngineController.transitions.find(t => t.id === EngineController.currentTransition) || ({})

    /* What the next take runs, where the transition table (or the scene's own
     * override) says so. */
    readonly property var next: EngineController.studioMode ? EngineController.nextTransition : ({})

    function openTable() { table.open() }

    TransitionSettingsWindow { id: properties }
    TransitionTableWindow { id: table }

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
                /* The Cut that is always there has nothing to set. */
                enabled: dock.current.fixed === false || dock.current.kind === "fade"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Transition properties")
                onClicked: properties.edit(EngineController.currentTransition)
            }
            Item { Layout.fillWidth: true }
            FluxButton {
                iconName: "table"; compact: true
                checked: EngineController.transitionTableEnabled && EngineController.transitionTable.length > 0
                ToolTip.visible: hovered; ToolTip.text: qsTr("Transition table: by the scene or camera that leaves and the one that comes")
                onClicked: dock.openTable()
            }
        }
        FormHint {
            Layout.fillWidth: true
            visible: dock.next.rule === true
            text: dock.next.hasDuration ? qsTr("Next, by the table: %1, %2 ms").arg(dock.next.name || "").arg(dock.next.ms || 0)
                                        : qsTr("Next, by the table: %1").arg(dock.next.name || "")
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
