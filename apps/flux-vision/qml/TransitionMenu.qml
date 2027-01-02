import QtQuick

/* On a transition of the timeline, or on a clip's fade. */
FluxMenu {
    id: menu
    /* fade: of one clip; beside: another clip is right next to it. */
    property var state: ({})
    title: qsTr("Transition")
    onAboutToShow: state = Editor.transitionState()
    FluxMenuItem { text: qsTr("Turn into a transition between the clips"); iconName: "transition"; enabled: !!menu.state.fade && !!menu.state.beside; onTriggered: Editor.setValue("x:align", "0") }
    FluxMenuItem { text: qsTr("Turn into fades of each clip"); enabled: !!menu.state.shared; onTriggered: Editor.setValue("x:align", "fade") }
    FluxMenuSeparator {}
    FluxMenuItem { text: qsTr("Delete"); iconName: "remove"; enabled: !!menu.state.id; onTriggered: Editor.removeSelected(false) }
}
