import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Projectors: the displays found, as they are arranged, each with a
 * live picture of what it shows; under them, what the picked one shows. A
 * choice applies at once and is opened again at the next start. */
ColumnLayout {
    id: page
    spacing: 8

    /* The pictures are composited only while they can be seen. */
    property bool live: false
    property int picked: 0

    readonly property var screens: Qt.application.screens
    readonly property int current: Math.max(0, Math.min(picked, screens.length - 1))
    readonly property var screen: screens[current]
    readonly property var shows: screen ? Screens.assignment(screen) : null
    /* A display where it is, in the desktop's own pixels: Qt gives places in
     * them but sizes divided by the display's scaling, which leaves gaps. */
    function area(screen) {
        return Qt.rect(screen.virtualX, screen.virtualY, screen.width * screen.devicePixelRatio,
                       screen.height * screen.devicePixelRatio)
    }
    /* The arrangement's bounds. */
    readonly property rect desk: {
        let left = 0, top = 0, right = 1, bottom = 1
        for (const s of screens) {
            const a = area(s)
            left = Math.min(left, a.x); top = Math.min(top, a.y)
            right = Math.max(right, a.x + a.width); bottom = Math.max(bottom, a.y + a.height)
        }
        return Qt.rect(left, top, right - left, bottom - top)
    }
    /* [{ label, kind, scene, icon }] */
    readonly property var contents: [{ label: qsTr("Nothing"), kind: "", scene: "", icon: "none" },
                                     { label: qsTr("Program"), kind: "program", scene: "", icon: "source-display" },
                                     { label: qsTr("Preview"), kind: "preview", scene: "", icon: "source-display" },
                                     { label: qsTr("Multiview"), kind: "multiview", scene: "", icon: "multiview" },
                                     { label: qsTr("Teleprompter"), kind: "teleprompter", scene: "", icon: "teleprompter" }]
        .concat(EngineController.scenes.map(s => ({ label: qsTr("Scene: %1").arg(s.name), kind: "scene",
                                                    scene: s.name, icon: "scene" })))
    function pixels(screen) {
        return Math.round(screen.width * screen.devicePixelRatio) + " × "
             + Math.round(screen.height * screen.devicePixelRatio)
    }
    function caption(shows) {
        if (!shows) return qsTr("Nothing")
        if (shows.kind === "teleprompter") return qsTr("Teleprompter")
        if (shows.kind === "multiview") return qsTr("Multiview")
        return shows.kind === "program" ? qsTr("Program")
             : shows.kind === "preview" ? qsTr("Preview") : shows.scene
    }

    Item {
        id: map
        Layout.fillWidth: true
        /* As tall as the arrangement needs at this width, up to 170. */
        Layout.preferredHeight: Math.min(170, width * page.desk.height / page.desk.width)
        readonly property real scale: Math.min(width / page.desk.width, height / page.desk.height)
        readonly property real inset: (width - page.desk.width * scale) / 2
        Repeater {
            model: page.screens.length
            delegate: Rectangle {
                id: tile
                required property int index
                readonly property var screen: page.screens[index]
                readonly property var shows: screen ? Screens.assignment(screen) : null
                readonly property int sceneId: {
                    if (!shows || shows.kind !== "scene") return 0
                    const found = EngineController.scenes.find(s => s.name === shows.scene)
                    return found ? Number(found.id) : -1
                }
                readonly property bool reading: shows !== null && shows.kind === "teleprompter"
                /* An engine picture; the teleprompter's is drawn here. */
                readonly property bool multi: shows !== null && shows.kind === "multiview"
                readonly property bool showing: page.live && shows !== null && !reading && !multi && sceneId >= 0
                /* `canvases` used, so that it follows them (as ProjectorWindow). */
                readonly property real aspect: EngineController.canvases.length > 0
                    ? EngineController.canvasAspectOf(shows ? shows.canvas || 0 : 0) : 16 / 9
                /* The engine projector of this picture; the open projectors
                 * count from 1. */
                readonly property int number: 100000 + index

                function push() {
                    if (showing && shows)
                        EngineController.setProjector(number, shows.kind, sceneId, shows.canvas || 0, 384, 216, 10)
                    else
                        EngineController.removeProjector(number)
                }
                onShowingChanged: push()
                onShowsChanged: push()
                onSceneIdChanged: push()
                Component.onCompleted: push()
                Component.onDestruction: EngineController.removeProjector(number)

                readonly property rect place: screen ? page.area(screen) : Qt.rect(0, 0, 0, 0)
                x: map.inset + (place.x - page.desk.x) * map.scale
                y: (place.y - page.desk.y) * map.scale
                width: Math.max(0, place.width * map.scale - 3)
                height: Math.max(0, place.height * map.scale - 3)
                radius: Theme.r(4)
                color: "black"

                VideoMonitorItem {
                    id: video
                    anchors.centerIn: parent
                    width: Math.min(tile.width - 4, (tile.height - 4) * tile.aspect)
                    height: width / tile.aspect
                    projector: tile.number
                    visible: tile.showing
                }
                Loader {
                    anchors.fill: parent
                    anchors.margins: 2
                    active: page.live && tile.reading
                    sourceComponent: PrompterView {}
                }
                Loader {
                    id: multiview
                    anchors.centerIn: parent
                    width: Math.min(tile.width - 4, (tile.height - 4) * tile.aspect)
                    height: width / tile.aspect
                    active: page.live && tile.multi
                    sourceComponent: MultiviewView {
                        baseNumber: 300000 + tile.index * 40
                        canvas: tile.shows ? tile.shows.canvas || 0 : 0
                        interactive: false
                        labels: false
                        rate: 5
                    }
                }
                Timer {
                    interval: 200
                    repeat: true
                    running: multiview.active
                    onTriggered: if (multiview.item) multiview.item.refresh()
                }
                Timer {
                    interval: 100
                    repeat: true
                    running: tile.showing
                    onTriggered: video.update()
                }
                /* The number and what is shown, over the picture. */
                Rectangle {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 2
                    width: Math.min(parent.width - 4, name.implicitWidth + 10)
                    height: name.implicitHeight + 4
                    radius: Theme.r(3)
                    color: "#c0000000"
                    Text {
                        id: name
                        anchors.fill: parent
                        anchors.leftMargin: 5
                        anchors.rightMargin: 5
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        text: (tile.index + 1) + " · " + page.caption(tile.shows)
                        color: "white"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize - 1
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    radius: Theme.r(4)
                    border.width: page.current === tile.index ? 2 : 1
                    border.color: page.current === tile.index ? Theme.accent : Theme.borderStrong
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: page.picked = tile.index }
            }
        }
    }

    Text {
        Layout.fillWidth: true
        elide: Text.ElideRight
        text: page.screen ? qsTr("Display %1 · %2 · %3").arg(page.current + 1).arg(page.screen.name)
                                .arg(page.pixels(page.screen))
                            + (page.Screen.name === page.screen.name ? qsTr(" · this window is here") : "")
                          : ""
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        FormChoice { iconName: "source-display";
            Layout.fillWidth: true
            model: page.contents
            textRole: "label"
            currentIndex: {
                if (!page.shows) return 0
                return page.contents.findIndex(c => c.kind === page.shows.kind
                                                    && c.scene === (page.shows.scene || ""))
            }
            /* A scene of another collection. */
            displayText: currentIndex >= 0 && page.contents[currentIndex] ? page.contents[currentIndex].label
                         : page.shows ? qsTr("Scene: %1 (not in this collection)").arg(page.shows.scene) : ""
            onActivated: (i) => Screens.assign(page.screen, page.contents[i].kind, page.contents[i].scene,
                                               page.shows ? page.shows.canvas : 0)
        }
        FormChoice { iconName: "canvas-main";
            visible: EngineController.canvases.length > 1
            enabled: page.shows !== null && page.shows.kind !== "teleprompter"
            Layout.preferredWidth: 150
            model: EngineController.canvases
            textRole: "label"
            currentIndex: Math.max(0, EngineController.canvases.findIndex(
                                       c => page.shows && Number(c.id) === page.shows.canvas))
            onActivated: (i) => Screens.assign(page.screen, page.shows.kind, page.shows.scene,
                                               Number(EngineController.canvases[i].id))
        }
        FormCheck {
            text: qsTr("Timers")
            enabled: AppSettings.values.timersEnabled === true
                     && !(page.shows && page.shows.kind === "teleprompter")
            opacity: enabled ? 1 : 0.5
            checked: page.screen ? Screens.timersOn(Screens.key(page.screen)) : false
            onToggled: Screens.setTimersOn(Screens.key(page.screen), checked)
        }
    }
}
