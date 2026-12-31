import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* An item of the project, as a picture or a row; it drags to the timeline. */
Item {
    id: cell
    property var entry: ({})
    property var panel: null
    property bool tile: true
    readonly property bool chosen: panel !== null && panel.chosen.includes(entry.id)
    readonly property bool pictured: entry.kind !== "bin" && !!entry.video && entry.kind !== "adjustment" && entry.kind !== "sequence"

    Rectangle {
        id: card
        anchors.fill: parent
        anchors.margins: cell.tile ? 3 : 0
        radius: Theme.r(6)
        color: cell.chosen ? Theme.selection : mouse.containsMouse ? Theme.hover : "transparent"

        Item {
            visible: cell.tile
            anchors.fill: parent
            anchors.margins: 4
            Rectangle {
                id: picture
                width: parent.width
                height: Math.round(width * 9 / 16)
                radius: Theme.r(3)
                color: Theme.gutter
                clip: true
                Loader { anchors.fill: parent; active: cell.tile && cell.pictured; sourceComponent: Thumb { media: cell.entry.id || ""; seconds: Math.min(2, (cell.entry.seconds || 0) / 3) } }
                FluxIcon { visible: !cell.pictured; anchors.centerIn: parent; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 30; color: Theme.muted }
                Rectangle {
                    visible: !!cell.entry.duration
                    anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 3
                    width: time.implicitWidth + 8; height: 15; radius: Theme.r(3)
                    color: "#b0000000"
                    Text { id: time; anchors.centerIn: parent; text: cell.entry.duration || ""; color: "white"; font.family: Theme.monoFamily; font.pixelSize: Theme.tinyFontSize }
                }
            }
            Row {
                anchors.top: picture.bottom
                anchors.topMargin: 4
                width: parent.width
                spacing: 5
                FluxIcon { id: small; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 14; color: cell.entry.missing ? Theme.live : cell.entry.label ? TimelineHelper.color(cell.entry.label) : Theme.muted; anchors.verticalCenter: parent.verticalCenter }
                Label { width: parent.width - 20; text: cell.entry.name || ""; color: cell.entry.missing ? Theme.live : cell.chosen ? Theme.bright : Theme.text }
            }
        }
        RowLayout {
            visible: !cell.tile
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 8
            Loader { active: !cell.tile && cell.pictured; visible: active; Layout.preferredWidth: 44; Layout.preferredHeight: 26; sourceComponent: Thumb { media: cell.entry.id || ""; seconds: Math.min(2, (cell.entry.seconds || 0) / 3) } }
            FluxIcon { visible: !cell.pictured; Layout.preferredWidth: 44; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 16; color: Theme.muted }
            Rectangle { visible: !!cell.entry.label; width: 8; height: 8; radius: 4; color: cell.entry.label ? TimelineHelper.color(cell.entry.label) : "transparent" }
            Label { Layout.fillWidth: true; Layout.preferredWidth: 200; text: cell.entry.name || ""; color: cell.entry.missing ? Theme.live : cell.chosen ? Theme.bright : Theme.text }
            Label { Layout.fillWidth: true; Layout.preferredWidth: 140; text: cell.entry.kind === "bin" ? qsTr("%n item(s)", "", cell.entry.count) : cell.entry.info || ""; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
            Label { text: cell.entry.duration || ""; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
        }
    }
    Item { id: ghost }
    Drag.active: mouse.drag.active
    Drag.dragType: Drag.Automatic
    Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
    Drag.proposedAction: Qt.CopyAction
    Drag.mimeData: ({ "application/x-flux-media": (cell.chosen ? cell.panel.chosenMedia : [cell.entry.id]).join("\n") })
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        drag.target: cell.entry.kind === "bin" ? null : ghost
        onPressed: (event) => {
            cell.panel.focusList()
            if (event.button === Qt.LeftButton && !cell.chosen)
                cell.panel.choose(cell.entry, event.modifiers)
        }
        onClicked: (event) => {
            if (event.button === Qt.RightButton)
                cell.panel.menuFor(cell.entry)
            else if (cell.chosen)
                cell.panel.choose(cell.entry, event.modifiers)
        }
        onDoubleClicked: cell.panel.openEntry(cell.entry)
        ToolTip.visible: containsMouse && !pressed
        ToolTip.delay: 900
        ToolTip.text: [cell.entry.name, cell.entry.info, cell.entry.missing ? qsTr("The file is missing: %1").arg(cell.entry.path) : ""].filter(t => t).join("\n")
    }
    DropArea {
        enabled: cell.entry.kind === "bin"
        anchors.fill: parent
        keys: ["application/x-flux-media"]
        onDropped: (drop) => { Editor.moveToBin(drop.getDataAsString("application/x-flux-media").split("\n"), cell.entry.path); drop.accept(Qt.CopyAction) }
        Rectangle { anchors.fill: parent; visible: parent.containsDrag; color: "transparent"; border.color: Theme.accent; radius: Theme.r(6) }
    }
}
