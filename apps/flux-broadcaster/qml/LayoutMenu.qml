import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The header's Layout menu: show or hide each dock, named layouts (apply,
 * save the current one, delete), lock, reset, hotkeys. */
Popup {
    id: menu
    property DockManager manager
    signal hotkeysRequested()
    signal webDocksRequested()
    /* What only the Broadcaster has. */
    property bool studio: true
    property bool webDocks: true

    padding: 6
    width: 280
    background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }

    component Heading: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.Bold
        font.capitalization: Font.AllUppercase
        leftPadding: 8
        topPadding: 6
        bottomPadding: 4
    }

    contentItem: Column {
        spacing: 0
        Loader {
            active: menu.studio
            visible: active
            sourceComponent: SelectableRow {
                width: menu.width - 12
                iconName: "studio-mode"
                label: qsTr("Studio mode")
                onClicked: EngineController.studioMode = !EngineController.studioMode
                trailing: FluxSwitch { // shows the state; the row takes the click
                    enabled: false
                    width: 36
                    spacing: 0
                    checked: EngineController.studioMode
                }
            }
        }
        Rectangle { visible: menu.studio; width: menu.width - 12; height: 1; color: Theme.border }
        Heading { text: Theme.capitals(qsTr("Docks")) }
        Repeater {
            model: menu.manager ? Object.keys(menu.manager.dockNames) : []
            delegate: SelectableRow {
                required property string modelData
                readonly property bool shown: menu.manager && (menu.manager.revision, !menu.manager.isHidden(modelData))
                width: menu.width - 12
                iconName: menu.manager.dockIcons[modelData] || ""
                label: menu.manager.dockNames[modelData] || ""
                readonly property bool away: menu.manager && (menu.manager.revision, menu.manager.inWindow(modelData))
                trailing: Row {
                    spacing: 6
                    FluxIcon { visible: shown; name: "check"; size: 14; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
                    FluxButton {
                        visible: menu.manager !== null && !menu.manager.locked
                        iconName: "app-window"; compact: true; tone: "transparent"
                        textColor: away ? Theme.accentText : Theme.muted
                        ToolTip.visible: hovered
                        ToolTip.text: away ? qsTr("Back to the main window") : qsTr("Move to a new window")
                        onClicked: away ? menu.manager.dockBack(modelData) : menu.manager.popOut(modelData)
                    }
                }
                onClicked: menu.manager.setHidden(modelData, shown)
            }
        }
        SelectableRow {
            visible: menu.webDocks
            width: menu.width - 12
            iconName: "source-browser"
            label: qsTr("Browser docks…")
            onClicked: { menu.close(); menu.webDocksRequested() }
        }
        Rectangle { width: menu.width - 12; height: 1; color: Theme.border }
        Heading { text: Theme.capitals(qsTr("Layouts")) }
        Repeater {
            model: menu.manager ? menu.manager.profileNames : []
            delegate: SelectableRow {
                required property string modelData
                width: menu.width - 12
                iconName: "layout"
                label: modelData
                selected: menu.manager.profile === modelData
                onClicked: { menu.manager.applyProfile(modelData); menu.close() }
                trailing: FluxButton {
                    iconName: "remove"; compact: true; tone: "transparent"; textColor: Theme.muted
                    ToolTip.visible: hovered; ToolTip.text: qsTr("Delete this layout")
                    onClicked: menu.manager.deleteProfile(modelData)
                }
            }
        }
        RowLayout {
            width: menu.width - 12
            spacing: 4
            TextField {
                id: profileName
                Layout.fillWidth: true
                implicitHeight: 28
                placeholderText: qsTr("Save this layout as…")
                placeholderTextColor: Theme.disabled
                text: menu.manager ? menu.manager.profile : ""
                color: Theme.text
                selectedTextColor: Theme.bright
                selectionColor: Theme.selection
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                leftPadding: 8
                background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: profileName.activeFocus ? Theme.accent : Theme.border }
                onAccepted: saveButton.clicked()
            }
            FluxButton {
                id: saveButton
                text: qsTr("Save")
                compact: true
                enabled: profileName.text.trim().length > 0
                onClicked: menu.manager.saveProfile(profileName.text)
            }
        }
        Rectangle { width: menu.width - 12; height: 1; color: Theme.border }
        SelectableRow {
            width: menu.width - 12
            iconName: "lock"
            label: qsTr("Lock Layout")
            onClicked: menu.manager.setLocked(!menu.manager.locked)
            trailing: FluxSwitch { // shows the state; the row takes the click
                enabled: false
                width: 36
                spacing: 0
                checked: menu.manager !== null && menu.manager.locked
            }
        }
        SelectableRow {
            width: menu.width - 12
            iconName: "refresh"
            label: qsTr("Reset to the default layout")
            onClicked: { menu.manager.resetLayout(); menu.close() }
        }
        SelectableRow {
            width: menu.width - 12
            iconName: "keyboard"
            label: qsTr("Hotkeys…")
            onClicked: { menu.close(); menu.hotkeysRequested() }
        }
    }
}
