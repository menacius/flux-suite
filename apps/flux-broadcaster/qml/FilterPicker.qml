import QtQuick
import Flux.Broadcaster

/* A plugin filter's regions to click. They lie over the live preview, which
 * shows the result; where there is no preview (scene and group filters) the
 * picture the plugin looks at takes its place. Neither is part of the
 * program. */
Rectangle {
    id: picker
    property var pane: null
    readonly property bool wanted: visible && pane !== null && pane.selected !== null && pane.selectedKind !== null
                                   && pane.selectedKind.pickable === true && pane.selected.enabled
    property var info: ({})
    /* The preview underneath has a picture: only the boxes are drawn. */
    property bool overPreview: false
    readonly property real statusHeight: statusLine.height + 8
    color: overPreview ? "transparent" : "#000000"

    function refresh() {
        info = wanted ? EngineController.filterState(pane.target, pane.current) : ({})
    }
    onWantedChanged: refresh()
    Timer {
        interval: 100
        repeat: true
        running: picker.wanted && picker.Window.window !== null && picker.Window.window.visible
        onTriggered: picker.refresh()
    }

    Image {
        id: picture
        anchors.fill: parent
        anchors.bottomMargin: picker.statusHeight
        /* Still loaded over the preview: it gives the boxes their shape. */
        opacity: picker.overPreview ? 0 : 1
        fillMode: Image.PreserveAspectFit
        cache: false
        source: picker.info.picture ? picker.info.picture : ""
        /* The last picture stays while the next one loads. */
        retainWhileLoading: true
    }
    Item {
        id: painted
        x: picture.x + (picture.width - width) / 2
        y: picture.y + (picture.height - height) / 2
        width: picture.paintedWidth
        height: picture.paintedHeight
        visible: picture.status === Image.Ready
        /* By count, so a box keeps its delegate (and the click on it) while
         * it moves. */
        Repeater {
            model: picker.info.regions ? picker.info.regions.length : 0
            delegate: Rectangle {
                id: box
                required property int index
                readonly property var region: picker.info.regions && index < picker.info.regions.length
                                              ? picker.info.regions[index] : null
                visible: region !== null && region.id > 0
                x: region ? region.x * painted.width : 0
                y: region ? region.y * painted.height : 0
                width: region ? region.width * painted.width : 0
                height: region ? region.height * painted.height : 0
                readonly property bool hidden: region !== null && region.obscured
                color: hover.hovered ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.25) : "transparent"
                border.width: 2
                border.color: hidden ? Theme.accent : Theme.bright
                radius: Theme.r(4)
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    onTapped: {
                        EngineController.pickFilterRegion(picker.pane.target, picker.pane.current, box.region.id)
                        picker.refresh()
                    }
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.bottom: parent.top
                    anchors.bottomMargin: 1
                    width: label.implicitWidth + 8
                    height: label.implicitHeight + 2
                    color: box.hidden ? Theme.accent : "#c0000000"
                    radius: Theme.r(3)
                    Text {
                        id: label
                        anchors.centerIn: parent
                        text: box.region ? "#" + box.region.id + " · " + (box.hidden ? qsTr("Hidden") : qsTr("Visible")) : ""
                        color: "#ffffff"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }
        }
    }
    Text {
        visible: !picker.overPreview && picture.status !== Image.Ready
        anchors.centerIn: parent
        width: parent.width - 32
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: picker.info.running ? qsTr("Waiting for the picture…")
                                  : qsTr("The filter runs while its picture is in the preview or the program.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
    Text {
        id: statusLine
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 4
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 16
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: picker.info.status || ""
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
}
