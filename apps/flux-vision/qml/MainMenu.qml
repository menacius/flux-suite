import QtQuick
import QtQuick.Controls.Basic

/* The menus of the window. `app` is Main. */
MenuBar {
    id: bar
    property var app
    property DockManager docks
    readonly property bool some: Editor.selectedCount > 0
    background: null
    padding: 0
    spacing: 0
    delegate: MenuBarItem {
        id: entry
        padding: 0
        leftPadding: 9; rightPadding: 9
        implicitHeight: 28
        contentItem: Text { text: entry.text; color: entry.highlighted ? Theme.bright : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { radius: Theme.r(4); color: entry.highlighted ? Theme.hover : "transparent" }
    }

    FluxMenu {
        title: qsTr("File")
        Cmd { command: "newProject" }
        Cmd { command: "newSequence" }
        Cmd { command: "newGraphic" }
        Cmd { command: "openProject" }
        FluxMenu {
            title: qsTr("Open recent")
            iconName: "clock"
            enabled: Editor.recent.length > 0
            Repeater {
                model: Editor.recent
                delegate: FluxMenuItem { required property string modelData; text: modelData.replace(/^.*[\\\/]/, ""); iconName: "folder"; onTriggered: { const path = modelData; bar.app.leave(() => Editor.openPath(path)) } }
            }
        }
        Cmd { command: "startScreen" }
        FluxMenuSeparator {}
        Cmd { command: "save" }
        Cmd { command: "saveAs" }
        FluxMenuSeparator {}
        Cmd { command: "import" }
        Cmd { command: "saveFrame" }
        Cmd { command: "export" }
        Cmd { command: "exportXml" }
        Cmd { command: "collect" }
        FluxMenuSeparator {}
        Cmd { command: "settings" }
        FluxMenuItem { text: qsTr("Plugins…"); iconName: "plugin"; onTriggered: bar.app.openSettings("plugins") }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Exit"); onTriggered: bar.app.close() }
    }
    FluxMenu {
        title: qsTr("Edit")
        Cmd { command: "undo"; text: Editor.undoText ? qsTr("Undo: %1").arg(Editor.undoText) : qsTr("Undo"); enabled: Editor.undoText !== "" }
        Cmd { command: "redo"; text: Editor.redoText ? qsTr("Redo: %1").arg(Editor.redoText) : qsTr("Redo"); enabled: Editor.redoText !== "" }
        FluxMenuSeparator {}
        Cmd { command: "cut"; enabled: bar.some }
        Cmd { command: "copy"; enabled: bar.some }
        Cmd { command: "paste"; enabled: Editor.canPaste }
        Cmd { command: "pasteInsert"; enabled: Editor.canPaste }
        FluxMenuSeparator {}
        Cmd { command: "copyAttributes"; enabled: bar.some && !!Editor.clip.id && !Editor.clip.transition }
        Cmd { command: "pasteAttributes"; enabled: Editor.canPasteAttributes && bar.some }
        FluxMenuSeparator {}
        Cmd { command: "remove" }
        Cmd { command: "rippleRemove" }
        FluxMenuSeparator {}
        Cmd { command: "selectAll" }
        Cmd { command: "selectNone" }
        Cmd { command: "selectForward" }
        Cmd { command: "selectBack" }
        Cmd { command: "selectHere" }
        Cmd { command: "selectLabel"; enabled: bar.some }
        FluxMenuSeparator {}
        Cmd { command: "find" }
    }
    ClipMenu { app: bar.app }
    FluxMenu {
        title: qsTr("Sequence")
        Cmd { command: "sequenceSettings" }
        Cmd { command: "duplicateSequence" }
        Cmd { command: "reframe" }
        FluxMenuSeparator {}
        Cmd { command: "razor" }
        Cmd { command: "razorAll" }
        Cmd { command: "trimStart" }
        Cmd { command: "trimEnd" }
        Cmd { command: "extendEdit" }
        Cmd { command: "lift" }
        Cmd { command: "extract" }
        Cmd { command: "joinThrough" }
        FluxMenu {
            title: qsTr("Gaps")
            Cmd { command: "closeGap" }
            Cmd { command: "closeGaps" }
            Cmd { command: "nextGap" }
            Cmd { command: "previousGap" }
        }
        FluxMenuSeparator {}
        Cmd { command: "videoTransition" }
        Cmd { command: "audioTransition" }
        Cmd { command: "transitionsBetween"; enabled: Editor.selectedCount > 1 }
        FluxMenuSeparator {}
        FluxMenu {
            title: qsTr("Captions"); iconName: "teleprompter"
            Cmd { command: "addCaption" }
            Cmd { command: "splitCaption" }
            Cmd { command: "showCaptions"; iconName: Editor.captionsShown ? "check" : "none" }
            FluxMenuSeparator {}
            Cmd { command: "importCaptions" }
            Cmd { command: "exportCaptions"; enabled: Editor.captions.length > 0 }
        }
        Cmd { command: "record"; text: Editor.recording ? qsTr("Stop recording") : qsTr("Record a voice over") }
        FluxMenuSeparator {}
        Cmd { command: "autoCameras" }
        Cmd { command: "montage" }
        Cmd { command: "silence" }
        Cmd { command: "beats" }
        FluxMenuSeparator {}
        Cmd { command: "addVideoTrack" }
        Cmd { command: "addAudioTrack" }
    }
    FluxMenu {
        title: qsTr("Marker")
        Cmd { command: "markIn" }
        Cmd { command: "markOut" }
        Cmd { command: "markClip" }
        Cmd { command: "clearMarks" }
        Cmd { command: "clearIn" }
        Cmd { command: "clearOut" }
        Cmd { command: "goIn" }
        Cmd { command: "goOut" }
        FluxMenuSeparator {}
        Cmd { command: "addMarker" }
        Cmd { command: "nextMarker" }
        Cmd { command: "previousMarker" }
        FluxMenuSeparator {}
        Cmd { command: "chapters" }
        Cmd { command: "exportMarkers" }
        Cmd { command: "clearMarkers" }
    }
    FluxMenu {
        title: qsTr("View")
        Cmd { command: "zoomIn" }
        Cmd { command: "zoomOut" }
        Cmd { command: "zoomFit" }
        FluxMenuSeparator {}
        ClipsMenu {}
        FluxMenuSeparator {}
        Cmd { command: "snap"; iconName: Editor.snapping ? "check" : "none" }
        Cmd { command: "linking"; iconName: Editor.linking ? "check" : "none" }
        Cmd { command: "multicamView"; iconName: Editor.multicamView ? "check" : "none" }
        Cmd { command: "proxies"; iconName: Editor.proxies ? "check" : "none" }
        FluxMenuSeparator {}
        Cmd { command: "matchFrame" }
        Cmd { command: "reverseMatch"; enabled: !!Editor.source.id }
        FluxMenuSeparator {}
        Cmd { command: "keepReference" }
        Cmd { command: "compare"; enabled: Editor.hasReference }
    }
    FluxMenu {
        title: qsTr("Window")
        Repeater {
            model: bar.docks ? Object.keys(bar.docks.dockNames) : []
            delegate: FluxMenuItem {
                required property string modelData
                readonly property bool shown: bar.docks && (bar.docks.revision, !bar.docks.isHidden(modelData))
                text: bar.docks.dockNames[modelData]
                iconName: shown ? "check" : bar.docks.dockIcons[modelData]
                onTriggered: bar.docks.setHidden(modelData, shown)
            }
        }
        FluxMenuSeparator {}
        FluxMenuItem { text: qsTr("Reset to the default layout"); iconName: "refresh"; onTriggered: bar.docks.resetLayout() }
    }
    FluxMenu {
        title: qsTr("Help")
        Cmd { command: "help" }
        FluxMenuItem { text: qsTr("About Flux Vision"); iconName: "star"; onTriggered: bar.app.openSettings("about") }
    }
}
