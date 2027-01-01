import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* An item of the project, as a picture or a row; it drags to the timeline. */
Item {
    id: cell
    property var entry: ({})
    property var panel: null
    property bool tile: true
    property bool thumbs: true   // a row with its picture
    readonly property bool chosen: panel !== null && panel.chosen.includes(entry.id)
    readonly property bool pictured: entry.kind !== "bin" && !!entry.video && entry.kind !== "adjustment"
    /* The mouse on the picture: where in it. */
    readonly property var scrubber: tile ? tilePicture.item : rowPicture.item
    readonly property real over: {
        if (!mouse.containsMouse || mouse.pressed || !scrubber) return -1
        const p = scrubber.mapFromItem(mouse, mouse.mouseX, mouse.mouseY)
        return p.x >= 0 && p.x <= scrubber.width && p.y >= 0 && p.y <= scrubber.height ? p.x / scrubber.width : -1
    }
    onOverChanged: if (panel) panel.scrubbed(entry, scrubber && scrubber.scrubbing ? scrubber.at : -1)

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
                Loader { id: tilePicture; anchors.fill: parent; active: cell.tile && cell.pictured; sourceComponent: ScrubThumb { entry: cell.entry; over: cell.over } }
                FluxIcon { visible: !cell.pictured; anchors.centerIn: parent; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 30; color: Theme.muted }
                Rectangle {
                    visible: !!cell.entry.duration && cell.over < 0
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
                VisionLabel { width: parent.width - 20; text: cell.entry.name || ""; color: cell.entry.missing ? Theme.live : cell.chosen ? Theme.bright : Theme.text }
            }
        }
        RowLayout {
            visible: !cell.tile
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 8
            Rectangle {
                visible: !cell.tile && cell.thumbs
                Layout.preferredHeight: cell.height - 8
                Layout.preferredWidth: Math.round((cell.height - 8) * 16 / 9)
                color: Theme.gutter
                radius: Theme.r(3)
                clip: true
                Loader { id: rowPicture; anchors.fill: parent; active: !cell.tile && cell.thumbs && cell.pictured; sourceComponent: ScrubThumb { entry: cell.entry; over: cell.over } }
                FluxIcon { visible: !cell.pictured; anchors.centerIn: parent; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 18; color: Theme.muted }
            }
            FluxIcon { visible: !cell.thumbs; name: cell.panel ? cell.panel.icon(cell.entry) : ""; size: 16; color: Theme.muted }
            Rectangle { visible: !!cell.entry.label; width: 8; height: 8; radius: 4; color: cell.entry.label ? TimelineHelper.color(cell.entry.label) : "transparent" }
            /* The name and what it is: one under the other beside a picture, else in a line. */
            Item {
                id: words
                Layout.fillWidth: true
                Layout.fillHeight: true
                VisionLabel {
                    id: nameWords
                    width: cell.thumbs ? parent.width : parent.width * 0.58
                    y: cell.thumbs && infoWords.text !== "" ? parent.height / 2 - height : (parent.height - height) / 2
                    text: cell.entry.name || ""
                    color: cell.entry.missing ? Theme.live : cell.chosen ? Theme.bright : Theme.text
                }
                VisionLabel {
                    id: infoWords
                    x: cell.thumbs ? 0 : nameWords.width + 8
                    width: parent.width - x
                    y: cell.thumbs ? parent.height / 2 + 2 : (parent.height - height) / 2
                    text: cell.entry.kind === "bin" ? qsTr("%n item(s)", "", cell.entry.count) : cell.entry.info || ""
                    color: Theme.muted
                    font.pixelSize: Theme.smallFontSize
                }
            }
            FluxIcon { visible: !!cell.entry.proxy; name: "database"; size: 13; color: Theme.muted }
            VisionLabel { Layout.minimumWidth: implicitWidth; text: cell.entry.duration || ""; color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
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
        ToolTip.visible: containsMouse && !pressed && cell.over < 0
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
